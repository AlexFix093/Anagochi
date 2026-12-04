#include "pin_config.h"
#include "audio.h"
#include "config.h"
#include <Arduino.h>
#include <ESP_I2S.h>
#include <Preferences.h>
#include <math.h>
#include "es8311.h"

#define SAMPLE_RATE 16000
#define CHUNK_FRAMES 256

// ---------------- Ноты ----------------
// Каждая нота: частота в начале, частота в конце (для "скольжений"), длительность.
// f0 == 0 — пауза.
struct Note { uint16_t f0, f1, ms; };
struct Melody { const Note *notes; uint8_t count; };

#define N(f, ms)        { f, f, ms }
#define SLIDE(a, b, ms) { a, b, ms }
#define REST(ms)        { 0, 0, ms }

enum : uint16_t { NOTE_C5 = 523, NOTE_D5 = 587, NOTE_E5 = 659, NOTE_F5 = 698, NOTE_G5 = 784, NOTE_A5 = 880, NOTE_B5 = 988,
                  NOTE_C6 = 1047, NOTE_D6 = 1175, NOTE_E6 = 1319, NOTE_G6 = 1568, NOTE_C7 = 2093 };

static const Note M_BOOT[]  = { N(NOTE_C5, 90), N(NOTE_E5, 90), N(NOTE_G5, 90), N(NOTE_C6, 220) };
static const Note M_TAP[]   = { SLIDE(700, 1100, 70), REST(20), SLIDE(900, 1400, 90) };
static const Note M_LOVE[]  = { N(NOTE_C6, 110), N(NOTE_E6, 110), N(NOTE_G6, 110), N(NOTE_C7, 320) };
static const Note M_EAT[]   = { SLIDE(420, 260, 70), REST(50), SLIDE(420, 260, 70), REST(50), SLIDE(420, 260, 90) };
static const Note M_PLAY[]  = { N(NOTE_G5, 70), N(NOTE_C6, 70), N(NOTE_E6, 70), N(NOTE_G6, 160) };
static const Note M_CLEAN[] = { SLIDE(600, 2000, 250), SLIDE(2000, 800, 220) };
static const Note M_SLEEP[] = { N(NOTE_G5, 220), N(NOTE_E5, 220), N(NOTE_C5, 450) };
static const Note M_WAKE[]  = { N(NOTE_C5, 100), N(NOTE_G5, 100), N(NOTE_C6, 220) };
static const Note M_HATCH[] = { N(NOTE_C5, 100), N(NOTE_E5, 100), N(NOTE_G5, 100), N(NOTE_C6, 100), REST(70), N(NOTE_G5, 100), N(NOTE_C6, 350) };
static const Note M_NO[]    = { SLIDE(400, 300, 120), REST(40), SLIDE(300, 220, 220) };
static const Note M_TEST[]  = { N(NOTE_C5, 250), N(NOTE_D5, 250), N(NOTE_E5, 250), N(NOTE_F5, 250), N(NOTE_G5, 250),
                                N(NOTE_A5, 250), N(NOTE_B5, 250), N(NOTE_C6, 500) };

#define MEL(a) { a, (uint8_t)(sizeof(a) / sizeof(a[0])) }
static const Melody MELODIES[] = {
  MEL(M_BOOT), MEL(M_TAP), MEL(M_LOVE), MEL(M_EAT), MEL(M_PLAY), MEL(M_CLEAN),
  MEL(M_SLEEP), MEL(M_WAKE), MEL(M_HATCH), MEL(M_NO), MEL(M_TEST),
};

// ---------------- Состояние ----------------
static I2SClass i2s;
static QueueHandle_t queue;
static bool enabled = true;
static int  volume = SOUND_VOLUME;     // 0..100, меняется в настройках
static bool ready = false;
static Preferences prefs;

static bool codec_init() {
  es8311_handle_t h = es8311_create(0, ES8311_ADDRRES_0);
  if (!h) return false;
  const es8311_clock_config_t clk = {
    .mclk_inverted = false,
    .sclk_inverted = false,
    .mclk_from_mclk_pin = true,
    .mclk_frequency = SAMPLE_RATE * 256,
    .sample_frequency = SAMPLE_RATE,
  };
  if (es8311_init(h, &clk, ES8311_RESOLUTION_16, ES8311_RESOLUTION_16) != ESP_OK) return false;
  if (es8311_sample_frequency_config(h, clk.mclk_frequency, clk.sample_frequency) != ESP_OK) return false;
  es8311_microphone_config(h, false);
  // Кодек держим на 0 дБ (75 => регистр 0xBF): громкость задаёт синтезатор,
  // так сигнал не уходит в цифровое усиление и не хрипит.
  es8311_voice_volume_set(h, 75, NULL);
  return true;
}

