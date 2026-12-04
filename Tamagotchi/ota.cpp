#include "ota.h"
#include "config.h"
#include <Arduino.h>
#include <WiFi.h>
#include <ArduinoOTA.h>
#include <lvgl.h>

#if __has_include("secrets.h")
#include "secrets.h"
#define OTA_HAVE_SECRETS 1
#else
#define OTA_HAVE_SECRETS 0
#endif

#define OTA_CONNECT_MS 20000            // сколько ждать подключения к Wi-Fi

static OtaState state = OTA_OFF;
static int progress = 0;
static uint32_t t0 = 0;
static char ip[20] = "";
static bool otaBegun = false;
static void (*beforeCb)() = nullptr;

void ota_set_before_update(void (*cb)()) { beforeCb = cb; }
OtaState ota_state() { return state; }
int ota_progress() { return progress; }
const char *ota_ip() { return ip; }

void ota_start() {
  if (state == OTA_CONNECTING || state == OTA_READY || state == OTA_UPDATING) return;
#if OTA_HAVE_SECRETS
  WiFi.mode(WIFI_STA);
  WiFi.setHostname(OTA_HOSTNAME);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  t0 = millis();
  state = OTA_CONNECTING;
  Serial.println("[ota] wifi connecting");
#else
  state = OTA_NO_CONFIG;
  Serial.println("[ota] no secrets.h — copy secrets.example.h to secrets.h");
#endif
}

void ota_stop() {
  if (otaBegun) { ArduinoOTA.end(); otaBegun = false; }
  if (state != OTA_OFF && state != OTA_NO_CONFIG) {
    WiFi.disconnect(true);
    WiFi.mode(WIFI_OFF);
    Serial.println("[ota] wifi off");
  }
  state = OTA_OFF;
  ip[0] = 0;
}

static void begin_ota() {
#if OTA_HAVE_SECRETS
  ArduinoOTA.setHostname(OTA_HOSTNAME);
  ArduinoOTA.setPassword(OTA_PASSWORD);
#endif
  ArduinoOTA.onStart([]() {
    state = OTA_UPDATING;
    progress = 0;
    if (beforeCb) beforeCb();
    Serial.println("[ota] update start");
  });
  ArduinoOTA.onProgress([](unsigned int done, unsigned int total) {
    const int p = total ? (int)(done * 100ULL / total) : 0;
    if (p == progress) return;
    progress = p;
    lv_timer_handler();               // во время записи loop() стоит — обновляем экран отсюда
  });
  ArduinoOTA.onEnd([]() {
    progress = 100;
    lv_timer_handler();
    Serial.println("[ota] update done, rebooting");
  });
  ArduinoOTA.onError([](ota_error_t e) {
    Serial.printf("[ota] error %d\n", (int)e);
    state = OTA_FAILED;
    t0 = millis();
  });
  ArduinoOTA.begin();
  otaBegun = true;
}

void ota_loop() {
  switch (state) {
    case OTA_CONNECTING:
      if (WiFi.status() == WL_CONNECTED) {
        snprintf(ip, sizeof ip, "%s", WiFi.localIP().toString().c_str());
        begin_ota();
        state = OTA_READY;
        t0 = millis();
        Serial.printf("[ota] ready: %s (%s)\n", ip, OTA_HOSTNAME);
      } else if (millis() - t0 > OTA_CONNECT_MS) {
        ota_stop();
        state = OTA_NO_WIFI;
        t0 = millis();
        Serial.println("[ota] wifi not found");
      }
      break;
    case OTA_READY:
    case OTA_UPDATING:
      ArduinoOTA.handle();             // во время загрузки не возвращается, пока не закончит
      if (state == OTA_READY && millis() - t0 > (uint32_t)OTA_READY_MIN * 60000UL) ota_stop();   // никто не прошил — выключаем Wi-Fi
      break;
    case OTA_FAILED:
      ArduinoOTA.handle();
      if (millis() - t0 > 3000) { state = OTA_READY; t0 = millis(); }   // показали ошибку — ждём снова
      break;
    case OTA_NO_WIFI:
    case OTA_NO_CONFIG:
      if (millis() - t0 > 3000) state = OTA_OFF;
      break;
    default:
      break;
  }
}
