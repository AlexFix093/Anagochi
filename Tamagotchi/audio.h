#pragma once
// Звук: кодек ES8311 + усилитель. Звуки синтезируются "на лету" (как в старых тамагочи),
// никаких файлов не нужно.

enum Sfx {
  SFX_BOOT,    // включение
  SFX_TAP,     // погладили
  SFX_LOVE,    // показали записку
  SFX_EAT,
  SFX_PLAY,
  SFX_CLEAN,
  SFX_SLEEP,
  SFX_WAKE,
  SFX_HATCH,   // вылупился
  SFX_NO,      // отказ: спит / сыт / устал
  SFX_TEST,    // тест динамика: гамма
};

void audio_init();
void audio_play(Sfx s);          // не блокирует: звук играет в отдельной задаче
void audio_set_enabled(bool on); // сохраняется во флеш
bool audio_enabled();
