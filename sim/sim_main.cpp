// =====================================================================
//  Anagochi Preview — превью интерфейса на Windows без прошивки платы.
//  Тот же код pet.cpp / ui.cpp / спрайты, что и на устройстве; вместо железа —
//  окно 466x466 (мышь = палец) и заглушки часов/батареи/звука.
//
//  Клавиши:  H — +1 час   D — +1 день   W — +1 неделя
//            S — уложить/разбудить   R — новое яйцо (стереть сохранение)
//            A — режим ожидания (часы)  — включается и сам через 30 с без мыши
//            1 / 2 / 3 — минус 20% сытости / радости / чистоты,  0 — всё на 100%
//            J / U — в игре "Прогулка": +1 / +10 шагов
//            C — поставить на зарядку / снять (в ожидании на зарядке — анимация сна, свайп — часы)
//            K — "потрясти" (будит из режима часов; клик мышью там не работает, как на плате)
// =====================================================================
#ifndef UNICODE
#define UNICODE
#endif
#include <windows.h>
#include <time.h>
#include <lvgl.h>

#include "Arduino.h"
#include "Preferences.h"
#include "hal.h"
#include "pet.h"
#include "ui.h"
#include "audio.h"
#include "haptics.h"
#include "game_steps.h"
#include "config.h"

#define W 466
#define H 466

// ---------------- Заглушки железа ----------------
static int64_t timeOffset = 0;   // перемотка времени клавишами

uint32_t millis() { return GetTickCount(); }

uint32_t hal_now() {
  // Как на плате: RTC хранит местное время "как будто UTC"
  time_t t = time(NULL);
  struct tm lt = *localtime(&t);
  return (uint32_t)(_mkgmtime(&lt) + timeOffset);
}
void hal_set_two_finger_swipe_cb(void (*)()) {}
#include "ota.h"
void ota_start() {}
void ota_stop() {}
void ota_loop() {}
OtaState ota_state() { return OTA_OFF; }
int ota_progress() { return 0; }
const char *ota_ip() { return ""; }
void ota_set_before_update(void (*)()) {}
void hal_set_time(uint32_t t) { timeOffset += (int32_t)(t - hal_now()); }
int  hal_battery_percent() { return 87; }
bool hal_is_charging() { return false; }
static bool usbPower = false;
bool hal_usb_power() { return usbPower; }
static void (*idleCb)(bool) = nullptr;
static bool idle = false;
static DWORD lastInput = 0;
void hal_set_idle_cb(void (*cb)(bool)) { idleCb = cb; }
static bool keepAwake = false;
void hal_set_keep_awake(bool on) { keepAwake = on; lastInput = GetTickCount(); }
bool hal_accel(float *, float *, float *) { return false; }
static bool mouseDownG = false, swallowG = false;   // см. ниже: палец, которым будили, не нажимает кнопки
void hal_screen_wake() { lastInput = GetTickCount(); if (idle) { idle = false; if (mouseDownG) swallowG = true; if (idleCb) idleCb(false); } }
bool hal_screen_is_on() { return !idle; }
static void go_idle() { if (!idle) { idle = true; if (idleCb) idleCb(true); } }
void hal_init() {}
void hal_loop() {}

void haptics_init() {}
void haptics_play(Hap) {}
bool haptics_ok() { return false; }
void haptics_level(float) {}
void haptics_stop() {}
void hal_idle_display_on() {}
void hal_no_sleep_for(uint32_t) {}
void hal_set_brightness(uint8_t) {}
void audio_init() {}
void audio_play(Sfx) {}
static bool soundOn = true;
void audio_set_enabled(bool on) { soundOn = on; }
bool audio_enabled() { return soundOn; }
static int simVol = 60;
void audio_set_volume(int v) { simVol = v; }
int audio_volume() { return simVol; }

// ---------------- Preferences в файле ----------------
static std::map<std::string, std::vector<uint8_t>> g_store;
static const char *SAVE_FILE = "anagochi_sim_save.dat";

