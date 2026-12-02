// Сгенерировано tools/png2lvgl.py — не редактировать вручную
#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
// Кадр в исходном размере (RGB565 + альфа, 3 байта на пиксель). ox/oy — сдвиг в точках экрана
// относительно положения обычного яйца (выровненного по низу-центру), чтобы точки опоры совпали.
typedef struct { const uint8_t *data; int w, h, ox, oy; } AnimFrame;
typedef struct { const AnimFrame *frames; int count; } Anim;
#ifdef __cplusplus
}
#endif
