#pragma once
// Мини-игра "Прогулка": пройти STEPS_GOAL шагов. Шаги считаются по акселерометру платы.
#include "pet.h"

void steps_game_start(Pet *pet);   // открыть экран игры (кнопка PLAY)
bool steps_game_active();
void steps_game_loop();            // вызывать в loop(): опрос датчика ~50 раз в секунду
void steps_game_debug_add(int n);  // для превью на компьютере: "сделать" n шагов