static void store_load() {
  g_store.clear();
  FILE *f = fopen(SAVE_FILE, "rb");
  if (!f) return;
  uint32_t klen, vlen;
  while (fread(&klen, 4, 1, f) == 1) {
    std::string k(klen, '\0');
    if (fread(&k[0], 1, klen, f) != klen || fread(&vlen, 4, 1, f) != 1) break;
    std::vector<uint8_t> v(vlen);
    if (vlen && fread(v.data(), 1, vlen, f) != vlen) break;
    g_store[k] = v;
  }
  fclose(f);
}
static void store_save() {
  FILE *f = fopen(SAVE_FILE, "wb");
  if (!f) return;
  for (auto &kv : g_store) {
    uint32_t kl = kv.first.size(), vl = kv.second.size();
    fwrite(&kl, 4, 1, f); fwrite(kv.first.data(), 1, kl, f);
    fwrite(&vl, 4, 1, f); if (vl) fwrite(kv.second.data(), 1, vl, f);
  }
  fclose(f);
}
void sim_prefs_clear() { g_store.clear(); remove(SAVE_FILE); }

bool Preferences::begin(const char *ns, bool) { ns_ = ns; if (g_store.empty()) store_load(); return true; }
size_t Preferences::getBytes(const char *key, void *buf, size_t len) {
  auto it = g_store.find(ns_ + "/" + key);
  if (it == g_store.end() || it->second.size() != len) return 0;
  memcpy(buf, it->second.data(), len);
  return len;
}
size_t Preferences::putBytes(const char *key, const void *buf, size_t len) {
  g_store[ns_ + "/" + key].assign((const uint8_t *)buf, (const uint8_t *)buf + len);
  store_save();
  return len;
}
bool Preferences::getBool(const char *key, bool def) {
  auto it = g_store.find(ns_ + "/" + key);
  return (it == g_store.end() || it->second.empty()) ? def : it->second[0] != 0;
}
size_t Preferences::putBool(const char *key, bool v) { uint8_t b = v; return putBytes(key, &b, 1); }

// ---------------- Окно и драйверы LVGL ----------------
static uint32_t fb[W * H];
static HWND hwnd;
#define mouseDown mouseDownG
#define swallow swallowG
static int mouseX = 0, mouseY = 0;

static void flush_cb(lv_disp_drv_t *disp, const lv_area_t *a, lv_color_t *px) {
  for (int y = a->y1; y <= a->y2; y++)
    for (int x = a->x1; x <= a->x2; x++, px++) {
      uint16_t c = px->full;
      uint32_t r = (c >> 11) << 3, g = ((c >> 5) & 63) << 2, b = (c & 31) << 3;
      int dx = x - W / 2, dy = y - H / 2;
      if (dx * dx + dy * dy > (W / 2) * (W / 2)) { r = g = b = 0x28; }   // круглый экран
      fb[y * W + x] = (r << 16) | (g << 8) | b;
    }
  InvalidateRect(hwnd, NULL, FALSE);
  lv_disp_flush_ready(disp);
}

static void touch_cb(lv_indev_drv_t *, lv_indev_data_t *d) {
  d->point.x = mouseX;
  d->point.y = mouseY;
  d->state = (mouseDown && !swallow) ? LV_INDEV_STATE_PR : LV_INDEV_STATE_REL;
}

static Pet pet;
static void restart_pet() {
  sim_prefs_clear();
  pet.begin(hal_now());
  ui_update(hal_now());
}

static void update_title() {
  wchar_t t[200];
  swprintf(t, 200, L"Anagochi Preview   |   время +%d ч   |   H +1ч  D +1день  W +1нед  S сон  A часы  K потрясти  1/2/3 −20%  0 всё 100%  J/U шаги  C зарядка  R сброс",
           (int)(timeOffset / 3600));
  SetWindowTextW(hwnd, t);
}

