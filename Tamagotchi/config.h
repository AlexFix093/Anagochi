#pragma once
// =====================================================================
//  Личные настройки тамагочи. Всё, что делает его "её", — здесь.
// =====================================================================

// Имя питомца (пока латиницей: встроенные шрифты LVGL без кириллицы,
// кириллический шрифт подключим на следующем этапе).
#define PET_NAME        "Mochi"

// Записки, которые питомец иногда показывает, когда его гладят.
// Сюда можно писать что угодно: ваши фразы, шутки, даты.
static const char *const LOVE_NOTES[] = {
  "I love you!",
  "You are the best",
  "Hug time?",
  "You make me happy",
  "Thank you for caring",
};

// --- Звук ---
#define SOUND_VOLUME          100      // громкость 0..100 (100 = максимум без искажений)
#define SOUND_BRIGHT          40       // тембр 0..100: 0 = мягкий, 100 = звонкий 8-бит (громче на слух)

// --- Экран ---
#define SCREEN_BRIGHTNESS     200      // 0..255
#define SCREEN_TIMEOUT_MS     30000    // гаснет через 30 с без касаний

// --- Скорость жизни (в единицах шкалы 0..100 за час) ---
#define RATE_SATIETY_PER_H    6.0f     // голод: ~16 ч от сытого до голодного
#define RATE_FUN_PER_H        4.0f     // скука
#define RATE_HYGIENE_PER_H    3.0f     // грязь
#define RATE_ENERGY_AWAKE_H   5.0f     // усталость, пока не спит
#define RATE_ENERGY_SLEEP_H   15.0f    // восстановление во сне
#define RATE_HEALTH_LOSS_H    2.0f     // если что-то из шкал на нуле
#define RATE_HEALTH_GAIN_H    1.0f

// Сколько максимум "догонять" время, пока устройство было выключено
#define MAX_OFFLINE_CATCHUP_S (3UL * 24 * 3600)

// Стадии роста (в секундах от рождения)
#define STAGE_EGG_S           (5UL * 60)          // 5 минут яйцом
#define STAGE_BABY_S          (1UL * 24 * 3600)   // малыш до 1 дня
#define STAGE_CHILD_S         (4UL * 24 * 3600)
#define STAGE_TEEN_S          (10UL * 24 * 3600)
