#pragma once
// Вибрация: драйвер DRV2605L на отдельной шине I2C (IO17 = SDA, IO18 = SCL).
// Отдельная шина нужна потому, что у DRV2605L и у сенсора экрана одинаковый адрес 0x5A.

enum Hap {
  HAP_TICK,    // нажатие кнопки
  HAP_PET,     // погладили / стесняется
  HAP_EAT,     // покормили
  HAP_PLAY,    // поиграли
  HAP_WASH,    // помыли
  HAP_NO,      // отказ
  HAP_WAKE,    // экран проснулся
  HAP_LOVE,    // записка
};

void haptics_init();          // после hal_init()
void haptics_play(Hap h);     // не блокирует: эффект играет сам драйвер
bool haptics_ok();
void haptics_level(float level);   // непрерывная вибрация с силой 0..1 (можно менять на лету)
void haptics_stop();               // остановить непрерывную вибрацию
