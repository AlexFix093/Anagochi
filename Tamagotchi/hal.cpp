#include "pin_config.h"          // из libraries/Mylibrary (там же XPOWERS_CHIP_AXP2101)
#include "hal.h"
#include "config.h"
#include <Wire.h>
#include <time.h>
#include <esp_timer.h>
#include <lvgl.h>
#include <Arduino_GFX_Library.h>
#include <TouchDrvCSTXXX.hpp>
#include <SensorPCF85063.hpp>
#include <XPowersLib.h>
#include <SensorQMI8658.hpp>
#include <math.h>
#include <esp_sleep.h>
#include <driver/gpio.h>
#include <soc/soc.h>
#include <soc/usb_serial_jtag_reg.h>   // отключение USB на время лёгкого сна

// ---------------- Дисплей ----------------
static Arduino_DataBus *bus = new Arduino_ESP32QSPI(
  LCD_CS, LCD_SCLK, LCD_SDIO0, LCD_SDIO1, LCD_SDIO2, LCD_SDIO3);
static Arduino_CO5300 *gfx = new Arduino_CO5300(
  bus, LCD_RESET, 0, LCD_WIDTH, LCD_HEIGHT, 6, 0, 0, 0);   // смещение 6 — как в примерах Waveshare

static TouchDrvCST92xx touch;
static SensorPCF85063  rtc;
static XPowersPMU      pmu;
static SensorQMI8658   imu;
static bool imuOk = false;
static bool pmuOk = false;

static volatile bool touchIrq = false;
static void IRAM_ATTR touch_isr() { touchIrq = true; }
static bool screenOn = true;
static void (*idleCb)(bool) = nullptr;
void hal_set_idle_cb(void (*cb)(bool)) { idleCb = cb; }
static bool keepAwake = false;
void hal_set_keep_awake(bool on) { keepAwake = on; if (on) lv_disp_trig_activity(NULL); }
static bool swallowTouch = false;   // первое касание по тёмному экрану только будит

static uint32_t bootEpoch  = 0;
static volatile uint32_t perfFrames = 0;   // кадров, отправленных на экран (для замера плавности)
static uint32_t perfFlushUs = 0;           // сколько мкс ушло на передачу на экран
static int64_t  bootUs = 0;

// CO5300 требует, чтобы области обновления начинались с чётной и кончались на нечётной координате
static void rounder_cb(lv_disp_drv_t *, lv_area_t *a) {
  if (a->x1 & 1) a->x1--;
  if (a->y1 & 1) a->y1--;
  if (!(a->x2 & 1)) a->x2++;
  if (!(a->y2 & 1)) a->y2++;
}

static void flush_cb(lv_disp_drv_t *disp, const lv_area_t *a, lv_color_t *px) {
  uint32_t tf = micros();
  uint32_t w = a->x2 - a->x1 + 1, h = a->y2 - a->y1 + 1;
#if (LV_COLOR_16_SWAP != 0)
  gfx->draw16bitBeRGBBitmap(a->x1, a->y1, (uint16_t *)&px->full, w, h);
#else
  gfx->draw16bitRGBBitmap(a->x1, a->y1, (uint16_t *)&px->full, w, h);
#endif
  perfFlushUs += micros() - tf;
  lv_disp_flush_ready(disp);
}

static bool touchDown = false;      // палец сейчас на экране
static void (*swipe2Cb)() = nullptr;
void hal_set_two_finger_swipe_cb(void (*cb)()) { swipe2Cb = cb; }

