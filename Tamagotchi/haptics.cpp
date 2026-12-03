// DRV2605L напрямую через регистры (без сторонних библиотек).
// Эффекты — из встроенной библиотеки TI (номера 1..123, см. даташит DRV2605L, табл. 11.2).
#include "haptics.h"
#include "config.h"
#include <Arduino.h>
#include <Wire.h>

#define DRV_ADDR        0x5A
#define REG_STATUS      0x00
#define REG_MODE        0x01
#define REG_RTPIN       0x02
#define REG_LIBRARY     0x03
#define REG_WAVESEQ1    0x04   // ..0x0B — до 8 эффектов подряд
#define REG_GO          0x0C
#define REG_OVERDRIVE   0x0D
#define REG_SUSTAINPOS  0x0E
#define REG_SUSTAINNEG  0x0F
#define REG_BREAK       0x10
#define REG_AUDIOMAX    0x13
#define REG_FEEDBACK    0x1A
#define REG_CONTROL3    0x1D

static TwoWire &bus = Wire1;   // вторая шина I2C
static bool ok = false;

static bool wr(uint8_t reg, uint8_t val) {
  bus.beginTransmission(DRV_ADDR);
  bus.write(reg);
  bus.write(val);
  return bus.endTransmission() == 0;
}

static int rd(uint8_t reg) {
  bus.beginTransmission(DRV_ADDR);
  bus.write(reg);
  if (bus.endTransmission(false) != 0) return -1;
  if (bus.requestFrom(DRV_ADDR, 1) != 1) return -1;
  return bus.read();
}

// Последовательности эффектов (0 — конец). Можно менять на вкус: номера из таблицы TI.
static const uint8_t SEQ_TICK[] = { 24, 0 };          // Sharp Tick 1
static const uint8_t SEQ_PET[]  = { 7, 0 };           // Soft Bump 100%
static const uint8_t SEQ_EAT[]  = { 10, 0 };          // Double Click 100%
static const uint8_t SEQ_PLAY[] = { 12, 0 };          // Triple Click 100%
static const uint8_t SEQ_WASH[] = { 52, 0 };          // Pulsing Strong 1
static const uint8_t SEQ_NO[]   = { 27, 0 };          // Short Double Click Strong 1
static const uint8_t SEQ_WAKE[] = { 7, 0 };           // Soft Bump 100%
static const uint8_t SEQ_LOVE[] = { 7, 0x80 | 15, 7, 0 };  // мягкий тук — пауза 150 мс — тук

static const uint8_t *SEQS[] = { SEQ_TICK, SEQ_PET, SEQ_EAT, SEQ_PLAY, SEQ_WASH, SEQ_NO, SEQ_WAKE, SEQ_LOVE };

void haptics_init() {
#if HAPTICS_ENABLED
  bus.begin(HAPTICS_SDA, HAPTICS_SCL, 400000);
  int st = rd(REG_STATUS);
  if (st < 0) {
    Serial.println("[haptics] DRV2605 not found (check IO17=SDA, IO18=SCL, 3V3, GND)");
    return;
  }
  ok = wr(REG_MODE, 0x00);                  // выйти из standby, режим "внутренний запуск"
  wr(REG_RTPIN, 0x00);
  wr(REG_WAVESEQ1, 0);
  wr(REG_OVERDRIVE, 0);
  wr(REG_SUSTAINPOS, 0);
  wr(REG_SUSTAINNEG, 0);
  wr(REG_BREAK, 0);
  wr(REG_AUDIOMAX, 0x64);
  int fb = rd(REG_FEEDBACK), c3 = rd(REG_CONTROL3);
#if HAPTICS_MOTOR_LRA
  wr(REG_FEEDBACK, (uint8_t)(fb | 0x80));   // LRA
  wr(REG_LIBRARY, 6);                       // библиотека для LRA
#else
  wr(REG_FEEDBACK, (uint8_t)(fb & 0x7F));   // ERM (моторчик с грузиком)
  wr(REG_CONTROL3, (uint8_t)(c3 | 0x20));   // ERM в открытом цикле — без калибровки
  wr(REG_LIBRARY, 5);                       // библиотека A для ERM
#endif
  Serial.printf("[haptics] DRV2605 OK (id %d, %s)\n", (st >> 5) & 7, HAPTICS_MOTOR_LRA ? "LRA" : "ERM");
  haptics_play(HAP_TICK);                   // короткий "тик" при старте — значит, всё подключено
#endif
}

void haptics_play(Hap h) {
  if (!ok || h < 0 || h >= (int)(sizeof(SEQS) / sizeof(SEQS[0]))) return;
  const uint8_t *s = SEQS[h];
  uint8_t i = 0;
  for (; i < 8 && s[i]; i++) wr(REG_WAVESEQ1 + i, s[i]);
  if (i < 8) wr(REG_WAVESEQ1 + i, 0);
  wr(REG_GO, 1);
}

bool haptics_ok() { return ok; }

// Непрерывная вибрация (Real-Time Playback): сила задаётся числом и меняется на лету.
static bool rtp = false;
static int  rtpLast = -1;
void haptics_level(float level) {
  if (!ok) return;
  if (level < 0) level = 0;
  if (level > 1) level = 1;
  const int v = (int)(level * 0x7F);       // 0..127 (знаковый формат: положительная сила)
  if (!rtp) { wr(REG_MODE, 0x05); rtp = true; rtpLast = -1; }
  if (abs(v - rtpLast) < 3) return;         // не дёргаем шину по мелочам
  rtpLast = v;
  wr(REG_RTPIN, (uint8_t)v);
}

void haptics_stop() {
  if (!ok || !rtp) return;
  wr(REG_RTPIN, 0);
  wr(REG_MODE, 0x00);                       // обратно: эффекты из библиотеки
  rtp = false;
}
