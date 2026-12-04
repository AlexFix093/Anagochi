#pragma once
// Модель питомца: шкалы, рост, сон, сохранение. Без графики — только логика.
#include <stdint.h>

enum PetStage : uint8_t { STAGE_EGG, STAGE_BABY, STAGE_CHILD, STAGE_TEEN, STAGE_ADULT };
enum PetMood  : uint8_t { MOOD_HAPPY, MOOD_OK, MOOD_SAD, MOOD_SICK, MOOD_SLEEPING };

struct PetState {
  uint32_t magic;        // проверка формата сохранения
  uint32_t bornAt;       // время рождения (сек)
  uint32_t lastUpdate;   // когда последний раз пересчитывали
  float satiety;         // сытость    0..100
  float fun;             // радость    0..100
  float hygiene;         // чистота    0..100
  float energy;          // энергия    0..100
  float health;          // здоровье   0..100
  bool  sleeping;
  uint32_t pets;         // сколько раз гладили (для статистики и сюрпризов)
};

enum PetResult : uint8_t { RES_OK, RES_SLEEPING, RES_FULL, RES_TIRED, RES_EGG };

class Pet {
public:
  void begin(uint32_t now);         // загрузка + "догнать" время офлайна
  void update(uint32_t now);        // вызывать раз в секунду
  void save();
  void reset(uint32_t now);         // новое яйцо

  PetResult feed();
  PetResult play();
  PetResult clean();
  PetResult toggleSleep();
  PetResult pat();                  // погладить
  void debugAdd(int stat, float delta);
  void shiftTime(int32_t delta);    // часы перевели: сдвигаем свои метки, чтобы не "прожить" лишние часы   // для превью/отладки: 0 сытость, 1 радость, 2 чистота

  const PetState &state() const { return s; }
  PetStage stage(uint32_t now) const;
  PetMood  mood() const;
  uint32_t ageDays(uint32_t now) const;

private:
  void simulate(float seconds);
  void markDirty() { dirty = true; }
  PetState s;
  bool dirty = false;
  uint32_t lastSave = 0;
};
