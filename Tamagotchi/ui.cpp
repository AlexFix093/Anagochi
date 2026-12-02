// Интерфейс на LVGL 8.4 для круглого экрана 466x466.
// Питомец пока нарисован примитивами LVGL (заглушка) — на этапе графики заменим на спрайты.
#include "ui.h"
#include "hal.h"
#include "config.h"
#include "audio.h"
#include <Arduino.h>
#include <lvgl.h>
#include <time.h>
#include <math.h>
#ifdef ARDUINO
#include <esp_heap_caps.h>
#endif
#include "src/sprites/sprites.h"
#include "src/sprites/ui_bars.h"

static Pet *pet;

#define C_BG       lv_color_hex(0x000000)
#define C_SATIETY  lv_color_hex(0xFFB347)
#define C_FUN      lv_color_hex(0xFF6FA8)
#define C_HYGIENE  lv_color_hex(0x5BC0EB)
#define C_EYE      lv_color_hex(0x1E1E2A)

#define PET_Y      (-30)     // центр питомца чуть выше центра экрана

static lv_obj_t *arcSatiety, *arcFun, *arcHygiene;   // запасной вариант, если нет памяти под пиксельные полоски

// ---------------- Пиксельные полоски (art/ui/ui_bars_*.png) ----------------
// Картинки хранятся в исходном размере; здесь собираем кадр ×3: пустые полоски + горящие ячейки.
// Каждая ячейка = 20%. Все полоски гаснут справа налево (по часовой — с дальнего конца).
#define BARS_SCALE 3
static const bool BAR_REVERSE[3] = { false, false, false };
static lv_obj_t    *barsObj = nullptr;
static lv_img_dsc_t barsImg;
static uint8_t     *barsBuf = nullptr;
static int          barsLit[3] = { -1, -1, -1 };

static void *alloc_big(size_t n);

static bool bars_init(lv_obj_t *parent) {
  const int W = ui_bars_w * BARS_SCALE, H = ui_bars_h * BARS_SCALE;
#ifdef ARDUINO
  barsBuf = (uint8_t *)heap_caps_malloc((size_t)W * H * 3, MALLOC_CAP_SPIRAM);   // меняются редко — PSRAM
#else
  barsBuf = (uint8_t *)alloc_big((size_t)W * H * 3);
#endif
  if (!barsBuf) return false;
  memset(&barsImg, 0, sizeof(barsImg));
  barsImg.header.cf = LV_IMG_CF_TRUE_COLOR_ALPHA;
  barsImg.header.w = W;
  barsImg.header.h = H;
  barsImg.data_size = (uint32_t)W * H * 3;
  barsImg.data = barsBuf;
  barsObj = lv_img_create(parent);
  lv_obj_set_pos(barsObj, ui_bars_x * BARS_SCALE - 1, ui_bars_y * BARS_SCALE - 1);   // пиксель арта x -> точка 3x-1
  return true;
}

static void bars_render() {
  const int W = ui_bars_w * BARS_SCALE;
  for (int y = 0; y < ui_bars_h; y++)
    for (int x = 0; x < ui_bars_w; x++) {
      const int i = y * ui_bars_w + x;
      const uint8_t lab = ui_bars_label[i];
      bool lit = false;
      if (lab != 0xFF) {
        int bar = lab / ui_bars_cells, cell = lab % ui_bars_cells;
        if (BAR_REVERSE[bar]) cell = ui_bars_cells - 1 - cell;
        lit = cell < barsLit[bar];
      }
      const uint8_t *p = (lit ? ui_bars_full : ui_bars_empty) + i * 3;
      for (int dy = 0; dy < BARS_SCALE; dy++) {
        uint8_t *o = barsBuf + ((size_t)(y * BARS_SCALE + dy) * W + x * BARS_SCALE) * 3;
        for (int dx = 0; dx < BARS_SCALE; dx++, o += 3) { o[0] = p[0]; o[1] = p[1]; o[2] = p[2]; }
      }
    }
  lv_img_cache_invalidate_src(&barsImg);
  lv_img_set_src(barsObj, &barsImg);
  lv_obj_invalidate(barsObj);
}

// Сколько ячеек горит: 100% — все 5, 80% — 4, ... любое значение больше 0 — хотя бы одна
static int cells_for(float v) {
  int n = (int)ceilf(v / (100.0f / ui_bars_cells) - 0.001f);
  return n < 0 ? 0 : (n > ui_bars_cells ? ui_bars_cells : n);
}

static void bars_update(float a, float b, float c) {
  int lit[3] = { cells_for(a), cells_for(b), cells_for(c) };
  if (lit[0] == barsLit[0] && lit[1] == barsLit[1] && lit[2] == barsLit[2]) return;
  memcpy(barsLit, lit, sizeof(lit));
  bars_render();
}
static lv_obj_t *lblBubble, *lblZzz;
static lv_obj_t *mainScr, *aodScr, *aodBox, *aodTime, *aodDate, *aodHint;   // экран "часы" в режиме ожидания
static bool aodOn = false;
static lv_obj_t *body, *eyeL, *eyeR, *mouth, *cheekL, *cheekR;
static lv_obj_t *eggImg;   // спрайт яйца (art/egg)
static lv_timer_t *bubbleTimer;
static int curStage = -1, curMood = -1;
static int eyeOpenH = 28;

