#pragma once
#include "pet.h"

void ui_init(Pet *pet);
void ui_update(uint32_t now);    // раз в секунду: шкалы, лицо, часы
void ui_set_aod(bool on);        // режим ожидания: только часы и дата