static void touch_read_cb(lv_indev_drv_t *, lv_indev_data_t *data) {
  static int16_t lx = 0, ly = 0;
  static bool two = false, twoFired = false;   // два пальца на экране / свайп уже сработал
  static int16_t twoY0 = 0;
  int16_t x[5], y[5];                          // драйвер пишет столько точек, сколько пальцев (до 2), — с запасом

  data->state = LV_INDEV_STATE_REL;
  if (!touchIrq && !touchDown) { data->point.x = lx; data->point.y = ly; return; }
  touchIrq = false;

  const uint8_t n = touch.getPoint(x, y, 2);
  const bool pressed = n > 0;
  if (pressed) { lx = x[0]; ly = y[0]; }
  data->point.x = lx;
  data->point.y = ly;

  // Свайп двумя пальцами сверху вниз (открывает настройки)
  if (n >= 2) {
    const int16_t ay = (y[0] + y[1]) / 2;
    if (!two) {
      two = true;
      twoFired = false;
      twoY0 = ay;
      // первый палец уже мог "нажать" яйцо или кнопку — уводим касание за экран (нажатие отменится без клика)
      // и дальше до отпускания всех пальцев касания интерфейсу не передаём
      if (!swallowTouch) {
        data->point.x = -100;
        data->point.y = -100;
        data->state = LV_INDEV_STATE_PR;
        swallowTouch = true;
        touchDown = true;
        return;
      }
    }
    if (!twoFired && ay - twoY0 > TWO_FINGER_SWIPE_PX) {
      twoFired = true;
      if (swipe2Cb) swipe2Cb();
    }
  } else if (!pressed) {
    two = false;
  }

  // В режиме ожидания касания передаются экрану ожидания: там удержание будит (WAKE_HOLD_MS),
  // а свайп переключает "сон / часы".
  if (swallowTouch) {
    if (!pressed) swallowTouch = false;  // ждём, пока палец уберут
    touchDown = pressed;
    return;
  }
  touchDown = pressed;
  data->state = pressed ? LV_INDEV_STATE_PR : LV_INDEV_STATE_REL;
}

static void lv_tick_cb(void *) { lv_tick_inc(2); }

static uint32_t rtc_epoch() {
  RTC_DateTime d = rtc.getDateTime();
  struct tm t = {};
  t.tm_year = d.getYear() - 1900;
  t.tm_mon  = d.getMonth() - 1;
  t.tm_mday = d.getDay();
  t.tm_hour = d.getHour();
  t.tm_min  = d.getMinute();
  t.tm_sec  = d.getSecond();
  t.tm_isdst = 0;
  return (uint32_t)mktime(&t);          // TZ не задан => UTC; нам важна только разница
}

static void init_rtc() {
  if (!rtc.begin(Wire, IIC_SDA, IIC_SCL)) {
    Serial.println("[hal] RTC not found, time will start from 0");
    return;
  }
  RTC_DateTime d = rtc.getDateTime();
  if (d.getYear() < 2025 || d.getYear() > 2099) {
    // Часы не выставлены (первый запуск / села батарея) — берём время сборки прошивки
    struct tm t = {};
    strptime(__DATE__ " " __TIME__, "%b %d %Y %H:%M:%S", &t);
    rtc.setDateTime(t.tm_year + 1900, t.tm_mon + 1, t.tm_mday, t.tm_hour, t.tm_min, t.tm_sec);
    Serial.println("[hal] RTC set from build time");
  }
  bootEpoch = rtc_epoch();
}