// ---------------- Вспомогательное ----------------
static lv_obj_t *make_circle(lv_obj_t *parent, int w, int h, lv_color_t c) {
  lv_obj_t *o = lv_obj_create(parent);
  lv_obj_remove_style_all(o);
  lv_obj_set_size(o, w, h);
  lv_obj_set_style_radius(o, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_color(o, c, 0);
  lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
  lv_obj_clear_flag(o, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
  return o;
}

// Дуга-шкала по краю экрана. Углы LVGL: 0° = "3 часа", по часовой стрелке.
static lv_obj_t *make_stat_arc(int start, int end, lv_color_t c) {
  lv_obj_t *a = lv_arc_create(lv_scr_act());
  lv_obj_set_size(a, 446, 446);
  lv_obj_center(a);
  lv_arc_set_rotation(a, 0);
  lv_arc_set_bg_angles(a, start, end);
  lv_arc_set_range(a, 0, 100);
  lv_obj_remove_style(a, NULL, LV_PART_KNOB);
  lv_obj_clear_flag(a, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_style_arc_width(a, 12, LV_PART_MAIN);
  lv_obj_set_style_arc_width(a, 12, LV_PART_INDICATOR);
  lv_obj_set_style_arc_color(a, lv_color_mix(c, C_BG, 50), LV_PART_MAIN);
  lv_obj_set_style_arc_color(a, c, LV_PART_INDICATOR);
  return a;
}

static void bubble_hide_cb(lv_timer_t *) {
  lv_obj_add_flag(lblBubble, LV_OBJ_FLAG_HIDDEN);
  lv_timer_pause(bubbleTimer);
}

static void say(const char *text) {
  lv_label_set_text(lblBubble, text);
  lv_obj_clear_flag(lblBubble, LV_OBJ_FLAG_HIDDEN);
  lv_timer_reset(bubbleTimer);
  lv_timer_resume(bubbleTimer);
}

// ---------------- Анимации ----------------
static void anim_translate_y(void *o, int32_t v) { lv_obj_set_style_translate_y((lv_obj_t *)o, v, 0); }
static void anim_height(void *o, int32_t v)      { lv_obj_set_height((lv_obj_t *)o, v); }
static void anim_opa(void *o, int32_t v)         { lv_obj_set_style_opa((lv_obj_t *)o, v, 0); }

static void start_idle_bounce() {
  lv_anim_del(body, anim_translate_y);
  if (curStage == STAGE_EGG) {           // яйцо не прыгает на месте — оно дышит (см. breath_cb)
    lv_obj_set_style_translate_y(body, 0, 0);
    return;
  }
  lv_anim_t a;
  lv_anim_init(&a);
  lv_anim_set_var(&a, body);
  lv_anim_set_exec_cb(&a, anim_translate_y);
  lv_anim_set_values(&a, 0, -10);
  lv_anim_set_time(&a, 900);
  lv_anim_set_playback_time(&a, 900);
  lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE);
  lv_anim_set_path_cb(&a, lv_anim_path_ease_in_out);
  lv_anim_start(&a);
}

static void jump() {
  lv_anim_del(body, anim_translate_y);
  lv_anim_t a;
  lv_anim_init(&a);
  lv_anim_set_var(&a, body);
  lv_anim_set_exec_cb(&a, anim_translate_y);
  lv_anim_set_values(&a, 0, -45);
  lv_anim_set_time(&a, 220);
  lv_anim_set_playback_time(&a, 260);
  lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
  lv_anim_set_ready_cb(&a, [](lv_anim_t *) { start_idle_bounce(); });
  lv_anim_start(&a);
}

static void blink_cb(lv_timer_t *t) {
  lv_timer_set_period(t, 2500 + random(4000));     // моргает в случайные моменты
  if (pet->state().sleeping || curStage == STAGE_EGG) return;
  lv_obj_t *eyes[2] = { eyeL, eyeR };
  for (lv_obj_t *e : eyes) {
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, e);
    lv_anim_set_exec_cb(&a, anim_height);
    lv_anim_set_values(&a, eyeOpenH, 4);
    lv_anim_set_time(&a, 80);
    lv_anim_set_playback_time(&a, 100);
    lv_anim_start(&a);
  }
}

// ---------------- Дыхание и покачивание яйца ----------------
// Дыхание: кадры не хранятся. Есть один рабочий буфер; при каждом шаге дыхания исходный
// спрайт заново "растягивается" в него: шире до BREATH_PX точек с каждой стороны и ниже до
// BREATH_DROP. Дробные положения — полупрозрачным краем, поэтому 24 ступени глубины и плавно.
// Каждая строка расширяется внутри своей ширины, поэтому обводка остаётся гладкой.
// Покачивание — поворот картинки вокруг нижней точки, затухающие колебания.
#define BREATH_PX     6         // насколько шире на вдохе, точек экрана с каждой стороны
#define BREATH_DROP   3         // насколько ниже на вдохе, точек экрана
#define BREATH_FRAMES 24        // кадров от выдоха до вдоха (дробные положения — полупрозрачным краем)
#define SPR_BPP       3         // LV_IMG_CF_TRUE_COLOR_ALPHA при 16 битах: 2 байта цвета + альфа

static lv_img_dsc_t breathImg;  // единственный рабочий кадр: перерисовывается при каждом шаге дыхания
static uint8_t *breathBuf = nullptr;
static float breathPhase = 0;   // 0..1 — положение в цикле вдох-выдох
static int   breathShown = -1;
static bool wobbling = false;
static int  wobbleAmp = 0;      // амплитуда в десятых долях градуса

static void *alloc_big(size_t n) {
#ifdef ARDUINO
  // Сначала быстрая встроенная память (если остаётся запас 64 КБ), иначе PSRAM
  if (heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT) > n + 64 * 1024) {
    void *p = heap_caps_malloc(n, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (p) return p;
  }
  return heap_caps_malloc(n, MALLOC_CAP_SPIRAM);
#else
  return malloc(n);
#endif
}

// ---- сборка кадров дыхания ----
// Строка спрайта, расширенная на целое число точек e с каждой стороны: повторяем пиксели
// на 1/4 и 3/4 ширины строки, поэтому обводка сдвигается наружу целиком и остаётся гладкой.
static const uint8_t *bsrc;
static int bW, bH, bOW, bQ, bMaxSpan;
static int16_t bL[400], bR[400];

static void breath_line(int sy, int e, uint8_t *o) {        // o: bOW пикселей
  memset(o, 0, (size_t)bOW * SPR_BPP);
  if (sy < 0 || bL[sy] < 0) return;
  const int span = bR[sy] - bL[sy] + 1;
  const int p1 = bL[sy] + span / 4, p2 = bL[sy] + span * 3 / 4;
  const int off = BREATH_PX - e;
  const uint8_t *row = bsrc + (size_t)sy * bW * SPR_BPP;
  for (int i = 0; i < bW + 2 * e; i++) {
    int sx;
    if (i < p1) sx = i;
    else if (i < p1 + e) sx = p1;
    else if (i < p2 + e) sx = i - e;
    else if (i < p2 + 2 * e) sx = p2;
    else sx = i - 2 * e;
    memcpy(o + (i + off) * SPR_BPP, row + sx * SPR_BPP, SPR_BPP);
  }
}

// Смешать две строки: t=0 — первая, t=1 — вторая. Прозрачный пиксель берёт цвет соседа,
// чтобы края не темнели.
static void blend_lines(const uint8_t *a, const uint8_t *b, float t, uint8_t *o) {
  for (int i = 0; i < bOW; i++, a += 3, b += 3, o += 3) {
    uint8_t aa = a[2], ba = b[2];
    if (aa == 0 && ba == 0) { o[0] = o[1] = o[2] = 0; continue; }
    uint16_t ca = a[0] | (a[1] << 8), cb = b[0] | (b[1] << 8);
    if (aa == 0) ca = cb;
    if (ba == 0) cb = ca;
    int r = (int)(((ca >> 11) & 31) * (1 - t) + ((cb >> 11) & 31) * t + 0.5f);
    int g = (int)(((ca >> 5) & 63) * (1 - t) + ((cb >> 5) & 63) * t + 0.5f);
    int bl = (int)((ca & 31) * (1 - t) + (cb & 31) * t + 0.5f);
    uint16_t c = (r << 11) | (g << 5) | bl;
    o[0] = c & 0xFF; o[1] = c >> 8;
    o[2] = (uint8_t)(aa * (1 - t) + ba * t + 0.5f);
  }
}

// Строка oy кадра с дробным расширением E (для самой широкой строки) и опусканием d (целое)
static void breath_row_at(int oy, int d, float E, uint8_t *o, uint8_t *t0, uint8_t *t1) {
  int sy = (oy < d) ? -1 : (oy < bQ + d ? oy - d : oy);
  if (sy < 0 || bL[sy] < 0) { memset(o, 0, (size_t)bOW * SPR_BPP); return; }
  const float er = E * (bR[sy] - bL[sy] + 1) / bMaxSpan;   // узкие строки расширяются меньше
  const int e0 = (int)er;
  const float t = er - e0;
  breath_line(sy, e0, t0);
  if (t < 0.01f || e0 >= BREATH_PX) { memcpy(o, t0, (size_t)bOW * SPR_BPP); return; }
  breath_line(sy, e0 + 1, t1);
  blend_lines(t0, t1, t, o);
}

static bool breath_init(const lv_img_dsc_t *src) {
  bsrc = src->data; bW = src->header.w; bH = src->header.h; bOW = bW + 2 * BREATH_PX;
  if (bH > 400 || bOW > 400) return false;
  bMaxSpan = 1;
  for (int y = 0; y < bH; y++) {
    bL[y] = -1; bR[y] = -1;
    for (int x = 0; x < bW; x++)
      if (bsrc[(y * bW + x) * SPR_BPP + 2] >= 128) { if (bL[y] < 0) bL[y] = x; bR[y] = x; }
    if (bL[y] >= 0) bMaxSpan = max(bMaxSpan, bR[y] - bL[y] + 1);
  }
  bQ = bH * 78 / 100;                         // строки убираем в белой части под лапкой
  const size_t size = (size_t)bOW * bH * SPR_BPP;
  breathBuf = (uint8_t *)alloc_big(size);
  if (!breathBuf) return false;
  breathImg = *src;
  breathImg.header.w = bOW;
  breathImg.data = breathBuf;
  breathImg.data_size = size;
  return true;
}

// Перерисовать рабочий кадр для глубины вдоха k (0 = выдох, BREATH_FRAMES-1 = полный вдох)
static void breath_render(int k) {
  static uint8_t ra[400 * SPR_BPP], rb[400 * SPR_BPP], t0[400 * SPR_BPP], t1[400 * SPR_BPP];
  const float f = (float)k / (BREATH_FRAMES - 1);
  const float E = f * BREATH_PX;
  const float D = f * BREATH_DROP;
  const int d0 = (int)D;
  const float td = D - d0;
  for (int oy = 0; oy < bH; oy++) {
    uint8_t *o = breathBuf + (size_t)oy * bOW * SPR_BPP;
    breath_row_at(oy, d0, E, ra, t0, t1);
    if (td < 0.01f) { memcpy(o, ra, (size_t)bOW * SPR_BPP); continue; }
    breath_row_at(oy, d0 + 1, E, rb, t0, t1);
    blend_lines(ra, rb, td, o);
  }
}

// ---- щёчки: плавный переход egg_idle -> egg_shy ----
// Дыхание читает спрайт из mixBuf. Спрайты отличаются только щёчками (несколько сотен точек),
// поэтому при смене "румянца" пересчитываем только их.
static uint8_t  *mixBuf = nullptr;
static uint32_t *mixIdx = nullptr;      // номера отличающихся пикселей
static int       mixCount = 0;
static float     blushNow = 0;
static float     squish = 0;            // 0..1 — "ёжится": добавка к глубине дыхания
static bool      breathDirty = false;   // кадр надо перерисовать, даже если глубина та же

static void blush_init() {
  const lv_img_dsc_t *a = &spr_egg_idle_0, *b = &spr_egg_shy;
  if (a->header.w != b->header.w || a->header.h != b->header.h) return;   // спрайты разного размера
  const int n = a->header.w * a->header.h;
  int cnt = 0;
  for (int i = 0; i < n; i++) if (memcmp(a->data + i * SPR_BPP, b->data + i * SPR_BPP, SPR_BPP)) cnt++;
  mixBuf = (uint8_t *)alloc_big((size_t)n * SPR_BPP);
  mixIdx = (uint32_t *)alloc_big((size_t)cnt * sizeof(uint32_t) + 4);
  if (!mixBuf || !mixIdx) { mixBuf = nullptr; return; }
  memcpy(mixBuf, a->data, (size_t)n * SPR_BPP);
  for (int i = 0; i < n; i++) if (memcmp(a->data + i * SPR_BPP, b->data + i * SPR_BPP, SPR_BPP)) mixIdx[mixCount++] = i;
  bsrc = mixBuf;                         // дыхание теперь читает из смеси
}

static void set_blush(float t) {
  if (!mixBuf || fabsf(t - blushNow) < 0.02f) return;
  blushNow = t;
  const uint8_t *a = spr_egg_idle_0.data, *b = spr_egg_shy.data;
  for (int j = 0; j < mixCount; j++) {
    const uint32_t i = mixIdx[j] * SPR_BPP;
    uint16_t ca = a[i] | (a[i + 1] << 8), cb = b[i] | (b[i + 1] << 8);
    int r  = (int)(((ca >> 11) & 31) * (1 - t) + ((cb >> 11) & 31) * t + 0.5f);
    int g  = (int)(((ca >> 5) & 63) * (1 - t) + ((cb >> 5) & 63) * t + 0.5f);
    int bl = (int)((ca & 31) * (1 - t) + (cb & 31) * t + 0.5f);
    uint16_t c = (r << 11) | (g << 5) | bl;
    mixBuf[i] = c & 0xFF; mixBuf[i + 1] = c >> 8;
    mixBuf[i + 2] = (uint8_t)(a[i + 2] * (1 - t) + b[i + 2] * t + 0.5f);
  }
  breathDirty = true;
}

// ---- стеснение от касания (~2.2 с): ёжится, отклоняется от пальца, дрожит, краснеет ----
static int shyDir = 1;                  // +1 — наклон вправо (палец слева), -1 — влево
static bool shyPlaying = false;         // пока играет — новые касания яйца игнорируются

static float ramp(float t, float a, float b) {          // 0 до a, плавно 0..1 между a и b, 1 после
  if (t <= a) return 0;
  if (t >= b) return 1;
  float x = (t - a) / (b - a);
  return x * x * (3 - 2 * x);
}

static void shy_exec(void *, int32_t ms) {
  const float t = (float)ms;
  // ёжится: быстро "присел" и отпустил
  squish = (t < 120) ? t / 120.0f : 1.0f - ramp(t, 120, 450);
  // наклон от пальца: 8°, держит, плавно возвращается; во время удержания мелко дрожит
  float lean = ramp(t, 0, 260) * (1.0f - ramp(t, 1500, 2050));
  float tremble = (t > 260 && t < 1400) ? 12.0f * sinf(t * 2 * 3.14159f / 70.0f) : 0;
  lv_img_set_angle(eggImg, (int16_t)(shyDir * (80.0f * lean) + tremble));
  // щёчки: проявляются за 0.3 с, держатся, гаснут к концу
  set_blush(ramp(t, 0, 300) * (1.0f - ramp(t, 1500, 2150)));
}

static void shy_ready(lv_anim_t *) {
  shyPlaying = false;
  lv_img_set_angle(eggImg, 0);
  squish = 0;
  set_blush(0);
  wobbling = false;
}

static void egg_shy(int touchX) {
  if (curStage != STAGE_EGG) return;
  lv_area_t a;
  lv_obj_get_coords(eggImg, &a);
  shyDir = (touchX < (a.x1 + a.x2) / 2) ? 1 : -1;      // отклоняется в сторону от пальца
  wobbling = true;                                     // случайное покачивание не мешает
  shyPlaying = true;
  lv_anim_del(eggImg, NULL);
  lv_anim_t an;
  lv_anim_init(&an);
  lv_anim_set_var(&an, eggImg);
  lv_anim_set_exec_cb(&an, shy_exec);
  lv_anim_set_values(&an, 0, 2200);
  lv_anim_set_time(&an, 2200);
  lv_anim_set_ready_cb(&an, shy_ready);
  lv_anim_start(&an);
}

// Смена кадра яйца. lv_img_set_src сбрасывает точку поворота в центр,
// поэтому каждый раз возвращаем её вниз — так покачивание и дыхание идут одновременно.
static void set_egg_frame(const lv_img_dsc_t *f) {
  lv_img_set_src(eggImg, f);
  lv_img_set_pivot(eggImg, f->header.w / 2, f->header.h - 1);
}

#define BREATH_TICK_MS 30
static void breath_cb(lv_timer_t *) {
  if (curStage != STAGE_EGG) return;      // дышит всегда, в том числе во время покачивания
  // Период вдох+выдох: 3 с, во сне 4.6 с
  const float period = pet->state().sleeping ? 4600.0f : 3000.0f;
  breathPhase += BREATH_TICK_MS / period;
  if (breathPhase >= 1.0f) breathPhase -= 1.0f;
  float depth = (1.0f - cosf(breathPhase * 2 * 3.14159f)) * 0.5f;   // 0..1..0
  depth = depth + squish * (1.0f - depth);                         // "ёжится" поверх дыхания
  if (!breathBuf) return;                 // не хватило памяти — яйцо просто не дышит
  int idx = (int)(depth * (BREATH_FRAMES - 1) + 0.5f);
  if (idx != breathShown || breathDirty) {   // перерисовываем, когда глубина или румянец сменились
    breathShown = idx;
    breathDirty = false;
#ifdef ARDUINO
    extern uint32_t g_perfBreathUs;
    uint32_t tb = micros();
    breath_render(idx);
    g_perfBreathUs += micros() - tb;
#else
    breath_render(idx);
#endif
    lv_img_cache_invalidate_src(&breathImg);
    if (lv_img_get_src(eggImg) != &breathImg) set_egg_frame(&breathImg);
    else lv_obj_invalidate(eggImg);
  }
}

static void wobble_exec(void *, int32_t v) {          // v: 0..1000 — прогресс
  float t = v / 1000.0f;
  float a = wobbleAmp * sinf(t * 2.5f * 2 * 3.14159f) * (1.0f - t);
  lv_img_set_angle(eggImg, (int16_t)a);
}

static void wobble_ready(lv_anim_t *) {
  lv_img_set_angle(eggImg, 0);
  wobbling = false;
}

static void egg_wobble(bool strong) {
  if (curStage != STAGE_EGG) return;
  wobbling = true;
  wobbleAmp = strong ? 120 : 70;                         // 12° от касания, 7° само по себе
  lv_anim_del(eggImg, wobble_exec);
  lv_anim_t a;
  lv_anim_init(&a);
  lv_anim_set_var(&a, eggImg);
  lv_anim_set_exec_cb(&a, wobble_exec);
  lv_anim_set_values(&a, 0, 1000);
  lv_anim_set_time(&a, strong ? 1100 : 1300);
  lv_anim_set_ready_cb(&a, wobble_ready);
  lv_anim_start(&a);
}

static void wobble_timer_cb(lv_timer_t *t) {
  lv_timer_set_period(t, 15000 + random(5000));        // раз в 15–20 секунд
  if (curStage == STAGE_EGG && !pet->state().sleeping && !wobbling) egg_wobble(false);
}

// ---------------- Внешний вид ----------------
static void apply_stage(PetStage st) {
  static const int sizes[]          = { 130, 110, 135, 160, 180 };
  static const uint32_t colors[]    = { 0xFFF3D6, 0xFFD1DC, 0xFFC1D9, 0xE8B4FF, 0xC9A7FF };
  int sz = sizes[st];
  bool egg = (st == STAGE_EGG);

  if (egg) {
    // Яйцо — нарисованный спрайт: тело становится прозрачной "рамкой" под картинку
    lv_obj_set_size(body, spr_egg_idle_0.header.w + 2 * BREATH_PX, spr_egg_idle_0.header.h);   // с запасом под "вдох"
    lv_anim_del(body, anim_translate_y);
    lv_obj_set_style_translate_y(body, 0, 0);
    lv_obj_set_style_bg_opa(body, LV_OPA_TRANSP, 0);
    lv_obj_clear_flag(eggImg, LV_OBJ_FLAG_HIDDEN);
  } else {
    lv_obj_set_size(body, sz, sz * 9 / 10);
    lv_obj_set_style_bg_opa(body, LV_OPA_COVER, 0);
    lv_obj_add_flag(eggImg, LV_OBJ_FLAG_HIDDEN);
    if (!lv_anim_get(body, anim_translate_y)) start_idle_bounce();
  }
  lv_obj_set_style_bg_color(body, lv_color_hex(colors[st]), 0);
  lv_obj_set_style_radius(body, sz * 2 / 5, 0);
  lv_obj_align(body, LV_ALIGN_CENTER, 0, PET_Y);

  eyeOpenH = sz / 5;
  int eyeW = sz / 7;
  lv_obj_set_size(eyeL, eyeW, eyeOpenH);
  lv_obj_set_size(eyeR, eyeW, eyeOpenH);
  lv_obj_align(eyeL, LV_ALIGN_CENTER, -sz / 5, -sz / 12);
  lv_obj_align(eyeR, LV_ALIGN_CENTER,  sz / 5, -sz / 12);
  lv_obj_set_size(cheekL, sz / 7, sz / 12);
  lv_obj_set_size(cheekR, sz / 7, sz / 12);
  lv_obj_align(cheekL, LV_ALIGN_CENTER, -sz / 3, sz / 12);
  lv_obj_align(cheekR, LV_ALIGN_CENTER,  sz / 3, sz / 12);
  lv_obj_set_size(mouth, sz / 4, sz / 4);

  lv_obj_t *face[] = { eyeL, eyeR, mouth, cheekL, cheekR };
  for (lv_obj_t *o : face) {
    if (egg) lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
    else     lv_obj_clear_flag(o, LV_OBJ_FLAG_HIDDEN);
  }
  curMood = -1;  // перерисовать лицо
}

static void apply_mood(PetMood m) {
  int sz = lv_obj_get_width(body);
  bool sleeping = (m == MOOD_SLEEPING);
  int eh = sleeping ? 4 : (m == MOOD_SAD || m == MOOD_SICK ? eyeOpenH * 2 / 3 : eyeOpenH);
  lv_obj_set_height(eyeL, eh);
  lv_obj_set_height(eyeR, eh);

  // Рот — это дуга: нижняя половина круга = улыбка, верхняя = грусть
  if (m == MOOD_HAPPY || m == MOOD_OK) {
    lv_arc_set_bg_angles(mouth, m == MOOD_HAPPY ? 20 : 50, m == MOOD_HAPPY ? 160 : 130);
    lv_obj_align(mouth, LV_ALIGN_CENTER, 0, -sz / 30);
  } else if (sleeping) {
    lv_arc_set_bg_angles(mouth, 60, 120);
    lv_obj_align(mouth, LV_ALIGN_CENTER, 0, -sz / 30);
  } else {
    lv_arc_set_bg_angles(mouth, 220, 320);
    lv_obj_align(mouth, LV_ALIGN_CENTER, 0, sz / 6);
  }

  lv_opa_t cheekOpa = (m == MOOD_HAPPY) ? LV_OPA_70 : LV_OPA_TRANSP;
  lv_obj_set_style_bg_opa(cheekL, cheekOpa, 0);
  lv_obj_set_style_bg_opa(cheekR, cheekOpa, 0);

  // Болеет — зеленоватый оттенок
  lv_color_t base = lv_obj_get_style_bg_color(body, 0);
  if (m == MOOD_SICK) lv_obj_set_style_bg_color(body, lv_color_mix(lv_color_hex(0xB5E8A0), base, 140), 0);

  if (sleeping) lv_obj_clear_flag(lblZzz, LV_OBJ_FLAG_HIDDEN);
  else          lv_obj_add_flag(lblZzz, LV_OBJ_FLAG_HIDDEN);
}

// ---------------- Действия ----------------
enum Action { A_FEED, A_PLAY, A_CLEAN, A_SLEEP };

static void action_cb(lv_event_t *e) {
  hal_screen_wake();
  uint32_t now = hal_now();

  Action act = (Action)(intptr_t)lv_event_get_user_data(e);
  PetResult r = RES_OK;
  switch (act) {
    case A_FEED:  r = pet->feed();  if (r == RES_OK) say("Yummy!");     break;
    case A_PLAY:  r = pet->play();  if (r == RES_OK) say("Wheee!");     break;
    case A_CLEAN: r = pet->clean(); say("So fresh!");                   break;
    case A_SLEEP: pet->toggleSleep(); say(pet->state().sleeping ? "Good night" : "Good morning!"); break;
  }
  if (r == RES_SLEEPING) say("Zzz... (sleeping)");
  if (r == RES_FULL)     say("I'm full!");
  if (r == RES_TIRED)    say("Too tired...");
  if (r != RES_OK) audio_play(SFX_NO);
  else switch (act) {
    case A_FEED:  audio_play(SFX_EAT);   break;
    case A_PLAY:  audio_play(SFX_PLAY);  break;
    case A_CLEAN: audio_play(SFX_CLEAN); break;
    case A_SLEEP: audio_play(pet->state().sleeping ? SFX_SLEEP : SFX_WAKE); break;
  }
  if (r == RES_OK && act != A_SLEEP) jump();
  curMood = -1;
  ui_update(now);
}

static void pet_tap_cb(lv_event_t *) {
  uint32_t now = hal_now();
  bool egg = pet->stage(now) == STAGE_EGG;
  if (egg && shyPlaying) return;        // анимация ещё идёт — касание не перезапускает её и не считается
  if (pet->pat() == RES_SLEEPING) { say("Zzz..."); return; }
  if (egg) {
    lv_point_t p = { 0, 0 };
    lv_indev_t *in = lv_indev_get_act();
    if (in) lv_indev_get_point(in, &p);
    egg_shy(p.x);                       // стесняется: ёжится, отклоняется, краснеет
  } else {
    jump();
  }
  // Каждое 5-е поглаживание — записка из config.h
  if (pet->state().pets % 5 == 0) {
    const size_t n = sizeof(LOVE_NOTES) / sizeof(LOVE_NOTES[0]);
    say(LOVE_NOTES[random((long)n)]);
    audio_play(SFX_LOVE);
  } else {
    say("<3");
    audio_play(SFX_TAP);
  }
}

// Кнопка целиком картинкой (art/ui/ui_button_*.png): при касании плавно сжимается, при отпускании возвращается
static void anim_img_zoom(void *o, int32_t v) { lv_img_set_zoom((lv_obj_t *)o, (uint16_t)v); }

static void img_button_press_cb(lv_event_t *e) {
  lv_obj_t *b = lv_event_get_target(e);
  const bool down = lv_event_get_code(e) == LV_EVENT_PRESSED;
  lv_anim_del(b, anim_img_zoom);
  lv_anim_t a;
  lv_anim_init(&a);
  lv_anim_set_var(&a, b);
  lv_anim_set_exec_cb(&a, anim_img_zoom);
  lv_anim_set_values(&a, lv_img_get_zoom(b), down ? 225 : 256);   // 256 = 100%, 225 ≈ 88%
  lv_anim_set_time(&a, down ? 80 : 120);
  lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
  lv_anim_start(&a);
}

static lv_obj_t *make_image_button(int x, int y, const lv_img_dsc_t *img, Action act) {
  lv_obj_t *b = lv_img_create(lv_scr_act());
  lv_img_set_src(b, img);
  lv_img_set_antialias(b, false);
  lv_obj_align(b, LV_ALIGN_CENTER, x, y);
  lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_ext_click_area(b, 6);
  lv_obj_add_event_cb(b, img_button_press_cb, LV_EVENT_PRESSED, NULL);
  lv_obj_add_event_cb(b, img_button_press_cb, LV_EVENT_RELEASED, NULL);
  lv_obj_add_event_cb(b, img_button_press_cb, LV_EVENT_PRESS_LOST, NULL);
  lv_obj_add_event_cb(b, action_cb, LV_EVENT_CLICKED, (void *)(intptr_t)act);
  return b;
}

// Кнопка: кружок с надписью, или с иконкой вместо надписи (если нарисована, см. art/ui/ui_btn_*.png)
[[maybe_unused]] static lv_obj_t *make_button(int x, int y, const char *text, lv_color_t c, Action act,
                             const lv_img_dsc_t *icon = nullptr) {
  lv_obj_t *b = lv_btn_create(lv_scr_act());
  lv_obj_set_size(b, 72, 72);
  lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_color(b, lv_color_mix(c, C_BG, 90), 0);
  lv_obj_set_style_bg_color(b, c, LV_STATE_PRESSED);
  lv_obj_set_style_border_color(b, c, 0);
  lv_obj_set_style_border_width(b, 3, 0);
  lv_obj_set_style_shadow_width(b, 0, 0);
  lv_obj_align(b, LV_ALIGN_CENTER, x, y);
  lv_obj_add_event_cb(b, action_cb, LV_EVENT_CLICKED, (void *)(intptr_t)act);
  if (icon) {
    lv_obj_t *im = lv_img_create(b);
    lv_img_set_src(im, icon);
    lv_img_set_antialias(im, false);
    const int maxSide = 66;                       // внутри кружка 72 с рамкой 3
    int side = icon->header.w > icon->header.h ? icon->header.w : icon->header.h;
    if (side > maxSide) lv_img_set_zoom(im, (uint16_t)(256 * maxSide / side));   // слишком большая — уменьшим
    lv_obj_center(im);
    lv_obj_clear_flag(im, LV_OBJ_FLAG_CLICKABLE);
    return b;
  }
  lv_obj_t *l = lv_label_create(b);
  lv_label_set_text(l, text);
  lv_obj_set_style_text_color(l, lv_color_white(), 0);
  lv_obj_set_style_text_font(l, &lv_font_montserrat_14, 0);
  lv_obj_center(l);
  return b;
}

// Удержание питомца ~2 с — включить/выключить звук (при включении играет тест-гамма)
static void sound_hold_cb(lv_event_t *e) {
  static int repeats = 0;
  if (lv_event_get_code(e) == LV_EVENT_PRESSED) { repeats = 0; return; }
  if (++repeats != 16) return;          // LONG_PRESSED_REPEAT приходит каждые 100 мс после 0.4 с
  bool on = !audio_enabled();
  audio_set_enabled(on);
  say(on ? LV_SYMBOL_VOLUME_MAX " Sound ON" : LV_SYMBOL_MUTE " Sound OFF");
  if (on) audio_play(SFX_TEST);
  ui_update(hal_now());
}

// ---------------- Публичное ----------------
void ui_init(Pet *p) {
  pet = p;
  lv_obj_t *scr = lv_scr_act();
  lv_obj_set_style_bg_color(scr, lv_color_hex(SCREEN_BG_COLOR), 0);   // фон главного экрана (config.h)
  lv_obj_clear_flag(scr, LV_OBJ_FLAG_SCROLLABLE);

  // Шкалы по верхнему краю: сытость, радость, чистота, энергия
  // Три дуги симметрично относительно верха экрана (270°): по 44° с зазором 4°
  if (!bars_init(scr)) {                 // нет памяти — простые дуги вместо пиксельных полосок
    arcSatiety = make_stat_arc(200, 244, C_SATIETY);
    arcFun     = make_stat_arc(248, 292, C_FUN);
    arcHygiene = make_stat_arc(296, 340, C_HYGIENE);
  }

  mainScr = scr;

  // Питомец
  body = make_circle(scr, 130, 120, lv_color_hex(0xFFD1DC));
  lv_obj_add_flag(body, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_ext_click_area(body, 20);
  lv_obj_add_event_cb(body, pet_tap_cb, LV_EVENT_SHORT_CLICKED, NULL);   // короткий тап
  lv_obj_add_event_cb(body, sound_hold_cb, LV_EVENT_PRESSED, NULL);
  lv_obj_add_event_cb(body, sound_hold_cb, LV_EVENT_LONG_PRESSED_REPEAT, NULL);

  eggImg = lv_img_create(body);
  lv_img_set_src(eggImg, &spr_egg_idle_0);
  lv_obj_align(eggImg, LV_ALIGN_BOTTOM_MID, 0, 0);
  lv_obj_add_flag(eggImg, LV_OBJ_FLAG_HIDDEN);
  lv_img_set_antialias(eggImg, false);                 // при повороте пиксели остаются чёткими
  lv_obj_add_flag(body, LV_OBJ_FLAG_OVERFLOW_VISIBLE); // качаясь, яйцо выходит за рамку тела
  if (breath_init(&spr_egg_idle_0)) {
    blush_init();
    breath_render(0);
    set_egg_frame(&breathImg);
  }
#ifdef ARDUINO
  Serial.printf("[ui] breath: %s\n", breathBuf ? "on the fly, 1 buffer" : "off (no memory)");
#endif
  lv_timer_create(breath_cb, BREATH_TICK_MS, NULL);
  lv_timer_create(wobble_timer_cb, 15000, NULL);

  eyeL   = make_circle(body, 18, 26, C_EYE);
  eyeR   = make_circle(body, 18, 26, C_EYE);
  cheekL = make_circle(body, 18, 10, lv_color_hex(0xFF8FAB));
  cheekR = make_circle(body, 18, 10, lv_color_hex(0xFF8FAB));
  // блики в глазах
  lv_obj_t *hl = make_circle(eyeL, 6, 6, lv_color_white()); lv_obj_align(hl, LV_ALIGN_TOP_RIGHT, -2, 3);
  hl = make_circle(eyeR, 6, 6, lv_color_white());           lv_obj_align(hl, LV_ALIGN_TOP_RIGHT, -2, 3);

  mouth = lv_arc_create(body);
  lv_obj_remove_style(mouth, NULL, LV_PART_KNOB);
  lv_obj_clear_flag(mouth, LV_OBJ_FLAG_CLICKABLE);
  lv_arc_set_rotation(mouth, 0);
  lv_obj_set_style_arc_width(mouth, 4, LV_PART_MAIN);
  lv_obj_set_style_arc_color(mouth, C_EYE, LV_PART_MAIN);
  lv_obj_set_style_arc_rounded(mouth, true, LV_PART_MAIN);
  lv_obj_set_style_arc_opa(mouth, LV_OPA_TRANSP, LV_PART_INDICATOR);

  lblZzz = lv_label_create(scr);
  lv_label_set_text(lblZzz, "z Z z");
  lv_obj_set_style_text_font(lblZzz, &lv_font_montserrat_24, 0);
  lv_obj_set_style_text_color(lblZzz, lv_color_hex(0xA0C4FF), 0);
  lv_obj_align(lblZzz, LV_ALIGN_CENTER, 95, PET_Y - 95);
  lv_obj_add_flag(lblZzz, LV_OBJ_FLAG_HIDDEN);
  {
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, lblZzz);
    lv_anim_set_exec_cb(&a, anim_opa);
    lv_anim_set_values(&a, LV_OPA_20, LV_OPA_COVER);
    lv_anim_set_time(&a, 1200);
    lv_anim_set_playback_time(&a, 1200);
    lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE);
    lv_anim_start(&a);
  }

  // Облачко с репликами
  lblBubble = lv_label_create(scr);
  lv_obj_set_style_text_font(lblBubble, &lv_font_montserrat_20, 0);
  lv_obj_set_style_text_color(lblBubble, lv_color_hex(0x1E1E2A), 0);
  lv_obj_set_style_bg_color(lblBubble, lv_color_white(), 0);
  lv_obj_set_style_bg_opa(lblBubble, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(lblBubble, 16, 0);
  lv_obj_set_style_pad_hor(lblBubble, 14, 0);
  lv_obj_set_style_pad_ver(lblBubble, 6, 0);
  lv_obj_align(lblBubble, LV_ALIGN_CENTER, 0, PET_Y - 98);
  lv_obj_add_flag(lblBubble, LV_OBJ_FLAG_HIDDEN);
  bubbleTimer = lv_timer_create(bubble_hide_cb, 2500, NULL);
  lv_timer_pause(bubbleTimer);

  // Кнопки — дугой по нижнему краю (радиус ~170 от центра)
  // Три кнопки по дуге снизу, симметрично: 120°, 90°, 60° на радиусе 165
  // (сон кнопкой не управляется — яйцо засыпает само, см. ROADMAP)
#if defined(HAVE_SPR_UI_BUTTON_FOOD)
  make_image_button(-83, 143, &spr_ui_button_food, A_FEED);
#elif defined(HAVE_SPR_UI_BTN_FOOD)
  make_button( -83, 143, "EAT",  C_SATIETY, A_FEED, &spr_ui_btn_food);
#else
  make_button( -83, 143, "EAT",  C_SATIETY, A_FEED);
#endif
#if defined(HAVE_SPR_UI_BUTTON_PLAY)
  make_image_button(  0, 165, &spr_ui_button_play, A_PLAY);
#else
  make_button(   0, 165, "PLAY", C_FUN,     A_PLAY);
#endif
#if defined(HAVE_SPR_UI_BUTTON_WASH)
  make_image_button( 83, 143, &spr_ui_button_wash, A_CLEAN);
#else
  make_button(  83, 143, "WASH", C_HYGIENE, A_CLEAN);
#endif

  // Экран ожидания: только часы и дата, тусклые, на чёрном (AMOLED почти не тратит энергию)
  aodScr = lv_obj_create(NULL);
  lv_obj_set_style_bg_color(aodScr, C_BG, 0);
  lv_obj_clear_flag(aodScr, LV_OBJ_FLAG_SCROLLABLE);
  // Колонка по размеру содержимого: её центр = центр экрана (плюс небольшой сдвиг против выгорания)
  aodBox = lv_obj_create(aodScr);
  lv_obj_remove_style_all(aodBox);
  lv_obj_set_size(aodBox, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(aodBox, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(aodBox, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_row(aodBox, 6, 0);
  lv_obj_center(aodBox);
  aodTime = lv_label_create(aodBox);
  lv_obj_set_style_text_font(aodTime, &lv_font_montserrat_48, 0);
  lv_obj_set_style_text_color(aodTime, lv_color_hex(0xD8D8E0), 0);
  aodDate = lv_label_create(aodBox);
  lv_obj_set_style_text_font(aodDate, &lv_font_montserrat_20, 0);
  lv_obj_set_style_text_color(aodDate, lv_color_hex(0x8A8A9A), 0);
#if SHAKE_TO_WAKE
  aodHint = lv_label_create(aodBox);
  lv_label_set_text(aodHint, TOUCH_WAKE ? "tap or shake to wake" : "shake to wake");
  lv_obj_set_style_text_font(aodHint, &lv_font_montserrat_14, 0);
  lv_obj_set_style_text_color(aodHint, lv_color_hex(0x5A5A6A), 0);
  lv_obj_set_style_pad_top(aodHint, 12, 0);
#endif

  lv_timer_create(blink_cb, 3000, NULL);
  start_idle_bounce();
  ui_update(hal_now());
}

static void aod_update(uint32_t now) {
  static const char *WD[] = { "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat" };
  static const char *MO[] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };
  static int lastMin = -1;
  time_t t = now;
  struct tm tmv;
  gmtime_r(&t, &tmv);
  if (tmv.tm_min == lastMin) return;
  lastMin = tmv.tm_min;
  lv_label_set_text_fmt(aodTime, "%02d:%02d", tmv.tm_hour, tmv.tm_min);
  lv_label_set_text_fmt(aodDate, "%s, %d %s", WD[tmv.tm_wday], tmv.tm_mday, MO[tmv.tm_mon]);
  // Каждую минуту чуть сдвигаем часы, чтобы AMOLED не "выгорал" от неподвижной картинки
  lv_obj_align(aodBox, LV_ALIGN_CENTER, (int)random(-14, 15), (int)random(-14, 15));
}

void ui_set_aod(bool on) {
  if (on == aodOn) return;
  aodOn = on;
  if (on) {
    aod_update(hal_now());
    lv_scr_load(aodScr);
  } else {
    lv_scr_load(mainScr);
  }
}

void ui_update(uint32_t now) {
  const PetState &s = pet->state();
  if (barsObj) {
    bars_update(s.satiety, s.fun, s.hygiene);
  } else {
    lv_arc_set_value(arcSatiety, (int)s.satiety);
    lv_arc_set_value(arcFun,     (int)s.fun);
    lv_arc_set_value(arcHygiene, (int)s.hygiene);
  }

  if (aodOn) aod_update(now);

  PetStage st = pet->stage(now);
  if (st != curStage) {
    if (curStage == STAGE_EGG) { say("Hello! I'm " PET_NAME "!"); audio_play(SFX_HATCH); }
    curStage = st;
    apply_stage(st);
  }
  PetMood m = pet->mood();
  if (st != STAGE_EGG && m != curMood) {
    curMood = m;
    apply_stage(st);   // сбросить цвет/размеры
    curMood = m;
    apply_mood(m);
  }
}
