// Сгенерировано tools/png2lvgl.py — не редактировать вручную
#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
// Кадр в исходном размере (RGB565 + альфа, 3 байта на пиксель; у одноцветных — маска). ox/oy — левый верхний угол кадра
// в точках экрана относительно левого верхнего угла обычного яйца.
typedef struct { const uint8_t *data; int w, h, ox, oy; } AnimFrame;
// mono = 1: все видимые пиксели одного цвета (color, 0xRRGGBB). Тогда data — маска 1 бит на пиксель
// (ряды по (w+7)/8 байт, старший бит слева); на плате рисуется этим цветом (в 3 раза меньше памяти).
typedef struct { const AnimFrame *frames; int count; int mono; uint32_t color; } Anim;
extern const Anim anim_wobble;
#define HAVE_ANIM_WOBBLE 1
extern const Anim anim_shy;
#define HAVE_ANIM_SHY 1
extern const Anim anim_fx_vine;
#define HAVE_ANIM_FX_VINE 1
extern const Anim anim_fx_plant;
#define HAVE_ANIM_FX_PLANT 1
extern const Anim anim_fx_steam;
#define HAVE_ANIM_FX_STEAM 1
extern const Anim anim_fx_garland;
#define HAVE_ANIM_FX_GARLAND 1
extern const Anim anim_fx_lantern;
#define HAVE_ANIM_FX_LANTERN 1
extern const Anim anim_fx_star;
#define HAVE_ANIM_FX_STAR 1
extern const Anim anim_sleep;
#define HAVE_ANIM_SLEEP 1
#ifdef __cplusplus
}
#endif