static LRESULT CALLBACK wnd_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
  switch (msg) {
    case WM_PAINT: {
      PAINTSTRUCT ps;
      HDC dc = BeginPaint(h, &ps);
      BITMAPINFO bi = {};
      bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
      bi.bmiHeader.biWidth = W;
      bi.bmiHeader.biHeight = -H;
      bi.bmiHeader.biPlanes = 1;
      bi.bmiHeader.biBitCount = 32;
      bi.bmiHeader.biCompression = BI_RGB;
      SetDIBitsToDevice(dc, 0, 0, W, H, 0, 0, 0, H, fb, &bi, DIB_RGB_COLORS);
      EndPaint(h, &ps);
      return 0;
    }
    case WM_LBUTTONDOWN:
      mouseDown = true; SetCapture(h);
      if (!idle) lastInput = GetTickCount();   // в ожидании касание обрабатывает экран (тап/свайп)
      /* fallthrough */
    case WM_MOUSEMOVE:   mouseX = (short)LOWORD(lp); mouseY = (short)HIWORD(lp); return 0;
    case WM_LBUTTONUP:   mouseDown = false; swallow = false; ReleaseCapture(); return 0;
    case WM_KEYDOWN: {
      int64_t add = 0;
      if (wp == 'H') add = 3600;
      if (wp == 'D') add = 86400;
      if (wp == 'W') add = 7 * 86400;
      if (add) { timeOffset += add; pet.update(hal_now()); ui_update(hal_now()); update_title(); }
      if (wp == 'S') { pet.toggleSleep(); ui_update(hal_now()); }
      if (wp == 'A') { if (idle) hal_screen_wake(); else go_idle(); return 0; }
      if (wp == 'K') { hal_screen_wake(); return 0; }   // тряска
      if (wp == 'J') { steps_game_debug_add(1); return 0; }    // шаг в игре "Прогулка"
      if (wp == 'C') { usbPower = !usbPower; return 0; }      // поставить на зарядку / снять
      if (wp == 'U') { steps_game_debug_add(10); return 0; }   // 10 шагов
      if (wp >= '1' && wp <= '3') { pet.debugAdd(wp - '1', -20); ui_update(hal_now()); }
      if (wp == '0') { for (int i = 0; i < 3; i++) pet.debugAdd(i, 100); ui_update(hal_now()); }
      if (!idle) lastInput = GetTickCount();
      if (wp == 'R') { timeOffset = 0; restart_pet(); update_title(); }
      return 0;
    }
    case WM_DESTROY: PostQuitMessage(0); return 0;
  }
  return DefWindowProc(h, msg, wp, lp);
}

int WINAPI WinMain(HINSTANCE inst, HINSTANCE, LPSTR, int show) {
  srand((unsigned)time(NULL));
  WNDCLASSW wc = {};
  wc.lpfnWndProc = wnd_proc;
  wc.hInstance = inst;
  wc.hCursor = LoadCursor(NULL, IDC_HAND);
  wc.lpszClassName = L"AnagochiPreview";
  RegisterClassW(&wc);
  RECT r = { 0, 0, W, H };
  DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
  AdjustWindowRect(&r, style, FALSE);
  hwnd = CreateWindowW(L"AnagochiPreview", L"Anagochi Preview", style, CW_USEDEFAULT, CW_USEDEFAULT,
                       r.right - r.left, r.bottom - r.top, NULL, NULL, inst, NULL);
  ShowWindow(hwnd, show);

  lv_init();
  static lv_color_t buf[W * H / 4];
  static lv_disp_draw_buf_t db;
  lv_disp_draw_buf_init(&db, buf, NULL, W * H / 4);
  static lv_disp_drv_t dd;
  lv_disp_drv_init(&dd);
  dd.hor_res = W;
  dd.ver_res = H;
  dd.flush_cb = flush_cb;
  dd.draw_buf = &db;
  lv_disp_drv_register(&dd);
  static lv_indev_drv_t id;
  lv_indev_drv_init(&id);
  id.type = LV_INDEV_TYPE_POINTER;
  id.read_cb = touch_cb;
  lv_indev_drv_register(&id);

  pet.begin(hal_now());
  ui_init(&pet);
  hal_set_idle_cb(ui_set_aod);
  lastInput = GetTickCount();
  update_title();

  DWORD last = GetTickCount(), lastSec = last;
  MSG m;
  for (;;) {
    while (PeekMessage(&m, NULL, 0, 0, PM_REMOVE)) {
      if (m.message == WM_QUIT) { pet.save(); return 0; }
      TranslateMessage(&m);
      DispatchMessage(&m);
    }
    DWORD now = GetTickCount();
    lv_tick_inc(now - last);
    last = now;
    lv_timer_handler();
    if (!idle && !mouseDown && !keepAwake && now - lastInput > SCREEN_TIMEOUT_MS) go_idle();
    if (now - lastSec >= 1000) {
      lastSec = now;
      pet.update(hal_now());
      ui_update(hal_now());
    }
    Sleep(5);
  }
}
