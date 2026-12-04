#pragma once
// Слой железа: дисплей CO5300 (QSPI), тач CST9217, LVGL, RTC PCF85063, PMU AXP2101.
#include <Arduino.h>
#include <stdint.h>

void     hal_init();                 // всё железо + LVGL
void     hal_loop();                 // вызывать в loop(): LVGL + авто-гашение экрана
uint32_t hal_now();                  // текущее время, секунды (unix-подобные, из RTC)
void     hal_set_time(uint32_t t);   // перевести часы (пишет и в RTC)
int      hal_battery_percent();      // -1, если батарея не подключена
bool     hal_is_charging();
bool     hal_usb_power();        // подключено питание по USB (заряжается или уже заряжена)
void     hal_screen_wake();
void     hal_idle_display_on();          // в ожидании: если экран погашен совсем — включить тусклым; каждое касание — ещё PEEK_SECONDS
void     hal_no_sleep_for(uint32_t ms);   // не уходить в лёгкий сон ms миллисекунд (идёт анимация)
void     hal_set_brightness(uint8_t b);  // яркость экрана напрямую (0..255): одна команда дисплею, без перерисовки
void     hal_set_idle_cb(void (*cb)(bool idle));
void     hal_set_two_finger_swipe_cb(void (*cb)());   // свайп двумя пальцами сверху вниз
void     hal_set_keep_awake(bool on);   // true — экран не уходит в режим часов (например, во время игры)
bool     hal_accel(float *x, float *y, float *z);   // ускорение в g; false — датчика нет   // вызывается при переходе в режим ожидания и обратно
bool     hal_screen_is_on();