static void amp(bool on) { digitalWrite(PA, on ? HIGH : LOW); }

// Синтез: треугольная волна, которую SOUND_BRIGHT "сжимает" к трапеции/меандру
// (звонче и громче на слух) + огибающая без щелчков.
// Возвращает false, если пришёл новый звук и текущий нужно прервать.
static bool render_note(const Note &n) {
  static int16_t buf[CHUNK_FRAMES * 2];
  static float phase = 0;
  const uint32_t total = (uint32_t)SAMPLE_RATE * n.ms / 1000;
  const uint32_t attack = SAMPLE_RATE * 4 / 1000;        // 4 мс
  const uint32_t release = total * 35 / 100;             // хвост 35 %
  // 31000 из 32767 — почти полный размах; кривая v^2 ближе к восприятию громкости на слух
  const float vol = constrain(volume, 0, 100) / 100.0f;
  const float amp0 = 31000.0f * vol * vol;
  const float drive = 1.0f + 5.0f * constrain(SOUND_BRIGHT, 0, 100) / 100.0f;

  for (uint32_t i = 0; i < total;) {
    uint32_t frames = min<uint32_t>(CHUNK_FRAMES, total - i);
    for (uint32_t k = 0; k < frames; k++, i++) {
      int16_t v = 0;
      if (n.f0) {
        float t = (float)i / total;
        float f = n.f0 + (n.f1 - n.f0) * t;
        phase += f / SAMPLE_RATE;
        if (phase >= 1.0f) phase -= 1.0f;
        float w = (4.0f * fabsf(phase - 0.5f) - 1.0f) * drive;
        if (w > 1.0f) w = 1.0f; else if (w < -1.0f) w = -1.0f;
        float env = 1.0f;
        if (i < attack) env = (float)i / attack;
        else if (i > total - release) env = (float)(total - i) / release;
        v = (int16_t)(w * env * amp0);
      }
      buf[k * 2] = buf[k * 2 + 1] = v;
    }
    i2s.write((uint8_t *)buf, frames * 4);
    if (uxQueueMessagesWaiting(queue) > 0) return false;
  }
  return true;
}

static void silence(uint32_t ms) { Note n = REST(0); n.ms = ms; render_note(n); }

static void audio_task(void *) {
  Sfx s;
  for (;;) {
    if (xQueueReceive(queue, &s, pdMS_TO_TICKS(1500)) != pdTRUE) {
      amp(false);                       // тишина 1.5 с — выключаем усилитель
      continue;
    }
    amp(true);
    silence(15);                        // даём усилителю проснуться без щелчка
    const Melody &m = MELODIES[s];
    for (uint8_t i = 0; i < m.count; i++)
      if (!render_note(m.notes[i])) break;
    silence(30);
  }
}

void audio_init() {
  prefs.begin("cfg", false);
  enabled = prefs.getBool("sound", true);
  volume = prefs.getUChar("vol", SOUND_VOLUME);

  pinMode(PA, OUTPUT);
  amp(false);

  // Пины как в примере Waveshare 08_ES8311
  i2s.setPins(BCLKPIN, WSPIN, DIPIN, DOPIN, MCLKPIN);
  if (!i2s.begin(I2S_MODE_STD, SAMPLE_RATE, I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO, I2S_STD_SLOT_BOTH)) {
    Serial.println("[audio] I2S init failed");
    return;
  }
  if (!codec_init()) {
    Serial.println("[audio] ES8311 init failed");
    return;
  }
  queue = xQueueCreate(4, sizeof(Sfx));
  xTaskCreatePinnedToCore(audio_task, "audio", 4096, NULL, 2, NULL, 1);
  ready = true;
  Serial.println("[audio] ready");
}

void audio_play(Sfx s) {
  if (!ready || !enabled || volume <= 0) return;
  xQueueSend(queue, &s, 0);
}

void audio_set_enabled(bool on) {
  enabled = on;
  prefs.putBool("sound", on);
}

bool audio_enabled() { return enabled; }

void audio_set_volume(int v) {
  volume = constrain(v, 0, 100);
  prefs.putUChar("vol", (uint8_t)volume);
}

int audio_volume() { return volume; }
