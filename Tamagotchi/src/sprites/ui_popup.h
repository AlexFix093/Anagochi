// Сгенерировано tools/png2lvgl.py — не редактировать вручную
#pragma once
#include <lvgl.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct { lv_img_dsc_t img; int16_t x, y; } PopupCell;   // ячейка и её место в окне (точки экрана)
extern const lv_img_dsc_t ui_popup_base;
extern const PopupCell ui_popup_cells[];
#define HAVE_UI_POPUP 1
#define POPUP_BARS 2
#define POPUP_CELLS 5
#define POPUP_CLOSE_X 213
#define POPUP_CLOSE_Y 9
#define POPUP_CLOSE_W 57
#define POPUP_CLOSE_H 57
#ifdef __cplusplus
}
#endif