void hal_init() {
  Wire.begin(IIC_SDA, IIC_SCL);

  // PMU: батарея и зарядка
  pmuOk = pmu.begin(Wire, AXP2101_SLAVE_ADDRESS, IIC_SDA, IIC_SCL);
  if (pmuOk) {
    pmu.enableBattDetection();
    pmu.enableBattVoltageMeasure();
    // Короткое нажатие PWR — запасной способ разбудить экран
    pmu.disableIRQ(XPOWERS_AXP2101_ALL_IRQ);
    pmu.clearIrqStatus();
    pmu.enableIRQ(XPOWERS_AXP2101_PKEY_SHORT_IRQ);
  }

  init_rtc();

  // Датчик движения: нужен, чтобы будить экран тряской
  imuOk = imu.begin(Wire, QMI8658_L_SLAVE_ADDRESS, IIC_SDA, IIC_SCL);
  if (imuOk) {
    imu.configAccelerometer(SensorQMI8658::ACC_RANGE_4G, SensorQMI8658::ACC_ODR_125Hz);
    imuOk = imu.enableAccelerometer();
  }
  Serial.println(imuOk ? "[hal] IMU OK: shake to wake" : "[hal] IMU NOT FOUND: touch wakes the screen");
  bootUs = esp_timer_get_time();

  // Тач (последовательность инициализации — как в примерах Waveshare)
  pinMode(TP_RESET, OUTPUT);
  digitalWrite(TP_RESET, LOW);  delay(30);
  digitalWrite(TP_RESET, HIGH); delay(50);
  touch.setPins(TP_RESET, TP_INT);
  if (!touch.begin(Wire, 0x5A, IIC_SDA, IIC_SCL)) Serial.println("[hal] touch not found!");
  touch.reset();
  touch.setMaxCoordinates(LCD_WIDTH, LCD_HEIGHT);
  touch.setMirrorXY(true, true);
  attachInterrupt(TP_INT, touch_isr, FALLING);

  // Дисплей
  gfx->begin();
  gfx->fillScreen(0x0000);
  gfx->setBrightness(SCREEN_BRIGHTNESS);

  // LVGL: два буфера по 1/10 экрана во внутренней DMA-памяти
  lv_init();
  const uint32_t bufPx = LCD_WIDTH * LCD_HEIGHT / 10;
  lv_color_t *b1 = (lv_color_t *)heap_caps_malloc(bufPx * sizeof(lv_color_t), MALLOC_CAP_DMA);
  lv_color_t *b2 = (lv_color_t *)heap_caps_malloc(bufPx * sizeof(lv_color_t), MALLOC_CAP_DMA);
  static lv_disp_draw_buf_t drawBuf;
  lv_disp_draw_buf_init(&drawBuf, b1, b2, bufPx);

  static lv_disp_drv_t dd;
  lv_disp_drv_init(&dd);
  dd.hor_res = LCD_WIDTH;
  dd.ver_res = LCD_HEIGHT;
  dd.flush_cb = flush_cb;
  dd.rounder_cb = rounder_cb;
  dd.draw_buf = &drawBuf;
  dd.monitor_cb = [](lv_disp_drv_t *, uint32_t, uint32_t) { perfFrames++; };   // вызывается после каждой перерисовки
  lv_disp_drv_register(&dd);

  static lv_indev_drv_t id;
  lv_indev_drv_init(&id);
  id.type = LV_INDEV_TYPE_POINTER;
  id.read_cb = touch_read_cb;
  lv_indev_drv_register(&id);

  const esp_timer_create_args_t targs = { .callback = &lv_tick_cb, .name = "lv_tick" };
  esp_timer_handle_t t;
  esp_timer_create(&targs, &t);
  esp_timer_start_periodic(t, 2000);
}

// ---- экономия батареи в режиме ожидания (не на зарядке) ----
static bool usbCached = false;     // есть питание по USB (обновляется раз в секунду)
static bool screenDark = false;    // экран погашен полностью (после AOD_OFF_MIN минут без дела)
static uint32_t idleSince = 0;     // когда начался режим ожидания

void hal_screen_wake() {
  if (screenOn) return;
  screenDark = false;
  if (touchDown) swallowTouch = true;   // палец, которым будили, ещё на экране — не нажимать им кнопки
#if !SHAKE_TO_WAKE
  if (imuOk) imu.enableAccelerometer(); // датчик движения нужен днём (игра "Прогулка")
#endif
  gfx->displayOn();
  gfx->setBrightness(0);                 // интерфейс сам плавно проявит экран (ui_set_aod)
  screenOn = true;
  if (idleCb) idleCb(false);
  lv_disp_trig_activity(NULL);
}

// Бездействие: либо экран "часы" на тусклой яркости, либо полностью гасим
void hal_set_brightness(uint8_t b) { gfx->setBrightness(b); }

// Погашенный дисплей (displayOff = режим сна панели) не принимает новые картинки: пока он спал,
// часы на нём не обновлялись, и после включения он показывал время, когда погас.
// Поэтому включаем его тёмным, перерисовываем весь экран (с текущим временем) и только потом даём яркость.
static bool brightPending = false;
static void display_on_fresh() {
  gfx->displayOn();
  gfx->setBrightness(0);
  lv_obj_invalidate(lv_scr_act());
  brightPending = true;                 // яркость — в hal_loop, сразу после перерисовки
}

void hal_idle_display_on() {
  if (screenOn) return;
  if (screenDark) {
    screenDark = false;
    display_on_fresh();
  }
#if AOD_OFF_MIN > 0
  // Каждое касание в ожидании: экран погаснет не раньше чем через PEEK_SECONDS
  const uint32_t peek = millis() - (uint32_t)AOD_OFF_MIN * 60000UL + (uint32_t)PEEK_SECONDS * 1000UL;
  if ((int32_t)(peek - idleSince) > 0) idleSince = peek;
#endif
}

