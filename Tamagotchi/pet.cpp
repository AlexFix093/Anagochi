#include "pet.h"
#include "config.h"
#include <Arduino.h>
#include <Preferences.h>

static const uint32_t PET_MAGIC = 0x50455431;  // "PET1" — поменять при изменении PetState
static Preferences prefs;

static float clamp100(float v) { return v < 0 ? 0 : (v > 100 ? 100 : v); }

void Pet::reset(uint32_t now) {
  s = {};
  s.magic = PET_MAGIC;
  s.bornAt = now;
  s.lastUpdate = now;
  s.satiety = 80; s.fun = 80; s.hygiene = 100; s.energy = 100; s.health = 100;
  dirty = true;
  save();
}

void Pet::begin(uint32_t now) {
  prefs.begin("pet", false);
  size_t n = prefs.getBytes("state", &s, sizeof(s));
  if (n != sizeof(s) || s.magic != PET_MAGIC) {
    reset(now);
    return;
  }
  // Пока устройство было выключено, время шло — догоняем (с ограничением)
  if (now > s.lastUpdate) {
    uint32_t off = now - s.lastUpdate;
    if (off > MAX_OFFLINE_CATCHUP_S) off = MAX_OFFLINE_CATCHUP_S;
    for (uint32_t t = 0; t < off; t += 60) simulate(min<uint32_t>(60, off - t));
  }
  s.lastUpdate = now;
  dirty = true;
}

void Pet::simulate(float sec) {
  const float h = sec / 3600.0f;
  s.satiety = clamp100(s.satiety - RATE_SATIETY_PER_H * h);
  s.hygiene = clamp100(s.hygiene - RATE_HYGIENE_PER_H * h);
  if (s.sleeping) {
    s.energy = clamp100(s.energy + RATE_ENERGY_SLEEP_H * h);
    s.fun    = clamp100(s.fun - RATE_FUN_PER_H * 0.3f * h);  // во сне скучает меньше
    if (s.energy >= 100) s.sleeping = false;                 // выспался — проснулся
  } else {
    s.energy = clamp100(s.energy - RATE_ENERGY_AWAKE_H * h);
    s.fun    = clamp100(s.fun - RATE_FUN_PER_H * h);
  }
  // Питомец не умирает (это подарок!) — только болеет и грустит
  bool neglected = s.satiety < 10 || s.hygiene < 10 || s.fun < 10;
  s.health = clamp100(s.health + (neglected ? -RATE_HEALTH_LOSS_H : RATE_HEALTH_GAIN_H) * h);
}

void Pet::update(uint32_t now) {
  if (now > s.lastUpdate) {
    simulate(now - s.lastUpdate);
    s.lastUpdate = now;
    dirty = true;
  }
  // Пишем во флеш не чаще раза в 5 минут (NVS сама выравнивает износ)
  if (dirty && now - lastSave >= 300) save();
}

void Pet::shiftTime(int32_t delta) {
  s.lastUpdate += delta;
  s.bornAt += delta;
  lastSave += delta;
  dirty = true;
}

void Pet::save() {
  if (!dirty) return;
  prefs.putBytes("state", &s, sizeof(s));
  lastSave = s.lastUpdate;
  dirty = false;
}

PetStage Pet::stage(uint32_t now) const {
#if EGG_FOREVER
  (void)now;
  return STAGE_EGG;
#endif
  uint32_t age = now > s.bornAt ? now - s.bornAt : 0;
  if (age < STAGE_EGG_S)   return STAGE_EGG;
  if (age < STAGE_BABY_S)  return STAGE_BABY;
  if (age < STAGE_CHILD_S) return STAGE_CHILD;
  if (age < STAGE_TEEN_S)  return STAGE_TEEN;
  return STAGE_ADULT;
}

uint32_t Pet::ageDays(uint32_t now) const { return now > s.bornAt ? (now - s.bornAt) / 86400 : 0; }

PetMood Pet::mood() const {
  if (s.sleeping) return MOOD_SLEEPING;
  if (s.health < 30) return MOOD_SICK;
  // Энергия на экране не показывается и кнопкой не восстанавливается — в настроение не входит
  float lo = min(min(s.satiety, s.fun), s.hygiene);
  if (lo < 25) return MOOD_SAD;
  if (lo > 60) return MOOD_HAPPY;
  return MOOD_OK;
}

PetResult Pet::feed() {
  if (s.sleeping) return RES_SLEEPING;
  if (s.satiety > 90) { s.fun = clamp100(s.fun - 2); markDirty(); return RES_FULL; }
  s.satiety = clamp100(s.satiety + 25);
  s.hygiene = clamp100(s.hygiene - 3);
  markDirty(); save();
  return RES_OK;
}

PetResult Pet::play() {
  if (s.sleeping) return RES_SLEEPING;
  s.fun     = clamp100(s.fun + 15);
  s.satiety = clamp100(s.satiety - 5);
  markDirty(); save();
  return RES_OK;
}

void Pet::debugAdd(int stat, float delta) {
  float *v = stat == 0 ? &s.satiety : stat == 1 ? &s.fun : &s.hygiene;
  *v = clamp100(*v + delta);
  markDirty();
}

PetResult Pet::clean() {
  s.hygiene = 100;
  s.fun = clamp100(s.fun + 2);
  markDirty(); save();
  return RES_OK;
}

PetResult Pet::toggleSleep() {
  s.sleeping = !s.sleeping;
  markDirty(); save();
  return RES_OK;
}

PetResult Pet::pat() {
  if (s.sleeping) return RES_SLEEPING;
  s.fun = clamp100(s.fun + 3);
  s.pets++;
  markDirty();
  return RES_OK;
}
