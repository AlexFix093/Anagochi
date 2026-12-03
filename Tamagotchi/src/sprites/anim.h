// Сгенерировано tools/png2lvgl.py — не редактировать вручную
#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
// Кадр в исходном размере (RGB565 + альфа, 3 байта на пиксель). ox/oy — левый верхний угол кадра
// в точках экрана относительно левого верхнего угла обычного яйца.
typedef struct { const uint8_t *data; int w, h, ox, oy; } AnimFrame;
typedef struct { const AnimFrame *frames; int count; } Anim;
extern const Anim anim_wobble;
#define HAVE_ANIM_WOBBLE 1
extern const Anim anim_shy;
#define HAVE_ANIM_SHY 1
extern const Anim anim_sleep;
#define HAVE_ANIM_SLEEP 1
#ifdef __cplusplus
}
#endif