static uint32_t noSleepUntil = 0;
void hal_no_sleep_for(uint32_t ms) { noSleepUntil = millis() + ms; }

static void screen_off() {
  if (!screenOn) return;
  screenOn = false;
  idleSince = millis();
#if !SHAKE_TO_WAKE
  if (imuOk) imu.disableAccelerometer(); // в ожидании тряской не будим — датчик не нужен
#endif
#if AOD_ENABLED
  if (idleCb) idleCb(true);
  gfx->setBrightness(AOD_BRIGHTNESS);
#else
  gfx->setBrightness(0);
  gfx->displayOff();
#endif
}

bool hal_screen_is_on() { return screenOn; }

// Тряска: ускорение заметно отличается от обычной силы тяжести (1 g).
// Будим, если трясут непрерывно SHAKE_WAKE_MS (пауза дольше SHAKE_GAP_MS — счёт заново).
// Раз в секунду в Serial печатается самая сильная тряска за эту секунду — для настройки порога.
#define SHAKE_GAP_MS 500
static void shake_poll() {
  static uint32_t lastRead = 0, shakeStart = 0, lastHit = 0, lastLog = 0;
  static float peak = 0;
  static int fails = 0;
  uint32_t now = millis();
  if (now - lastRead < 20) return;     // ~50 раз в секунду
  lastRead = now;
  float x, y, z;
  if (!imu.getAccelerometer(x, y, z)) { fails++; return; }
  float dev = fabsf(sqrtf(x * x + y * y + z * z) - 1.0f);
  if (dev > peak) peak = dev;
  if (now - lastLog >= 1000) {
    Serial.printf("[shake] peak %.2f g (need > %.2f), shaking %lu ms, read errors %d\n",
                  peak, (float)SHAKE_THRESHOLD_G, shakeStart ? (unsigned long)(now - shakeStart) : 0UL, fails);
    peak = 0; fails = 0; lastLog = now;
  }
  if (dev > SHAKE_THRESHOLD_G) {
    if (!shakeStart) shakeStart = now;
    lastHit = now;
  }
  if (shakeStart && now - lastHit > SHAKE_GAP_MS) shakeStart = 0;
  if (shakeStart && now - shakeStart >= SHAKE_WAKE_MS) {
    shakeStart = 0;
    Serial.println("[hal] shake -> wake");
    hal_screen_wake();
  }
}

// Кнопка PWR (короткое нажатие) — опрашиваем PMU по I2C раз в 200 мс
static void pwr_key_poll() {
  static uint32_t last = 0;
  if (millis() - last < 200) return;
  last = millis();
  pmu.getIrqStatus();
  if (pmu.isPekeyShortPressIrq()) {
    Serial.println("[hal] PWR key -> wake");
    hal_screen_wake();
  }
  pmu.clearIrqStatus();
}

// Лёгкий сон процессора на SLEEP_TICK_MS: память и экран сохраняются, просыпается от касания
// (прерывание сенсора, GPIO TP_INT) или по таймеру — проверить тряску, кнопку PWR, обновить часы.
// Только когда не на зарядке: на USB экономить незачем, а Serial Monitor не отваливается.
// Подключён ли компьютер по USB: компьютер каждую миллисекунду шлёт плате пакет "начало кадра",
// и его номер растёт в регистре USB. Это надёжнее, чем спрашивать контроллер питания.
static uint32_t lastSofMs = 0;
static bool usb_host_active() {
  static uint32_t last = 0xFFFF;
  const uint32_t cur = REG_READ(USB_SERIAL_JTAG_FRAM_NUM_REG) & 0x7FF;
  if (last != 0xFFFF && cur != last) lastSofMs = millis();
  last = cur;
  return lastSofMs && millis() - lastSofMs < 3000;
}

static bool sleptOnBattery = false;   // был лёгкий сон без USB — при подключении кабеля "переподключаемся"

