// =====================================================================
//  Tamagotchi для Waveshare ESP32-S3-Touch-AMOLED-1.75
//  Этап 1: железо + модель питомца + базовый интерфейс.
//
//  Arduino IDE: плата "ESP32S3 Dev Module", ядро esp32 3.3.10,
//  Flash Size 16MB, Partition Scheme "16M Flash (3MB APP/9.9MB FATFS)",
//  PSRAM: OPI PSRAM, USB CDC On Boot: Enabled.
//  Библиотеки — из папки examples/arduino/libraries репозитория Waveshare
//  (lvgl 8.4.0 + lv_conf.h, GFX Library for Arduino 1.6.4, SensorLib, XPowersLib, Mylibrary).
// =====================================================================
#include "hal.h"
#include "pet.h"
#include "ui.h"
#include "audio.h"
#include "haptics.h"
#include "game_steps.h"
#include "ota.h"

static Pet pet;

void setup() {
  Serial.begin(115200);
  randomSeed(esp_random());
  hal_init();
  audio_init();
  haptics_init();           // вибрация на отдельной шине IO17/IO18             // после hal_init: кодеку нужна шина I2C
  pet.begin(hal_now());
  ui_init(&pet);
  hal_set_idle_cb(ui_set_aod);
  ota_set_before_update([]() { pet.save(); });   // перед записью прошивки — сохранить питомца
  audio_play(SFX_BOOT);     // мелодия включения = проверка динамика
  Serial.println("Tamagotchi ready");
}

void loop() {
  static uint32_t lastTick = 0;
  hal_loop();
  steps_game_loop();         // мини-игра: опрос датчика шагов
  ota_loop();                // обновление по Wi-Fi (если включили в настройках)

  if (millis() - lastTick >= 1000) {
    lastTick = millis();
    uint32_t now = hal_now();
    pet.update(now);
    ui_update(now);           // и в режиме часов: обновляет время
  }
  delay(5);
}