// Чистое переподключение к компьютеру: на 200 мс снимаем подтяжку D+ (компьютер видит "кабель вынули"),
// потом возвращаем — он заново находит плату и создаёт COM-порт, как при новом подключении.
static void usb_reattach() {
  SET_PERI_REG_MASK(USB_SERIAL_JTAG_CONF0_REG, USB_SERIAL_JTAG_PAD_PULL_OVERRIDE);
  CLEAR_PERI_REG_MASK(USB_SERIAL_JTAG_CONF0_REG, USB_SERIAL_JTAG_DP_PULLUP);
  delay(200);
  SET_PERI_REG_MASK(USB_SERIAL_JTAG_CONF0_REG, USB_SERIAL_JTAG_DP_PULLUP);
  CLEAR_PERI_REG_MASK(USB_SERIAL_JTAG_CONF0_REG, USB_SERIAL_JTAG_PAD_PULL_OVERRIDE);
  Serial.println("[power] USB re-attach after battery sleep");
}

static void light_sleep_tick() {
  if (touchIrq) return;                             // касание уже ждёт обработки
  if (usb_host_active()) return;                    // подключён компьютер — не спим, порт COM не пропадает
  if (pmuOk && pmu.isVbusIn()) { usbCached = true; return; }   // кабель уже вставлен — не спим
  // Пока спим, USB не отвечает. Чтобы компьютер не видел "сломанное устройство", на время сна
  // "отключаемся" от USB (снимаем подтяжку линии D+). Вставят кабель — проснёмся, подтяжка вернётся,
  // и Windows спокойно подключит плату.
  SET_PERI_REG_MASK(USB_SERIAL_JTAG_CONF0_REG, USB_SERIAL_JTAG_PAD_PULL_OVERRIDE);
  CLEAR_PERI_REG_MASK(USB_SERIAL_JTAG_CONF0_REG, USB_SERIAL_JTAG_DP_PULLUP);
  gpio_wakeup_enable((gpio_num_t)TP_INT, GPIO_INTR_LOW_LEVEL);
  esp_sleep_enable_gpio_wakeup();
  esp_sleep_enable_timer_wakeup((uint64_t)SLEEP_TICK_MS * 1000ULL);
  const int64_t t0 = esp_timer_get_time();
  esp_light_sleep_start();
  sleptOnBattery = true;
  const int64_t slept = esp_timer_get_time() - t0;
  gpio_wakeup_disable((gpio_num_t)TP_INT);
  // USB снова как обычно: сначала вернуть бит подтяжки (иначе он остаётся снятым), потом отдать управление железу
  SET_PERI_REG_MASK(USB_SERIAL_JTAG_CONF0_REG, USB_SERIAL_JTAG_DP_PULLUP);
  CLEAR_PERI_REG_MASK(USB_SERIAL_JTAG_CONF0_REG, USB_SERIAL_JTAG_PAD_PULL_OVERRIDE);
  attachInterrupt(TP_INT, touch_isr, FALLING);      // вернуть обычное прерывание по фронту
  lv_tick_inc((uint32_t)(slept / 1000));            // таймер LVGL во сне стоял — догоняем
  if (esp_sleep_get_wakeup_cause() == ESP_SLEEP_WAKEUP_GPIO) touchIrq = true;
}

void hal_loop() {
  // Замер плавности: раз в 2 с печатаем в Serial кадры/с и сколько мс уходит на отрисовку
  static uint32_t perfT0 = millis(), perfBusy = 0, perfMax = 0;
  uint32_t t0 = micros();
  lv_timer_handler();
  if (brightPending) {                  // дисплей только что включили: сначала свежая картинка, потом свет
    brightPending = false;
    lv_refr_now(NULL);
    if (!screenOn) gfx->setBrightness(AOD_BRIGHTNESS);
  }
  uint32_t dt = micros() - t0;
  perfBusy += dt;
  if (dt > perfMax) perfMax = dt;
  if (millis() - perfT0 >= 2000) {
#if PERF_LOG
    if (screenOn)
      Serial.printf("[perf] %.1f fps | busy %lu%% (screen %lu%%) | slowest %lu ms | RAM %u KB, PSRAM %u KB\n",
                    perfFrames * 1000.0f / (millis() - perfT0), (unsigned long)(perfBusy / 10 / (millis() - perfT0)),
                    (unsigned long)(perfFlushUs / 10 / (millis() - perfT0)),
                    (unsigned long)(perfMax / 1000), (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
                    (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));
#endif
    perfT0 = millis(); perfFrames = 0; perfBusy = 0; perfMax = 0; perfFlushUs = 0;
  }
  if (screenOn && !keepAwake && lv_disp_get_inactive_time(NULL) > SCREEN_TIMEOUT_MS) screen_off();

  static uint32_t usbCheck = 0;
  if (millis() - usbCheck >= 1000) {
    usbCheck = millis();
    // "Кабеля нет" верим только после 3 проверок подряд: одиночный сбой чтения не должен усыплять плату
    static int noVbus = 0;
    const bool vbus = pmuOk && pmu.isVbusIn();
    noVbus = vbus ? 0 : noVbus + 1;
    const bool usb = vbus || noVbus < 3 || usb_host_active();
    if (usb != usbCached) Serial.printf("[power] USB %s\n", usb ? "connected" : "disconnected — light sleep allowed");
    if (vbus && sleptOnBattery) {                   // кабель вставили после сна от батареи
      sleptOnBattery = false;
      usb_reattach();
    }
    if (usb && screenDark) {                        // поставили на зарядку, пока экран погашен —
      screenDark = false;                           // включаем экран ожидания (там будет анимация сна)
      display_on_fresh();
      idleSince = millis();
    }
    usbCached = usb;
  }

  if (!screenOn) {
#if SHAKE_TO_WAKE
    if (imuOk) shake_poll();
#endif
    if (pmuOk) pwr_key_poll();
#if AOD_OFF_MIN > 0
    // Долго без дела и не на зарядке — гасим экран совсем (будят тап, тряска, PWR)
    if (!screenDark && !usbCached && millis() - idleSince > (uint32_t)AOD_OFF_MIN * 60000UL) {
      screenDark = true;
      gfx->setBrightness(0);
      gfx->displayOff();
      Serial.println("[power] screen off");
    }
#endif
#if LIGHT_SLEEP
    if (!screenOn && !keepAwake && !usbCached && !touchDown && (int32_t)(millis() - noSleepUntil) >= 0)
      light_sleep_tick();   // пока палец на экране или идёт анимация — не спим   // пока палец на экране — не спим
#endif
  }
}

uint32_t hal_now() { return bootEpoch + (uint32_t)((esp_timer_get_time() - bootUs) / 1000000); }

void hal_set_time(uint32_t epoch) {
  time_t t = epoch;
  struct tm tmv;
  gmtime_r(&t, &tmv);
  rtc.setDateTime(tmv.tm_year + 1900, tmv.tm_mon + 1, tmv.tm_mday, tmv.tm_hour, tmv.tm_min, tmv.tm_sec);
  bootEpoch = epoch;
  bootUs = esp_timer_get_time();
  Serial.printf("[hal] time set %02d:%02d\n", tmv.tm_hour, tmv.tm_min);
}

// Процент заряда. Одиночный сбой чтения по I2C или "батарея не найдена" на долю секунды
// не показываем: держим последнее хорошее значение, "нет батареи" — только после 5 неудач подряд.
// Если плата работает без USB, батарея точно есть — тогда "нет батареи" не показываем вовсе.
int hal_battery_percent() {
  static int last = -1, fails = 0, logged = -2;
  if (!pmuOk) return -1;
  const int raw = pmu.getBatteryPercent();           // -1, если микросхема считает, что батареи нет
  int pct;
  if (raw >= 0 && raw <= 100) { last = raw; fails = 0; pct = raw; }
  else {
    fails++;
    const bool onBattery = !pmu.isVbusIn();
    pct = (fails < 5 || onBattery) ? last : -1;
  }
  if (raw != logged && (raw < 0 || raw > 100 || logged < 0)) {   // в Serial — только когда что-то странное
    Serial.printf("[battery] raw %d, connect %d, vbus %d, %u mV, shown %d\n", raw, (int)pmu.isBatteryConnect(),
                  (int)pmu.isVbusIn(), (unsigned)pmu.getBattVoltage(), pct);
    logged = raw;
  }
  return pct;
}

bool hal_is_charging() { return pmuOk && pmu.isCharging(); }
bool hal_accel(float *x, float *y, float *z) { return imuOk && imu.getAccelerometer(*x, *y, *z); }
bool hal_usb_power() { return pmuOk && pmu.isVbusIn(); }
