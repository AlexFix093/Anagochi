// Интерфейс на LVGL 8.4 для круглого экрана 466x466.
// Питомец пока нарисован примитивами LVGL (заглушка) — на этапе графики заменим на спрайты.
#include "ui.h"
#include "hal.h"
#include "config.h"
#include "audio.h"
#include "haptics.h"
#include "game_steps.h"
#include "ota.h"
#include <Arduino.h>
#include <lvgl.h>
#include <time.h>
#include <math.h>
#ifdef ARDUINO
#include <esp_heap_caps.h>
#endif
#include "src/sprites/sprites.h"
#include "src/sprites/ui_bars.h"
#include "src/sprites/anim.h"
#include "src/sprites/room_fx.h"
#include "src/sprites/kitchen_fx.h"
#include "src/sprites/ui_popup.h"
#include "src/sprites/ui_actions.h"

static Pet *pet;

#define C_BG       lv_color_hex(0x000000)
#define C_SATIETY  lv_color_hex(0xFFB347)
#define C_FUN      lv_color_hex(0xFF6FA8)
#define C_HYGIENE  lv_color_hex(0x5BC0EB)
#define C_EYE      lv_color_hex(0x1E1E2A)

#define PET_Y      (-4)      // центр питомца чуть выше центра экрана: яйцо стоит на коврике (art/bg/bg_room)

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
static lv_obj_t *lblBubble, *lblZzz, *lblBattery;
static lv_obj_t *curtain = nullptr;              // волна перехода в настройки
static lv_obj_t *mainScr, *aodScr, *aodBox;     // aodBox — пиксельные часы (рисует код, см. clock_draw_cb)
static lv_obj_t *sleepBox;                // сцена сна на зарядке (рисует код, см. sleep_draw_cb)   // экран "часы" в режиме ожидания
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
  if (curStage == STAGE_EGG) {           // яйцо не прыгает на месте — только покачивается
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

// ---------------- Покачивание и стеснение яйца ----------------
// Яйцо — неподвижный спрайт. Покачивание и стеснение — готовые кадры (см. "покадровые анимации" ниже),
// без поворотов кодом.
static bool wobbling = false;

static void *alloc_big(size_t n) {
#ifdef ARDUINO
  return heap_caps_malloc(n, MALLOC_CAP_SPIRAM);
#else
  return malloc(n);
#endif
}



// ---- стеснение от касания (~2.2 с): отклоняется от пальца, дрожит, краснеет ----
static bool shyPlaying = false;         // пока играет — новые касания яйца игнорируются




// ---- покадровые анимации яйца (art/egg/wobble_auto, art/egg/shy_auto) ----
// Кадры хранятся в исходном размере; при запуске один раз увеличиваются ×3 в PSRAM
// (одинаковые кадры — один раз). Во время игры просто переключаются готовые картинки.
#define WOBBLE_EVERY_MS 10000   // как часто яйцо покачивается
#define WOBBLE_FPS 12      // 26 кадров ≈ 2.2 с (tools/make_rock.py)
#define SHY_FPS    24      // 30 кадров ≈ 1.25 с (если поставить 12 — то же, но вдвое медленнее)

struct Player {
  const Anim *an = nullptr;
  lv_img_dsc_t *frames = nullptr;   // по одному на кадр анимации (указывают на общие буферы)
  int count = 0, idx = -1, fps = 12;
  lv_timer_t *timer = nullptr;
  void (*done)() = nullptr;
};
static Player wobP, shyP;
static Player *playing = nullptr;

static void egg_show_idle() {
  lv_img_set_src(eggImg, &spr_egg_idle_0);
  lv_obj_align(eggImg, LV_ALIGN_BOTTOM_MID, 0, 0);
  lv_img_set_pivot(eggImg, spr_egg_idle_0.header.w / 2, spr_egg_idle_0.header.h - 1);
}

// Увеличить все кадры анимации ×3 (одинаковые — один раз). Возвращает число готовых кадров.
static int expand_anim(const Anim *an, lv_img_dsc_t *out) {
  for (int i = 0; i < an->count; i++) {
    const AnimFrame &f = an->frames[i];
    int same = -1;                                     // такой же кадр уже увеличен?
    for (int j = 0; j < i; j++) if (an->frames[j].data == f.data) { same = j; break; }
    if (same >= 0) { out[i] = out[same]; continue; }
    const int W = f.w * 3, H = f.h * 3;
    if (an->mono) {
      // Одноцветная: маска 1 бит -> ×3 маска 1 байт (LV_IMG_CF_ALPHA_8BIT), цвет задаёт img_recolor
      uint8_t *m = (uint8_t *)alloc_big((size_t)W * H);
      if (!m) return 0;
      const int stride = (f.w + 7) / 8;
      for (int y = 0; y < f.h; y++)
        for (int x = 0; x < f.w; x++) {
          const uint8_t v = (f.data[y * stride + x / 8] & (0x80 >> (x % 8))) ? 0xFF : 0x00;
          for (int dy = 0; dy < 3; dy++) memset(m + (size_t)(y * 3 + dy) * W + x * 3, v, 3);
        }
      lv_img_dsc_t &d = out[i];
      d.header.cf = LV_IMG_CF_ALPHA_8BIT;
      d.header.w = W;
      d.header.h = H;
      d.data_size = (uint32_t)W * H;
      d.data = m;
      continue;
    }
    uint8_t *buf = (uint8_t *)alloc_big((size_t)W * H * 3);
    if (!buf) return 0;
    for (int y = 0; y < f.h; y++)
      for (int x = 0; x < f.w; x++) {
        const uint8_t *px = f.data + (y * f.w + x) * 3;
        for (int dy = 0; dy < 3; dy++) {
          uint8_t *o = buf + ((size_t)(y * 3 + dy) * W + x * 3) * 3;
          for (int dx = 0; dx < 3; dx++, o += 3) { o[0] = px[0]; o[1] = px[1]; o[2] = px[2]; }
        }
      }
    lv_img_dsc_t &d = out[i];
    d.header.cf = LV_IMG_CF_TRUE_COLOR_ALPHA;
    d.header.w = W;
    d.header.h = H;
    d.data_size = (uint32_t)W * H * 3;
    d.data = buf;
  }
  return an->count;
}

static bool player_init(Player &p, const Anim *an, int fps, void (*done)()) {
  p.an = an; p.fps = fps; p.done = done;
  p.frames = (lv_img_dsc_t *)calloc(an->count, sizeof(lv_img_dsc_t));
  if (!p.frames) return false;
  p.count = expand_anim(an, p.frames);
  return p.count > 0;
}

static void player_stop() {
  if (!playing) return;
  Player *p = playing;
  playing = nullptr;
  if (p->timer) { lv_timer_del(p->timer); p->timer = nullptr; }
  p->idx = -1;
  egg_show_idle();
  wobbling = false;
  if (p->done) p->done();
}

static void player_tick(lv_timer_t *t) {
  Player *p = playing;
  if (!p) return;
  if (++p->idx >= p->count) { player_stop(); return; }
  const AnimFrame &f = p->an->frames[p->idx];
  lv_img_set_src(eggImg, &p->frames[p->idx]);
  // Положение — от левого верхнего угла обычного яйца (тело яйца ровно его размера), без округлений
  lv_obj_set_align(eggImg, LV_ALIGN_TOP_LEFT);
  lv_obj_set_pos(eggImg, f.ox, f.oy);
}

static void player_play(Player &p) {
  if (!p.count || curStage != STAGE_EGG) return;
  player_stop();
  playing = &p;
  wobbling = true;
  p.idx = -1;
  player_tick(nullptr);
  p.timer = lv_timer_create(player_tick, 1000 / p.fps, NULL);
}

static int wobCount = 0;                               // для проверки "есть ли кадры покачивания"
static void wobble_play() { player_play(wobP); }
static const char *pendingNote = nullptr;            // записка, которую покажем после прыжка
static void say(const char *text);
static void shy_done() {
  shyPlaying = false;
  if (pendingNote) { say(pendingNote); pendingNote = nullptr; }
}

static void egg_shy(int touchX) {
  if (curStage != STAGE_EGG) return;
  (void)touchX;
  shyPlaying = true;                                   // пока играет — новые касания игнорируются
  if (shyP.count) { player_play(shyP); return; }       // нарисованная реакция: смущается и подпрыгивает
  shyPlaying = false;
}




static void wobble_timer_cb(lv_timer_t *t) {
  lv_timer_set_period(t, WOBBLE_EVERY_MS);             // раз в 10 секунд
  if (curStage == STAGE_EGG && !pet->state().sleeping && !wobbling) {
    if (wobCount) wobble_play();                       // нарисованная анимация (art/egg/wobble); без кадров — не качается
  }
}

// ---------------- Внешний вид ----------------
static void apply_stage(PetStage st) {
  static const int sizes[]          = { 130, 110, 135, 160, 180 };
  static const uint32_t colors[]    = { 0xFFF3D6, 0xFFD1DC, 0xFFC1D9, 0xE8B4FF, 0xC9A7FF };
  int sz = sizes[st];
  bool egg = (st == STAGE_EGG);

  if (egg) {
    // Яйцо — нарисованный спрайт: тело становится прозрачной "рамкой" под картинку
    lv_obj_set_size(body, spr_egg_idle_0.header.w, spr_egg_idle_0.header.h);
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
  if (act == A_PLAY) {                 // PLAY открывает мини-игру "Прогулка"
    audio_play(SFX_PLAY);
    haptics_play(HAP_PLAY);
    steps_game_start(pet);
    return;
  }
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
  if (r != RES_OK) { audio_play(SFX_NO); haptics_play(HAP_NO); }
  else switch (act) {
    case A_FEED:  audio_play(SFX_EAT);   haptics_play(HAP_EAT);  break;
    case A_PLAY:  audio_play(SFX_PLAY);  haptics_play(HAP_PLAY); break;
    case A_CLEAN: audio_play(SFX_CLEAN); haptics_play(HAP_WASH); break;
    case A_SLEEP: audio_play(pet->state().sleeping ? SFX_SLEEP : SFX_WAKE); break;
  }
  if (r == RES_OK && act != A_SLEEP) jump();
  curMood = -1;
  ui_update(now);
}

static void pet_tap_cb(lv_event_t *) {
  if (lv_indev_get_act() && lv_indev_get_gesture_dir(lv_indev_get_act()) != LV_DIR_NONE) return;   // это был свайп, не касание
  uint32_t now = hal_now();
  bool egg = pet->stage(now) == STAGE_EGG;
  if (egg && shyPlaying) return;        // анимация ещё идёт — касание не перезапускает её и не считается
  if (pet->pat() == RES_SLEEPING) { say("Zzz..."); return; }
  if (egg) {
    lv_point_t p = { 0, 0 };
    lv_indev_t *in = lv_indev_get_act();
    if (in) lv_indev_get_point(in, &p);
    egg_shy(p.x);                       // смущается и подпрыгивает (кадры art/egg/shy_auto)
  } else {
    jump();
  }
  // Каждое 5-е поглаживание — записка из config.h. У яйца облачко появляется после прыжка
  // (во время прыжка оно закрывало бы верх яйца), у остальных — сразу.
  if (pet->state().pets % 5 == 0) {
    const size_t n = sizeof(LOVE_NOTES) / sizeof(LOVE_NOTES[0]);
    const char *note = LOVE_NOTES[random((long)n)];
    if (egg && shyPlaying) pendingNote = note; else say(note);
    audio_play(SFX_LOVE);
    haptics_play(HAP_LOVE);
  } else {
    if (!(egg && shyPlaying)) say("<3");
    audio_play(SFX_TAP);
    haptics_play(HAP_PET);
  }
}

// Кнопка целиком картинкой (art/ui/ui_button_*.png): при касании плавно сжимается, при отпускании возвращается
static void anim_img_zoom(void *o, int32_t v) { lv_img_set_zoom((lv_obj_t *)o, (uint16_t)v); }

static void img_button_press_cb(lv_event_t *e) {
  lv_obj_t *b = lv_event_get_target(e);
  const bool down = lv_event_get_code(e) == LV_EVENT_PRESSED;
  if (down) haptics_play(HAP_TICK);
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

[[maybe_unused]] static lv_obj_t *make_image_button(int x, int y, const lv_img_dsc_t *img, Action act) {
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

static void sleep_init();
static void sleep_draw_cb(lv_event_t *e);
static void clock_draw_cb(lv_event_t *e);
static void settings_init();
static void kitchen_init();
static void aod_touch_cb(lv_event_t *e);

// ---- плавное пробуждение через яркость экрана ----
// Яркость меняет сам дисплей по одной короткой команде — ничего не перерисовывается,
// поэтому это почти бесплатно для процессора (в отличие от полупрозрачного слоя на весь экран).
static bool holding = false;            // палец держат на экране ожидания

static void anim_brightness(void *, int32_t v) { hal_set_brightness((uint8_t)v); }

// Белая заливка снизу вверх (удержание) и "стекание" вниз (открывает экран с яйцом).
// Сплошной белый без прозрачности: на каждом шаге перерисовывается только полоска между
// старой и новой границей — это доли миллисекунды, а не перерисовка всего экрана.
#define SCR_H 466
#define FX_FRAME_MS 83                  // эффекты пробуждения идут "по-пиксельному": 12 кадров в секунду
#define WAVE_A     6                    // высота волны, точек (2 пикселя арта)
#define WAVE_LEN   120.0f               // длина волны, точек
#define WAVE_STEP  3                    // ширина "ступеньки" волны — 1 пиксель арта
static lv_obj_t *fillObj = nullptr;
static int   fillTop = SCR_H;           // средняя линия края белого (SCR_H — белого нет, 0 — весь экран)
static float wavePhase = 0;             // сдвиг волны — меняется таймером, волна бежит вбок
static bool fillMoving = false;         // идёт стекание/подъём к fillTarget
static int  fillTarget = SCR_H, fillStep = 0;
static float holdK = -1;                // прогресс удержания 0..1 (-1 — не держат)

static void fill_stop();

// ---- рассыпание белого на пиксельные квадратики (после пробуждения) ----
#define DIS_BLOCK  27                   // размер квадратика, точек (9 пикселей арта)
#define DIS_N      ((SCR_H + DIS_BLOCK - 1) / DIS_BLOCK)   // 18 × 18 квадратиков
#define DIS_MS     480                  // за сколько рассыпается весь экран
static bool     dissolving = false;
static uint8_t  disAlive[DIS_N * DIS_N];          // 1 — квадратик ещё белый
static uint16_t disOrder[DIS_N * DIS_N];          // случайный порядок исчезновения
static int      disNext = 0;
static lv_timer_t *disTimer = nullptr;

// ---- "открывающийся глаз": в белом из центра растёт круглое окно с пиксельным краем ----
#define IRIS_PX     9                   // ступенька края круга, точек (3 пикселя арта)
#define IRIS_FRAMES 14                  // кадров при 12 к/с (~1.2 с)
#define IRIS_RMAX   250                 // радиус, при котором белого на круглом экране не остаётся
#define IRIS_GROUP  36                  // перерисовка полосами по 36 строк: ≤ 26 маленьких областей за кадр
#define SCR_C       (SCR_H / 2)
static int irisR = -1;                  // текущий радиус окна (-1 — эффекта нет)
static int irisFrame = 0;
static lv_timer_t *irisTimer = nullptr;

// Полуширина окна в ряду-ступеньке, где центр ступеньки на dy от центра экрана (-1 — окна нет)
static int iris_hw(int r, int dy) {
  if (r <= 0 || LV_ABS(dy) >= r) return -1;
  int hw = 0;
  while ((hw + IRIS_PX) * (hw + IRIS_PX) + dy * dy <= r * r) hw += IRIS_PX;   // ступеньками по IRIS_PX
  return hw;
}
// Ступеньки по вертикали выровнены по центру экрана, чтобы круг был симметричным
static inline int iris_band_y0(int k) { return SCR_C - IRIS_PX / 2 + k * IRIS_PX; }

static void fill_draw_cb(lv_event_t *e) {
  lv_draw_ctx_t *ctx = lv_event_get_draw_ctx(e);
  lv_draw_rect_dsc_t d;
  lv_draw_rect_dsc_init(&d);
  d.bg_color = lv_color_white();
  d.bg_opa = LV_OPA_COVER;
  if (irisR >= 0) {                     // белое с круглым окном: по ряду-ступеньке — кусок слева и справа
    const lv_area_t *clip = ctx->clip_area;
    const int k0 = (int)floorf((clip->y1 - iris_band_y0(0)) / (float)IRIS_PX);
    for (int k = k0; iris_band_y0(k) <= clip->y2; k++) {
      const int y0 = iris_band_y0(k);
      const int hw = iris_hw(irisR, y0 + IRIS_PX / 2 - SCR_C);
      if (hw < 0) {
        lv_area_t a = { 0, (lv_coord_t)y0, SCR_H - 1, (lv_coord_t)(y0 + IRIS_PX - 1) };
        lv_draw_rect(ctx, &d, &a);
      } else {
        const int half = hw + IRIS_PX / 2 + 1;   // окно симметрично вокруг центрального столбика
        lv_area_t l = { 0, (lv_coord_t)y0, (lv_coord_t)(SCR_C - half), (lv_coord_t)(y0 + IRIS_PX - 1) };
        lv_area_t r = { (lv_coord_t)(SCR_C + half), (lv_coord_t)y0, SCR_H - 1, (lv_coord_t)(y0 + IRIS_PX - 1) };
        lv_draw_rect(ctx, &d, &l);
        lv_draw_rect(ctx, &d, &r);
      }
    }
    return;
  }
  if (dissolving) {                     // рисуем только оставшиеся квадратики в перерисовываемой области
    const lv_area_t *clip = ctx->clip_area;
    for (int by = clip->y1 / DIS_BLOCK; by <= clip->y2 / DIS_BLOCK && by < DIS_N; by++)
      for (int bx = clip->x1 / DIS_BLOCK; bx <= clip->x2 / DIS_BLOCK && bx < DIS_N; bx++)
        if (disAlive[by * DIS_N + bx]) {
          lv_area_t c = { (lv_coord_t)(bx * DIS_BLOCK), (lv_coord_t)(by * DIS_BLOCK),
                          (lv_coord_t)(bx * DIS_BLOCK + DIS_BLOCK - 1), (lv_coord_t)(by * DIS_BLOCK + DIS_BLOCK - 1) };
          lv_draw_rect(ctx, &d, &c);
        }
    return;
  }
  if (fillTop >= SCR_H) return;
  // Ниже волны — сплошной белый
  lv_area_t a = { 0, (lv_coord_t)(fillTop + WAVE_A), SCR_H - 1, SCR_H - 1 };
  lv_draw_rect(ctx, &d, &a);
  // Сама волна — столбики по WAVE_STEP точек (пиксельная "ступенька"). Рисуются только те,
  // что попадают в перерисовываемую полоску, остальное LVGL отсекает сразу.
  for (int x = 0; x < SCR_H; x += WAVE_STEP) {
    float y = fillTop + WAVE_A * sinf((x / WAVE_LEN) * 2 * 3.14159f + wavePhase);
    int yy = ((int)y / WAVE_STEP) * WAVE_STEP;
    if (yy >= fillTop + WAVE_A) continue;
    lv_area_t c = { (lv_coord_t)x, (lv_coord_t)yy, (lv_coord_t)(x + WAVE_STEP - 1), (lv_coord_t)(fillTop + WAVE_A) };
    lv_draw_rect(ctx, &d, &c);
  }
}

static void invalidate_rows(int y0, int y1) {
  lv_area_t a = { 0, (lv_coord_t)LV_MAX(0, y0), SCR_H - 1, (lv_coord_t)LV_MIN(SCR_H - 1, y1) };
  if (a.y1 >= a.y2) return;
  lv_obj_invalidate_area(fillObj, &a);       // перерисовать только эту полоску
}

static void set_fill(int top) {
  if (top < 0) top = 0;
  if (top > SCR_H) top = SCR_H;
  if (top == fillTop) return;
  invalidate_rows(LV_MIN(top, fillTop) - WAVE_A - WAVE_STEP, LV_MAX(top, fillTop) + WAVE_A + WAVE_STEP);
  fillTop = top;
}

static void dissolve_tick(lv_timer_t *t) {
  const int total = DIS_N * DIS_N;
  const int perTick = total * FX_FRAME_MS / DIS_MS + 1;
  for (int k = 0; k < perTick && disNext < total; k++) {
    const int i = disOrder[disNext++];
    disAlive[i] = 0;
    const int bx = i % DIS_N, by = i / DIS_N;
    lv_area_t a = { (lv_coord_t)(bx * DIS_BLOCK), (lv_coord_t)(by * DIS_BLOCK),
                    (lv_coord_t)(bx * DIS_BLOCK + DIS_BLOCK - 1), (lv_coord_t)(by * DIS_BLOCK + DIS_BLOCK - 1) };
    lv_obj_invalidate_area(fillObj, &a);     // перерисовать только этот квадратик
  }
  if (disNext >= total) {                    // всё рассыпалось
    dissolving = false;
    fillTop = SCR_H;
    lv_timer_del(t);
    disTimer = nullptr;
  }
}

static void dissolve_start() {
  fill_stop();
  const int total = DIS_N * DIS_N;
  for (int i = 0; i < total; i++) { disAlive[i] = 1; disOrder[i] = i; }
  for (int i = total - 1; i > 0; i--) {      // перемешать порядок
    const int j = random(i + 1);
    const uint16_t t = disOrder[i]; disOrder[i] = disOrder[j]; disOrder[j] = t;
  }
  disNext = 0;
  dissolving = true;
  fillTop = 0;
  lv_obj_invalidate(fillObj);
  if (disTimer) lv_timer_del(disTimer);
  disTimer = lv_timer_create(dissolve_tick, FX_FRAME_MS, NULL);
}

// Перерисовать только то, что изменилось между радиусами r0 и r1 (кольцо), полосами по IRIS_GROUP строк
static void iris_invalidate(int r0, int r1) {
  if (r1 > SCR_C * 2 / 3) { lv_obj_invalidate(fillObj); return; }   // кольцо уже почти весь экран — проще целиком
  for (int gy = SCR_C - r1 - IRIS_PX; gy < SCR_C + r1 + IRIS_PX; gy += IRIS_GROUP) {
    int xin = SCR_C, xout = SCR_C;           // в этой полосе: край нового окна (дальше) и старого (ближе к центру)
    bool any = false;
    for (int y = gy; y < gy + IRIS_GROUP; y += IRIS_PX / 3) {
      const int k = (int)floorf((y - iris_band_y0(0)) / (float)IRIS_PX);
      const int dy = iris_band_y0(k) + IRIS_PX / 2 - SCR_C;
      const int h1 = iris_hw(r1, dy), h0 = iris_hw(r0, dy);
      if (h1 < 0) continue;
      any = true;
      xout = LV_MIN(xout, SCR_C - (h1 + IRIS_PX / 2 + 1));
      xin = LV_MAX(xin, h0 < 0 ? SCR_C : SCR_C - (h0 + IRIS_PX / 2 + 1));
    }
    if (!any) continue;
    const lv_coord_t y0 = LV_MAX(0, gy - IRIS_PX), y1 = LV_MIN(SCR_H - 1, gy + IRIS_GROUP + IRIS_PX);
    lv_area_t l = { (lv_coord_t)LV_MAX(0, xout - 1), y0, (lv_coord_t)(xin + 1), y1 };
    lv_area_t r = { (lv_coord_t)(SCR_H - 1 - xin - 1), y0, (lv_coord_t)LV_MIN(SCR_H - 1, SCR_H - xout), y1 };
    lv_obj_invalidate_area(fillObj, &l);
    lv_obj_invalidate_area(fillObj, &r);
  }
}

static void iris_tick(lv_timer_t *t) {
  irisFrame++;
  if (irisFrame > IRIS_FRAMES) {           // окно открылось на весь экран
    irisR = -1;
    fillTop = SCR_H;
    lv_obj_invalidate(fillObj);            // подчистить последние белые точки по краю (на вид ничего не меняется)
    lv_timer_del(t);
    irisTimer = nullptr;
    return;
  }
  const float x = (float)irisFrame / IRIS_FRAMES;
  const int r = (int)(IRIS_RMAX * x * x * (3 - 2 * x));   // медленно → быстро → медленно, как веко
  iris_invalidate(irisR, r);
  irisR = r;
}

static void iris_start() {
  fill_stop();
  irisR = 0;
  irisFrame = 0;
  fillTop = 0;
  lv_obj_invalidate(fillObj);
  if (irisTimer) lv_timer_del(irisTimer);
  irisTimer = lv_timer_create(iris_tick, FX_FRAME_MS, NULL);
}

static void fx_tick(lv_timer_t *) {        // общий такт эффектов пробуждения, 12 кадров/с
  if (dissolving || irisR >= 0) return;
  if (fillMoving || holdK >= 0) hal_no_sleep_for(300);   // пока волна двигается — чип не засыпает
  if (fillMoving) {                          // стекание/подъём к цели
    int top = fillTop + (fillTarget > fillTop ? fillStep : -fillStep);
    if ((fillTarget > fillTop && top >= fillTarget) || (fillTarget < fillTop && top <= fillTarget)) top = fillTarget;
    set_fill(top);
    if (fillTop == fillTarget) fillMoving = false;
  } else if (holdK >= 0) {                   // держат палец: белый поднимается по прогрессу
    set_fill((int)(SCR_H * (1.0f - holdK)));
    hal_set_brightness((uint8_t)(AOD_BRIGHTNESS + (255 - AOD_BRIGHTNESS) * holdK));
  }
  if (fillTop <= -WAVE_A || fillTop >= SCR_H) return;
  wavePhase += 0.7f;                         // волна бежит
  invalidate_rows(fillTop - WAVE_A - WAVE_STEP, fillTop + WAVE_A + WAVE_STEP);
}

// Край белого движется ступеньками 12 кадров/с. Всё (подъём, стекание, бег волны) делает
// один общий такт fx_tick, чтобы на экране менялось строго 12 раз в секунду.

static void fill_stop() { fillMoving = false; holdK = -1; }

static void fill_to(int to, uint32_t ms) {
  holdK = -1;
  fillTarget = to;
  const int frames = LV_MAX(1, (int)(ms / FX_FRAME_MS));
  fillStep = LV_MAX(1, LV_ABS(to - fillTop) / frames + 1);
  fillMoving = true;
}

static void brightness_to(int from, int to, uint32_t ms) {
  lv_anim_del(nullptr, anim_brightness);
  lv_anim_t a;
  lv_anim_init(&a);
  lv_anim_set_var(&a, nullptr);
  lv_anim_set_exec_cb(&a, anim_brightness);
  lv_anim_set_values(&a, from, to);
  lv_anim_set_time(&a, ms);
  lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
  lv_anim_start(&a);
}

static void hold_cancel() {             // отпустили раньше времени: вибрация стихает, яркость обратно
  if (!holding) return;
  hal_no_sleep_for(500);
  holding = false;
  haptics_stop();
  hal_set_brightness(AOD_BRIGHTNESS);
  fill_to(SCR_H, 200);                  // белый быстро стекает обратно
}

// Удержание питомца ~2 с — включить/выключить звук (при включении играет тест-гамма)

// ---------------- Комната на фоне ----------------
// Оживление комнаты (tools/make_room_fx.py): листья, пар, гирлянда, фонарь, звезда — маленькие
// готовые кадры поверх фона (непрозрачны только изменившиеся пиксели), и снег за окном — его рисует код.
// Всё идёт от одного таймера 12 к/с и только пока виден главный экран.
#define ROOM_FX 1                       // 0 — комната без анимаций
struct BgLoop {
  const Anim *an;
  int every;                            // кадр меняется раз в столько тиков (12 к/с / every)
  lv_img_dsc_t *frames = nullptr;
  int count = 0, idx = 0;
  lv_obj_t *img = nullptr;
};
static BgLoop bgLoops[] = {
#ifdef HAVE_ANIM_FX_VINE
  { &anim_fx_vine, 2 },                 // 6 к/с
#endif
#ifdef HAVE_ANIM_FX_PLANT
  { &anim_fx_plant, 2 },
#endif
#ifdef HAVE_ANIM_FX_STEAM
  { &anim_fx_steam, 2 },
#endif
#ifdef HAVE_ANIM_FX_GARLAND
  { &anim_fx_garland, 3 },              // 4 к/с
#endif
#ifdef HAVE_ANIM_FX_LANTERN
  { &anim_fx_lantern, 2 },
#endif
#ifdef HAVE_ANIM_FX_STAR
  { &anim_fx_star, 3 },
#endif
  { nullptr, 1 },
};

#define SNOW_N 14
struct Flake { float x, y, v, ph; };
// Окно со снегом: маска "стекла" из генератора (1 бит на пиксель арта), снежинки рисует код
struct SnowWin {
  const uint8_t *mask;
  int x, y, w, h, stride;               // в пикселях арта (холст 156×156)
  lv_obj_t *obj;
  Flake f[SNOW_N];
};
static SnowWin roomSnow = { ROOM_WIN_MASK, ROOM_WIN_X, ROOM_WIN_Y, ROOM_WIN_W, ROOM_WIN_H, ROOM_WIN_STRIDE, nullptr, {} };
static SnowWin kitSnow = { KIT_WIN_MASK, KIT_WIN_X, KIT_WIN_Y, KIT_WIN_W, KIT_WIN_H, KIT_WIN_STRIDE, nullptr, {} };
static uint32_t roomTick = 0;
static lv_obj_t *fxKitScr = nullptr;    // экран кухни (его анимации идут от того же таймера)

// Кухня (tools/make_kitchen.py): гирлянда и огонь в духовке
static BgLoop kitLoops[] = {
#ifdef HAVE_ANIM_FX_KGARLAND
  { &anim_fx_kgarland, 3 },             // 4 к/с
#endif
#ifdef HAVE_ANIM_FX_OVEN
  { &anim_fx_oven, 2 },                 // 6 к/с
#endif
  { nullptr, 1 },
};

static bool win_glass(const SnowWin &w, int x, int y) {
  if (x < 0 || y < 0 || x >= w.w || y >= w.h) return false;
  return w.mask[y * w.stride + x / 8] & (0x80 >> (x % 8));
}

static void snow_draw_cb(lv_event_t *e) {
  const SnowWin &w = *(const SnowWin *)lv_event_get_user_data(e);
  lv_draw_ctx_t *ctx = lv_event_get_draw_ctx(e);
  lv_area_t o;
  lv_obj_get_coords(w.obj, &o);
  lv_draw_rect_dsc_t d;
  lv_draw_rect_dsc_init(&d);
  d.bg_color = lv_color_hex(0xF4F8FF);
  for (const Flake &f : w.f) {
    const int x = (int)(f.x + 0.9f * sinf(f.ph + roomTick * 0.25f));
    const int y = (int)f.y;
    if (!win_glass(w, x, y)) continue;   // рама окна, шторы и всё вокруг — снежинку не видно
    d.bg_opa = f.v > 0.6f ? LV_OPA_COVER : LV_OPA_80;   // дальние — медленнее и чуть прозрачнее
    lv_area_t a = { (lv_coord_t)(o.x1 + x * 3), (lv_coord_t)(o.y1 + y * 3),
                    (lv_coord_t)(o.x1 + x * 3 + 2), (lv_coord_t)(o.y1 + y * 3 + 2) };
    lv_draw_rect(ctx, &d, &a);
  }
}

static void flake_reset(const SnowWin &w, Flake &f, bool anywhere) {
  f.x = random(w.w);
  f.y = anywhere ? random(w.h) : -1 - random(6);
  f.v = 0.35f + random(50) / 100.0f;     // 0.35..0.85 пикселя арта за кадр
  f.ph = random(628) / 100.0f;
}

static void snow_tick(SnowWin &w) {
  if (!w.obj) return;
  for (Flake &f : w.f) {
    f.y += f.v;
    if (f.y >= w.h) flake_reset(w, f, false);
  }
  lv_obj_invalidate(w.obj);              // только окно (~130×120 точек)
}

static void loops_tick(BgLoop *loops, size_t n) {
  for (size_t i = 0; i < n; i++) {
    BgLoop &l = loops[i];
    if (!l.count || roomTick % l.every) continue;
    l.idx = (l.idx + 1) % l.count;
    const AnimFrame &f = l.an->frames[l.idx];
    lv_img_set_src(l.img, &l.frames[l.idx]);
    lv_obj_set_pos(l.img, (SCR_H - 468) / 2 + f.ox, (SCR_H - 468) / 2 + f.oy);
  }
}

static void room_fx_tick(lv_timer_t *) {
  lv_obj_t *act = lv_scr_act();          // часы/сон/настройки — ничего не видно, не тратим процессор
  if (act == mainScr) {
    roomTick++;
    loops_tick(bgLoops, sizeof bgLoops / sizeof bgLoops[0]);
    snow_tick(roomSnow);
  } else if (act && act == fxKitScr) {
    roomTick++;
    loops_tick(kitLoops, sizeof kitLoops / sizeof kitLoops[0]);
    snow_tick(kitSnow);
  }
}

static void loops_init(BgLoop *loops, size_t n, lv_obj_t *scr) {
  for (size_t i = 0; i < n; i++) {
    BgLoop &l = loops[i];
    if (!l.an) continue;
    l.frames = (lv_img_dsc_t *)calloc(l.an->count, sizeof(lv_img_dsc_t));
    if (!l.frames) continue;
    l.count = expand_anim(l.an, l.frames);
    if (!l.count) continue;
    l.img = lv_img_create(scr);
    lv_obj_clear_flag(l.img, LV_OBJ_FLAG_CLICKABLE);
    const AnimFrame &f = l.an->frames[0];
    lv_img_set_src(l.img, &l.frames[0]);
    lv_obj_set_pos(l.img, (SCR_H - 468) / 2 + f.ox, (SCR_H - 468) / 2 + f.oy);
  }
}

static void snow_init(SnowWin &w, lv_obj_t *scr) {
  w.obj = lv_obj_create(scr);
  lv_obj_remove_style_all(w.obj);
  lv_obj_clear_flag(w.obj, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_size(w.obj, w.w * 3, w.h * 3);
  lv_obj_set_pos(w.obj, (SCR_H - 468) / 2 + w.x * 3, (SCR_H - 468) / 2 + w.y * 3);
  lv_obj_add_event_cb(w.obj, snow_draw_cb, LV_EVENT_DRAW_MAIN, &w);
  for (Flake &f : w.f) flake_reset(w, f, true);
}

static void room_fx_init(lv_obj_t *scr) {
#if ROOM_FX
  loops_init(bgLoops, sizeof bgLoops / sizeof bgLoops[0], scr);
  snow_init(roomSnow, scr);
  lv_timer_create(room_fx_tick, FX_FRAME_MS, NULL);
#else
  (void)scr;
#endif
}

static void kitchen_fx_init(lv_obj_t *scr) {   // поверх фона кухни, под яйцом и столом
#if ROOM_FX
  loops_init(kitLoops, sizeof kitLoops / sizeof kitLoops[0], scr);
  snow_init(kitSnow, scr);
  fxKitScr = scr;
#else
  (void)scr;
#endif
}

// Во флеше картинка 156×156 (1 пиксель арта, 48 КБ). При запуске один раз увеличиваем ×3
// в PSRAM (468×468, ~430 КБ) — дальше это обычная готовая картинка, без масштабирования на лету.
// Фон хранится во флеше 1:1 (bg_*), при включении один раз увеличивается ×3 во внешнюю память
[[maybe_unused]] static const lv_img_dsc_t *expand_bg(const lv_img_dsc_t &s) {
  const int W = s.header.w * 3, H = s.header.h * 3;
  uint16_t *buf = (uint16_t *)alloc_big((size_t)W * H * 2);
  if (!buf) return nullptr;             // нет памяти — останется однотонный фон
  const uint16_t *src = (const uint16_t *)s.data;
  for (int y = 0; y < H; y++) {
    const uint16_t *row = src + (y / 3) * s.header.w;
    uint16_t *d = buf + y * W;
    for (int x = 0; x < W; x++) d[x] = row[x / 3];
  }
  lv_img_dsc_t *dsc = (lv_img_dsc_t *)calloc(1, sizeof(lv_img_dsc_t));
  if (!dsc) return nullptr;
  dsc->header.cf = LV_IMG_CF_TRUE_COLOR;
  dsc->header.w = W;
  dsc->header.h = H;
  dsc->data_size = (uint32_t)W * H * 2;
  dsc->data = (const uint8_t *)buf;
  return dsc;
}

static void room_init(lv_obj_t *scr) {
#ifdef HAVE_SPR_BG_ROOM
  const lv_img_dsc_t *dsc = expand_bg(spr_bg_room);
  if (!dsc) return;
  const int W = dsc->header.w, H = dsc->header.h;
  lv_obj_t *img = lv_img_create(scr);
  lv_img_set_src(img, dsc);
  lv_obj_set_pos(img, (SCR_H - W) / 2, (SCR_H - H) / 2);   // 468 на экране 466: по 1 точке за край
  lv_obj_clear_flag(img, LV_OBJ_FLAG_CLICKABLE);
  room_fx_init(scr);
#else
  (void)scr;
#endif
}

// ---------------- Окно состояния (долгое нажатие на питомца) ----------------
// Картинка art/ui/ui_popup_empty.png, ячейки — из ui_popup_full.png (tools/png2lvgl.py).
// Появляется 24 к/с: выезжает снизу с подскоком, потом ячейки заполняются по одной.
// Закрывается только крестиком: пока окно открыто, остальной экран не нажимается.
#define TOP_BARS 0                      // 1 — вернуть полоски по верху экрана
static lv_obj_t *popLayer = nullptr, *popBox = nullptr;
#ifdef HAVE_UI_POPUP
static lv_obj_t *popCell[POPUP_BARS][POPUP_CELLS];
#endif
static int popWant[2] = { 0, 0 };       // сколько ячеек должно гореть
static int popShown = 0;                // сколько уже показано (для анимации заполнения)
static int popStep = -1;                // кадр анимации (-1 — не идёт)
static bool popClosing = false;
static lv_timer_t *popTimer = nullptr;
// Сдвиг вниз от места, точек (кратно 3 — пиксели арта не "плывут"); один шаг — 1/24 секунды
static const int16_t POP_IN[]  = { 330, 255, 186, 123, 69, 24, -9, -24, -21, -9, 3, 6, 3, 0 };
static const int16_t POP_OUT[] = { -6, -12, -9, 6, 36, 84, 150, 231, 330 };
#define POP_FRAME_MS 42                 // 24 кадра в секунду
#define POP_CELL_EVERY 2                // ячейки загораются 12 раз в секунду
#define POP_X ((466 - (int)ui_popup_base.header.w) / 2)      // по центру
#define POP_Y (227 - (int)ui_popup_base.header.h / 2)        // чуть выше середины экрана


static int pop_cells(float v) { return v <= 0 ? 0 : LV_MIN(5, (int)ceilf(v / 20.0f - 0.001f)); }   // 1..20 → 1, 81..100 → 5

static void popup_cells_show(int n) {
#ifdef HAVE_UI_POPUP
  for (int b = 0; b < POPUP_BARS && b < 2; b++)
    for (int c = 0; c < POPUP_CELLS; c++) {
      if (c < LV_MIN(n, popWant[b])) lv_obj_clear_flag(popCell[b][c], LV_OBJ_FLAG_HIDDEN);
      else lv_obj_add_flag(popCell[b][c], LV_OBJ_FLAG_HIDDEN);
    }
#else
  (void)n;
#endif
}

static void popup_tick(lv_timer_t *t) {
  popStep++;
  if (popClosing) {
    if (popStep >= (int)(sizeof(POP_OUT) / sizeof(POP_OUT[0]))) {
      lv_obj_add_flag(popLayer, LV_OBJ_FLAG_HIDDEN);
      lv_timer_del(t); popTimer = nullptr; popStep = -1;
      return;
    }
    lv_obj_set_pos(popBox, POP_X, POP_Y + POP_OUT[popStep]);
    return;
  }
  const int nIn = sizeof(POP_IN) / sizeof(POP_IN[0]);
  if (popStep < nIn) {                  // выезжает с подскоком
    lv_obj_set_pos(popBox, POP_X, POP_Y + POP_IN[popStep]);
    return;
  }
  // приземлилось — ячейки загораются по одной
  if (popShown < LV_MAX(popWant[0], popWant[1])) {
    if ((popStep - nIn) % POP_CELL_EVERY == 0) popup_cells_show(++popShown);
    return;
  }
  lv_timer_del(t); popTimer = nullptr; popStep = -1;
}

static void popup_start(bool closing) {
  popClosing = closing;
  popStep = -1;
  if (popTimer) lv_timer_del(popTimer);
  popTimer = lv_timer_create(popup_tick, POP_FRAME_MS, NULL);
  popup_tick(popTimer);
}

static void popup_open() {
  if (!popLayer || !lv_obj_has_flag(popLayer, LV_OBJ_FLAG_HIDDEN)) return;
  const PetState &s = pet->state();
  popWant[0] = pop_cells(s.satiety);
  popWant[1] = pop_cells(s.fun);
  popShown = 0;
  popup_cells_show(0);
  lv_obj_move_foreground(popLayer);     // поверх всех значков, кнопок и надписей
  if (curtain) lv_obj_move_foreground(curtain);
  lv_obj_clear_flag(popLayer, LV_OBJ_FLAG_HIDDEN);
  haptics_play(HAP_TICK);
  popup_start(false);
}

static void popup_close_cb(lv_event_t *) {
  if (popClosing && popTimer) return;
  haptics_play(HAP_TICK);
  popup_cells_show(5);                  // если закрыли во время заполнения — показать всё как есть
  popup_start(true);
}

static void popup_long_cb(lv_event_t *) {
  if (shyPlaying) return;
  popup_open();
}

static void popup_update(float satiety, float fun) {   // раз в секунду: значения могли измениться
  if (!popLayer || lv_obj_has_flag(popLayer, LV_OBJ_FLAG_HIDDEN) || popTimer) return;
  popWant[0] = pop_cells(satiety);
  popWant[1] = pop_cells(fun);
  popup_cells_show(5);
}

static void popup_init(lv_obj_t *scr) {
#ifdef HAVE_UI_POPUP
  popLayer = lv_obj_create(scr);       // невидимый слой на весь экран: ловит нажатия мимо окна
  lv_obj_remove_style_all(popLayer);
  lv_obj_set_size(popLayer, SCR_H, SCR_H);
  lv_obj_add_flag(popLayer, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_clear_flag(popLayer, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
  lv_obj_add_flag(popLayer, LV_OBJ_FLAG_HIDDEN);
  popBox = lv_img_create(popLayer);
  lv_img_set_src(popBox, &ui_popup_base);
  lv_obj_set_size(popBox, ui_popup_base.header.w, ui_popup_base.header.h);   // ровно по картинке, иначе она повторится по краю
  lv_obj_set_pos(popBox, POP_X, POP_Y);
  for (int b = 0; b < POPUP_BARS && b < 2; b++)
    for (int c = 0; c < POPUP_CELLS; c++) {
      const PopupCell &pc = ui_popup_cells[b * POPUP_CELLS + c];
      popCell[b][c] = lv_img_create(popBox);
      lv_img_set_src(popCell[b][c], &pc.img);
      lv_obj_set_pos(popCell[b][c], pc.x, pc.y);
      lv_obj_add_flag(popCell[b][c], LV_OBJ_FLAG_HIDDEN);
    }
  lv_obj_t *x = lv_obj_create(popBox);  // крестик: зона нажатия чуть больше рисунка — под палец
  lv_obj_remove_style_all(x);
  lv_obj_set_size(x, POPUP_CLOSE_W + 18, POPUP_CLOSE_H + 18);
  lv_obj_set_pos(x, POPUP_CLOSE_X - 9, POPUP_CLOSE_Y - 9);
  lv_obj_add_flag(x, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(x, popup_close_cb, LV_EVENT_CLICKED, NULL);
  lv_obj_add_flag(popBox, LV_OBJ_FLAG_OVERFLOW_VISIBLE);   // зона крестика выходит за край картинки
  lv_obj_clear_flag(popBox, LV_OBJ_FLAG_SCROLLABLE);        // без полосы прокрутки
  lv_obj_set_scrollbar_mode(popBox, LV_SCROLLBAR_MODE_OFF);
  lv_obj_set_scrollbar_mode(popLayer, LV_SCROLLBAR_MODE_OFF);
#else
  (void)scr;
#endif
}

// ---------------- Окно действий (свайп одним пальцем снизу вверх) ----------------
// Картинка art/ui/ui_popup_actions.png: еда, игра, мытьё. Вылетает так же, как окно состояния
// (те же кадры POP_IN / POP_OUT, 24 к/с), закрывается только крестиком.
// Кнопки при нажатии сжимаются и возвращаются (как прежние круглые кнопки).
static lv_obj_t *actLayer = nullptr, *actBox = nullptr;
static int  actStep = -1;
static bool actClosing = false;
static lv_timer_t *actTimer = nullptr;
#ifdef HAVE_UI_ACTIONS
#define ACT_X ((466 - (int)ui_actions_base.header.w) / 2)
#define ACT_Y (227 - (int)ui_actions_base.header.h / 2)
#endif

static bool actions_open_now() { return actLayer && !lv_obj_has_flag(actLayer, LV_OBJ_FLAG_HIDDEN); }

static void actions_tick(lv_timer_t *t) {
#ifdef HAVE_UI_ACTIONS
  actStep++;
  const int16_t *seq = actClosing ? POP_OUT : POP_IN;
  const int n = actClosing ? (int)(sizeof(POP_OUT) / sizeof(POP_OUT[0])) : (int)(sizeof(POP_IN) / sizeof(POP_IN[0]));
  if (actStep >= n) {
    if (actClosing) lv_obj_add_flag(actLayer, LV_OBJ_FLAG_HIDDEN);
    lv_timer_del(t); actTimer = nullptr; actStep = -1;
    return;
  }
  lv_obj_set_pos(actBox, ACT_X, ACT_Y + seq[actStep]);
#else
  (void)t;
#endif
}

static void actions_start(bool closing) {
  actClosing = closing;
  actStep = -1;
  if (actTimer) lv_timer_del(actTimer);
  actTimer = lv_timer_create(actions_tick, POP_FRAME_MS, NULL);
  actions_tick(actTimer);
}

static void actions_open() {
  if (!actLayer || actions_open_now()) return;
  if (popLayer && !lv_obj_has_flag(popLayer, LV_OBJ_FLAG_HIDDEN)) return;   // открыто окно состояния
  lv_obj_move_foreground(actLayer);
  if (curtain) lv_obj_move_foreground(curtain);   // волна перехода — всё равно поверх окна
  lv_obj_clear_flag(actLayer, LV_OBJ_FLAG_HIDDEN);
  haptics_play(HAP_TICK);
  actions_start(false);
}

static void actions_close_cb(lv_event_t *) {
  if (actClosing && actTimer) return;
  haptics_play(HAP_TICK);
  actions_start(true);
}

static void actions_close_now() {                 // без анимации (например, ушли в мини-игру)
  if (actTimer) { lv_timer_del(actTimer); actTimer = nullptr; actStep = -1; }
  if (actLayer) lv_obj_add_flag(actLayer, LV_OBJ_FLAG_HIDDEN);
}

static void kitchen_open();
static void actions_btn_cb(lv_event_t *e) {
  if (actTimer) return;                           // окно ещё вылетает/улетает
  const Action a = (Action)(intptr_t)lv_event_get_user_data(e);
  if (a == A_FEED) { kitchen_open(); return; }    // еда — на кухню (окно закроется под волной)
  if (a == A_PLAY) actions_close_now();           // игра — свой экран
  action_cb(e);
}

static void main_gesture_cb(lv_event_t *) {
  // свайп одним пальцем снизу вверх — окно действий
  if (lv_indev_get_gesture_dir(lv_indev_get_act()) == LV_DIR_TOP && lv_scr_act() == mainScr) actions_open();
}

static void actions_init(lv_obj_t *scr) {
#ifdef HAVE_UI_ACTIONS
  actLayer = lv_obj_create(scr);                  // невидимый слой на весь экран: ловит нажатия мимо окна
  lv_obj_remove_style_all(actLayer);
  lv_obj_set_size(actLayer, SCR_H, SCR_H);
  lv_obj_add_flag(actLayer, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_clear_flag(actLayer, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
  lv_obj_set_scrollbar_mode(actLayer, LV_SCROLLBAR_MODE_OFF);
  lv_obj_add_flag(actLayer, LV_OBJ_FLAG_HIDDEN);
  actBox = lv_img_create(actLayer);
  lv_img_set_src(actBox, &ui_actions_base);
  lv_obj_set_size(actBox, ui_actions_base.header.w, ui_actions_base.header.h);   // ровно по картинке
  lv_obj_set_pos(actBox, ACT_X, ACT_Y);
  lv_obj_add_flag(actBox, LV_OBJ_FLAG_OVERFLOW_VISIBLE);
  lv_obj_clear_flag(actBox, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
  lv_obj_set_scrollbar_mode(actBox, LV_SCROLLBAR_MODE_OFF);
  static const Action ACTS[3] = { A_FEED, A_PLAY, A_CLEAN };
  for (int i = 0; i < 3; i++) {
    const PopupCell &pc = ui_actions_btns[i];
    lv_obj_t *b = lv_img_create(actBox);
    lv_img_set_src(b, &pc.img);
    lv_img_set_antialias(b, false);
    lv_obj_set_pos(b, pc.x, pc.y);
    lv_obj_set_size(b, pc.img.header.w, pc.img.header.h);
    lv_img_set_pivot(b, pc.img.header.w / 2, pc.img.header.h / 2);   // сжимается к центру
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(b, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(b, img_button_press_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(b, img_button_press_cb, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(b, img_button_press_cb, LV_EVENT_PRESS_LOST, NULL);
    lv_obj_add_event_cb(b, actions_btn_cb, LV_EVENT_CLICKED, (void *)(intptr_t)ACTS[i]);
  }
  lv_obj_t *x = lv_obj_create(actBox);           // крестик: зона нажатия чуть больше рисунка
  lv_obj_remove_style_all(x);
  lv_obj_set_size(x, ACTIONS_CLOSE_W + 18, ACTIONS_CLOSE_H + 18);
  lv_obj_set_pos(x, ACTIONS_CLOSE_X - 9, ACTIONS_CLOSE_Y - 9);
  lv_obj_add_flag(x, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(x, actions_close_cb, LV_EVENT_CLICKED, NULL);
#endif
  lv_obj_add_event_cb(scr, main_gesture_cb, LV_EVENT_GESTURE, NULL);
}

// ---------------- Публичное ----------------
void ui_init(Pet *p) {
  pet = p;
  lv_obj_t *scr = lv_scr_act();
  lv_obj_set_style_bg_color(scr, lv_color_hex(SCREEN_BG_COLOR), 0);   // фон главного экрана (config.h)
  lv_obj_clear_flag(scr, LV_OBJ_FLAG_SCROLLABLE);
  room_init(scr);                       // комната (art/bg/bg_room.png) — под всем остальным

  // Шкалы по верхнему краю: сытость, радость, чистота, энергия
  // Три дуги симметрично относительно верха экрана (270°): по 44° с зазором 4°
  if (TOP_BARS && !bars_init(scr)) {     // нет памяти — простые дуги вместо пиксельных полосок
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
  lv_obj_add_event_cb(body, popup_long_cb, LV_EVENT_LONG_PRESSED, NULL);   // долгое нажатие — окно состояния

  eggImg = lv_img_create(body);
  lv_img_set_src(eggImg, &spr_egg_idle_0);
  lv_obj_align(eggImg, LV_ALIGN_BOTTOM_MID, 0, 0);
  lv_obj_add_flag(eggImg, LV_OBJ_FLAG_HIDDEN);
  lv_img_set_antialias(eggImg, false);                 // при повороте пиксели остаются чёткими
  lv_obj_add_flag(body, LV_OBJ_FLAG_OVERFLOW_VISIBLE); // качаясь, яйцо выходит за рамку тела
  lv_img_set_pivot(eggImg, spr_egg_idle_0.header.w / 2, spr_egg_idle_0.header.h - 1);   // качается от низа
  lv_timer_create(wobble_timer_cb, WOBBLE_EVERY_MS, NULL);
#ifdef HAVE_ANIM_WOBBLE
  if (player_init(wobP, &anim_wobble, WOBBLE_FPS, nullptr)) wobCount = wobP.count;
#endif
#ifdef HAVE_ANIM_SHY
  player_init(shyP, &anim_shy, SHY_FPS, shy_done);
#endif
#ifdef ARDUINO
  Serial.printf("[ui] frames: wobble %d, shy %d\n", wobP.count, shyP.count);
#endif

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

#if SHOW_BATTERY
  // Временно: заряд батареи над яйцом
  lblBattery = lv_label_create(scr);
  lv_obj_set_style_text_font(lblBattery, &lv_font_montserrat_16, 0);
  lv_obj_set_style_text_color(lblBattery, lv_color_hex(0xD0D0DA), 0);
  lv_obj_align(lblBattery, LV_ALIGN_TOP_MID, 0, 68);
#endif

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
  popup_init(scr);                      // окно состояния — поверх всего на главном экране
  settings_init();                      // настройки: свайп двумя пальцами сверху вниз
  lv_timer_pause(bubbleTimer);

  // Еда / игра / мытьё — в окне действий (свайп снизу вверх); прежние круглые кнопки — art/archive/buttons_round_v1
  actions_init(scr);

  // Экран ожидания: только часы и дата, тусклые, на чёрном (AMOLED почти не тратит энергию)
  aodScr = lv_obj_create(NULL);
  lv_obj_set_style_bg_color(aodScr, C_BG, 0);
  lv_obj_clear_flag(aodScr, LV_OBJ_FLAG_SCROLLABLE);
  // Пиксельные часы на весь экран (рисует clock_draw_cb); сдвиг против выгорания — lv_obj_set_pos
  aodBox = lv_obj_create(aodScr);
  lv_obj_remove_style_all(aodBox);
  lv_obj_set_size(aodBox, SCR_H, SCR_H);
  lv_obj_set_pos(aodBox, 0, 0);
  lv_obj_clear_flag(aodBox, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(aodBox, clock_draw_cb, LV_EVENT_DRAW_MAIN, NULL);

  // Сон на зарядке: кадры 96×96 арта (288×288 точек) по центру
  sleepBox = lv_obj_create(aodScr);
  lv_obj_remove_style_all(sleepBox);
  lv_obj_set_size(sleepBox, SCR_H, SCR_H);
  lv_obj_set_pos(sleepBox, 0, 0);
  lv_obj_clear_flag(sleepBox, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(sleepBox, sleep_draw_cb, LV_EVENT_DRAW_MAIN, NULL);
  lv_obj_add_flag(sleepBox, LV_OBJ_FLAG_HIDDEN);
  sleep_init();
  // Экран ожидания: свайп — "сон / часы", удержание пальца — разбудить
  lv_obj_clear_flag(aodScr, LV_OBJ_FLAG_GESTURE_BUBBLE);   // жест ловит сам экран (иначе "всплывает" в никуда)
  lv_obj_add_event_cb(aodScr, aod_touch_cb, LV_EVENT_GESTURE, NULL);
  lv_obj_add_event_cb(aodScr, aod_touch_cb, LV_EVENT_SHORT_CLICKED, NULL);
  lv_obj_add_event_cb(aodScr, aod_touch_cb, LV_EVENT_PRESSED, NULL);
  lv_obj_add_event_cb(aodScr, aod_touch_cb, LV_EVENT_PRESSING, NULL);
  lv_obj_add_event_cb(aodScr, aod_touch_cb, LV_EVENT_RELEASED, NULL);
  lv_obj_add_event_cb(aodScr, aod_touch_cb, LV_EVENT_PRESS_LOST, NULL);
  // Слой белой заливки — поверх всех экранов, нажатия пропускает, сам ничего не закрашивает
  fillObj = lv_obj_create(lv_layer_top());
  lv_obj_remove_style_all(fillObj);
  lv_obj_set_size(fillObj, SCR_H, SCR_H);
  lv_obj_clear_flag(fillObj, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(fillObj, fill_draw_cb, LV_EVENT_DRAW_MAIN, NULL);
  lv_timer_create(fx_tick, FX_FRAME_MS, NULL);

  lv_timer_create(blink_cb, 3000, NULL);
  start_idle_bounce();
  lv_obj_move_foreground(curtain);                  // волна перехода — поверх всего (до первой отрисовки, бесплатно)
  ui_update(hal_now());
}

// ---- сон на зарядке ----
// ---- Сон на зарядке: спящее личико ----
// Сцена собирается кодом из маленьких рисунков (1 единица = 6 точек экрана = 2 пикселя арта):
// личико дышит, на выдохе приоткрывает ротик, у ротика надувается пузырь, над головой всплывают сны
// (zZ, сердечко, z z Z, звёздочка — по очереди), вокруг мерцают звёзды. Цикл 12 с, 8 кадров/с.
// Перерисовывается только область личика и крошечные звёзды; картинок во флеше нет.
#define SLEEP_FPS 8
#define SL_PX 6                                   // точек на единицу рисунка
#define SL_LOWER 2                                // всё чуть ниже центра (в единицах)
#define SL_X0 (233 - (int)(19.5f * SL_PX))        // где единица (0,0) — центр личика в центре экрана
#define SL_Y0 (233 - (int)(21.5f * SL_PX) + SL_LOWER * SL_PX)
static int  sleepCount = 1;                       // 1 — сон есть (0 — только часы)
static uint32_t sleepT = 0;                       // тик сцены
static lv_timer_t *sleepTimer = nullptr;
static bool sleepMode = false;                    // в режиме ожидания: true — сон, false — часы
static uint32_t lastGesture = 0;                  // когда был последний свайп (мс)

static const char *const SL_EYE[] = { "##........##", "###......###", ".###....###.", "..########..", "...######...", nullptr };
static const char *const SL_EYE_SQ[] = { "............", "#..........#", "###......###", ".##########.", "...######...", nullptr };
static const char *const SL_CHEEK[] = { ".#####.", "##...##", "#.....#", "##...##", ".#####.", nullptr };
static const char *const SL_CHEEK_FILL[] = { ".......", "..###..", ".#####.", "..###..", nullptr };
static const char *const SL_MOUTH[] = { ".###.", "#...#", nullptr };
static const char *const SL_MOUTH_O[] = { ".###.", "#...#", ".###.", nullptr };
static const char *const SL_LASH_L[] = { "#.", ".#", nullptr };
static const char *const SL_LASH_R[] = { ".#", "#.", nullptr };
static const char *const SL_Z_BIG[] = { "########", "########", ".....##.", "....##..", "...##...", "..##....", ".##.....", "########", "########", nullptr };
static const char *const SL_Z_SMALL[] = { "#####", "#####", "..##.", ".##..", "#####", "#####", nullptr };
static const char *const SL_Z_TINY[] = { "###", ".#.", "###", nullptr };
static const char *const SL_HEART[] = { ".##.##.", "#######", "#######", ".#####.", "..###..", "...#...", nullptr };
static const char *const SL_STAR[] = { "...#...", "..###..", "#######", ".#####.", ".##.##.", "##...##", nullptr };
static const char *const SL_BUB1[] = { ".#.", "#.#", ".#.", nullptr };
static const char *const SL_BUB2[] = { ".##.", "#..#", "#..#", ".##.", nullptr };
static const char *const SL_BUB3[] = { ".###.", "#...#", "#...#", "#...#", ".###.", nullptr };
static const char *const SL_POP[] = { "#.#", "...", "#.#", nullptr };
static const int16_t SL_SKY[][2] = { { -150, -120 }, { 140, -140 }, { -185, 10 }, { 190, 40 },
                                     { -120, 150 }, { 110, 160 }, { -40, -185 }, { 60, -175 } };
#define SL_WHITE  0xFFFFFF
#define SL_PINK   0xFF9EB5
#define SL_YELLOW 0xFFE08A
#define SL_BUBBLE 0xC8E8FF

static void sl_stamp(lv_draw_ctx_t *ctx, const lv_area_t &o, const char *const *pat, int ux, int uy, uint32_t col) {
  lv_draw_rect_dsc_t d;
  lv_draw_rect_dsc_init(&d);
  d.bg_color = lv_color_hex(col);
  for (int j = 0; pat[j]; j++) {
    const char *row = pat[j];
    for (int i = 0; row[i];) {
      if (row[i] != '#') { i++; continue; }
      int k = i;
      while (row[k] == '#') k++;                  // подряд идущие клетки — одним прямоугольником
      lv_area_t a = { (lv_coord_t)(o.x1 + SL_X0 + (ux + i) * SL_PX), (lv_coord_t)(o.y1 + SL_Y0 + (uy + j) * SL_PX),
                      (lv_coord_t)(o.x1 + SL_X0 + (ux + k) * SL_PX - 1), (lv_coord_t)(o.y1 + SL_Y0 + (uy + j + 1) * SL_PX - 1) };
      lv_draw_rect(ctx, &d, &a);
      i = k;
    }
  }
}

static void sleep_draw_cb(lv_event_t *e) {
  lv_draw_ctx_t *ctx = lv_event_get_draw_ctx(e);
  lv_area_t o;
  lv_obj_get_coords(sleepBox, &o);
  const int t = (int)(sleepT % 96), cyc = t / 24, k = t % 24;
  // звёзды вокруг: каждая мигает в своём ритме, иногда вспыхивает "плюсиком"
  lv_draw_rect_dsc_t d;
  lv_draw_rect_dsc_init(&d);
  for (int i = 0; i < 8; i++) {
    const int ph = (t + i * 5) % 16;
    const int x = o.x1 + 233 + SL_SKY[i][0], y = o.y1 + 233 + SL_SKY[i][1];
    if (ph < 10) {
      d.bg_color = lv_color_hex(0x9696AA);
      lv_area_t a = { (lv_coord_t)x, (lv_coord_t)y, (lv_coord_t)(x + 2), (lv_coord_t)(y + 2) };
      lv_draw_rect(ctx, &d, &a);
    } else if (ph < 13) {
      d.bg_color = lv_color_hex(i % 2 ? SL_YELLOW : SL_WHITE);
      lv_area_t h = { (lv_coord_t)(x - 3), (lv_coord_t)y, (lv_coord_t)(x + 5), (lv_coord_t)(y + 2) };
      lv_area_t v = { (lv_coord_t)x, (lv_coord_t)(y - 3), (lv_coord_t)(x + 2), (lv_coord_t)(y + 5) };
      lv_draw_rect(ctx, &d, &h);
      lv_draw_rect(ctx, &d, &v);
    }
  }
  // личико: на выдохе на единицу ниже
  const int b = (k >= 6 && k < 18) ? 1 : 0;
  const bool twitch = cyc == 2 && (k == 3 || k == 4);        // раз в 12 с зажмуривается во сне
  sl_stamp(ctx, o, twitch ? SL_EYE_SQ : SL_EYE, 3, 16 + b, SL_WHITE);
  sl_stamp(ctx, o, SL_EYE, 24, 16 + b, SL_WHITE);
  sl_stamp(ctx, o, SL_LASH_L, 1, 15 + b, SL_WHITE);
  sl_stamp(ctx, o, SL_LASH_R, 36, 15 + b, SL_WHITE);
  sl_stamp(ctx, o, SL_CHEEK_FILL, 0, 21 + b, SL_PINK);
  sl_stamp(ctx, o, SL_CHEEK_FILL, 32, 21 + b, SL_PINK);
  sl_stamp(ctx, o, SL_CHEEK, 0, 21 + b, SL_WHITE);
  sl_stamp(ctx, o, SL_CHEEK, 32, 21 + b, SL_WHITE);
  sl_stamp(ctx, o, (k >= 9 && k < 15) ? SL_MOUTH_O : SL_MOUTH, 18, 21 + b, SL_WHITE);
  // пузырь у ротика: растёт на вдохе, сдувается на выдохе; в цикле со звёздочкой — лопается
  static const int8_t BUB[24] = { 0, 1, 1, 2, 2, 3, 3, 3, 2, 2, 2, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
  int size = BUB[k];
  if (cyc == 3 && (k == 6 || k == 7)) { sl_stamp(ctx, o, SL_POP, 24, 23 + b, SL_BUBBLE); size = 0; }
  if (size) sl_stamp(ctx, o, size == 1 ? SL_BUB1 : size == 2 ? SL_BUB2 : SL_BUB3, 23, 22 + b, SL_BUBBLE);
  // сны над правым глазом: всплывают и покачиваются
  const int sway = (int)lroundf(sinf(k * 0.6f));
  switch (cyc) {
    case 0:   // zZ
      if (k >= 2 && k < 20) sl_stamp(ctx, o, SL_Z_SMALL, 26 + sway, 6 - LV_MIN(2, (k - 2) / 6), SL_WHITE);
      if (k >= 6 && k < 22) sl_stamp(ctx, o, SL_Z_BIG, 33, -LV_MIN(2, (k - 6) / 6), SL_WHITE);
      break;
    case 1:   // сердечко (в конце мигает)
      if (k >= 2 && k < 22 && (k < 19 || k % 2)) sl_stamp(ctx, o, SL_HEART, 29 + sway, 7 - (k - 2) / 3, SL_PINK);
      break;
    case 2:   // z z Z
      if (k >= 2 && k < 18) sl_stamp(ctx, o, SL_Z_TINY, 26, 9 - (k - 2) / 5, SL_WHITE);
      if (k >= 5 && k < 20) sl_stamp(ctx, o, SL_Z_SMALL, 30 + sway, 5 - (k - 5) / 5, SL_WHITE);
      if (k >= 8 && k < 22) sl_stamp(ctx, o, SL_Z_BIG, 35, -(k - 8) / 5, SL_WHITE);
      break;
    default:  // звёздочка (мерцает)
      if (k >= 2 && k < 22) sl_stamp(ctx, o, SL_STAR, 29 + sway, 7 - (k - 2) / 3, (k / 2) % 3 ? SL_YELLOW : SL_WHITE);
      break;
  }
}

static void sleep_invalidate() {
  lv_area_t o;
  lv_obj_get_coords(sleepBox, &o);
  // личико и сны: единицы x -1..45, y -5..28
  lv_area_t a = { (lv_coord_t)(o.x1 + SL_X0 - SL_PX), (lv_coord_t)(o.y1 + SL_Y0 - 5 * SL_PX),
                  (lv_coord_t)(o.x1 + SL_X0 + 45 * SL_PX), (lv_coord_t)(o.y1 + SL_Y0 + 28 * SL_PX) };
  lv_obj_invalidate_area(sleepBox, &a);
  for (int i = 0; i < 8; i++) {                     // звёзды — по крошечному квадратику
    const int x = o.x1 + 233 + SL_SKY[i][0], y = o.y1 + 233 + SL_SKY[i][1];
    lv_area_t s = { (lv_coord_t)(x - 3), (lv_coord_t)(y - 3), (lv_coord_t)(x + 5), (lv_coord_t)(y + 5) };
    lv_obj_invalidate_area(sleepBox, &s);
  }
}

static void sleep_init() {}
static void sleep_show(int) { sleepT = 0; lv_obj_invalidate(sleepBox); }
static void sleep_tick(lv_timer_t *) {
  sleepT++;
  sleep_invalidate();
}
static void aod_mode(bool sleep) {
  sleepMode = sleep && sleepCount > 0;
  if (sleepMode) {
    lv_obj_add_flag(aodBox, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(sleepBox, LV_OBJ_FLAG_HIDDEN);
    sleep_show(0);
    if (!sleepTimer) sleepTimer = lv_timer_create(sleep_tick, 1000 / SLEEP_FPS, NULL);
  } else {
    if (sleepTimer) { lv_timer_del(sleepTimer); sleepTimer = nullptr; }
    lv_obj_add_flag(sleepBox, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(aodBox, LV_OBJ_FLAG_HIDDEN);
  }
}

static void aod_touch_cb(lv_event_t *e) {
  if (lv_event_get_code(e) == LV_EVENT_GESTURE) {
    lv_dir_t d = lv_indev_get_gesture_dir(lv_indev_get_act());
    // LVGL может прислать жест несколько раз за один свайп — учитываем первый
    if ((d == LV_DIR_LEFT || d == LV_DIR_RIGHT) && lv_tick_elaps(lastGesture) > 500) {
      lastGesture = lv_tick_get();
      aod_mode(!sleepMode && sleepCount > 0 && hal_usb_power());   // сон <-> часы (сон — только на зарядке)
    }
    return;
  }
  // Разбудить — удержанием пальца WAKE_HOLD_MS почти на месте (свайп не считается).
  // Пока держишь: вибрация нарастает от слабой к сильной, экран заливается белым снизу вверх.
  static uint32_t pressT = 0;
  static lv_point_t pressP;
  lv_point_t p;
  lv_indev_get_point(lv_indev_get_act(), &p);
  const lv_event_code_t code = lv_event_get_code(e);
  if (code == LV_EVENT_PRESSED) {
    pressT = lv_tick_get(); pressP = p; holding = true;
    hal_idle_display_on();                               // экран был погашен — покажем нарастание
    return;
  }
  if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) { hold_cancel(); return; }
  if (lv_tick_elaps(lastGesture) < 400) { hold_cancel(); return; }   // только что был свайп
#if WAKE_HOLD_MS > 0
  if (code == LV_EVENT_PRESSING && holding) {
    if (LV_ABS(p.x - pressP.x) >= 25 || LV_ABS(p.y - pressP.y) >= 25) { hold_cancel(); return; }  // это свайп
    // Первые HOLD_DEADZONE_MS ничего не видно — короткий тап просто показывает часы, без волны
    const uint32_t el = lv_tick_elaps(pressT);
    if (el < HOLD_DEADZONE_MS) return;
    const float k = (float)(el - HOLD_DEADZONE_MS) / (WAKE_HOLD_MS - HOLD_DEADZONE_MS);
    if (k >= 1.0f) {                                     // додержал — просыпаемся
      holding = false;
      haptics_stop();
      fill_stop();
      set_fill(0);                                       // экран полностью белый
      hal_screen_wake();
      return;
    }
    haptics_level(0.15f + 0.85f * k);                    // жжж — сильнее, сильнее…
    fillMoving = false;
    holdK = k;                                           // белый поднимается и экран ярчает — в такте fx_tick
  }
#else
  if (code == LV_EVENT_SHORT_CLICKED) hal_screen_wake();
#endif
}

// ---- Пиксельные часы экрана ожидания ----
// Свой маленький пиксельный шрифт: цифры часов 5×7 (клетка 10 точек) с тёмной "тенью",
// дата и подсказка — шрифт 3×5 (клетки 4 и 3 точки), между днём недели и числом — розовое сердечко.
// Перерисовка раз в минуту, картинок во флеше нет.
#define CK_TIME_U 10
#define CK_DATE_U 4
#define CK_HINT_U 3
#define CK_TIME_COL   0xD8D8E0
#define CK_SHADOW_COL 0x2E2E40
#define CK_DATE_COL   0x9A9AAE
#define CK_HINT_COL   0x55556A
#define CK_HEART_COL  0xFF9EB5
static char clockTime[8] = "00:00", clockDate[24] = "";

static const char *const CK_BIG[11][7] = {
  { ".###.", "##.##", "##.##", "##.##", "##.##", "##.##", ".###." },   // 0
  { "..##.", ".###.", "..##.", "..##.", "..##.", "..##.", ".####" },   // 1
  { ".###.", "##.##", "...##", "..##.", ".##..", "##...", "#####" },   // 2
  { "####.", "...##", "...##", ".###.", "...##", "...##", "####." },   // 3
  { "##.##", "##.##", "##.##", "#####", "...##", "...##", "...##" },   // 4
  { "#####", "##...", "####.", "...##", "...##", "##.##", ".###." },   // 5
  { ".###.", "##...", "##...", "####.", "##.##", "##.##", ".###." },   // 6
  { "#####", "...##", "..##.", "..##.", ".##..", ".##..", ".##.." },   // 7
  { ".###.", "##.##", "##.##", ".###.", "##.##", "##.##", ".###." },   // 8
  { ".###.", "##.##", "##.##", ".####", "...##", "...##", ".###." },   // 9
  { "..", "##", "##", "..", "##", "##", ".." },                        // :
};

struct CkGlyph { char c; const char *r[5]; };
static const CkGlyph CK_SMALL[] = {
  { '0', { "###", "#.#", "#.#", "#.#", "###" } }, { '1', { ".#.", "##.", ".#.", ".#.", "###" } },
  { '2', { "##.", "..#", ".#.", "#..", "###" } }, { '3', { "##.", "..#", ".#.", "..#", "##." } },
  { '4', { "#.#", "#.#", "###", "..#", "..#" } }, { '5', { "###", "#..", "##.", "..#", "##." } },
  { '6', { ".##", "#..", "###", "#.#", "###" } }, { '7', { "###", "..#", ".#.", ".#.", ".#." } },
  { '8', { "###", "#.#", "###", "#.#", "###" } }, { '9', { "###", "#.#", "###", "..#", "##." } },
  { 'A', { ".#.", "#.#", "###", "#.#", "#.#" } }, { 'B', { "##.", "#.#", "##.", "#.#", "##." } },
  { 'C', { ".##", "#..", "#..", "#..", ".##" } }, { 'D', { "##.", "#.#", "#.#", "#.#", "##." } },
  { 'E', { "###", "#..", "##.", "#..", "###" } }, { 'F', { "###", "#..", "##.", "#..", "#.." } },
  { 'G', { ".##", "#..", "#.#", "#.#", ".##" } }, { 'H', { "#.#", "#.#", "###", "#.#", "#.#" } },
  { 'I', { "###", ".#.", ".#.", ".#.", "###" } }, { 'J', { "..#", "..#", "..#", "#.#", ".#." } },
  { 'K', { "#.#", "#.#", "##.", "#.#", "#.#" } }, { 'L', { "#..", "#..", "#..", "#..", "###" } },
  { 'M', { "#...#", "##.##", "#.#.#", "#...#", "#...#" } }, { 'N', { "#..#", "##.#", "#.##", "#..#", "#..#" } },
  { 'O', { ".#.", "#.#", "#.#", "#.#", ".#." } }, { 'P', { "##.", "#.#", "##.", "#..", "#.." } },
  { 'R', { "##.", "#.#", "##.", "#.#", "#.#" } }, { 'S', { ".##", "#..", ".#.", "..#", "##." } },
  { 'T', { "###", ".#.", ".#.", ".#.", ".#." } }, { 'U', { "#.#", "#.#", "#.#", "#.#", "###" } },
  { 'V', { "#.#", "#.#", "#.#", "#.#", ".#." } }, { 'W', { "#...#", "#...#", "#.#.#", "##.##", "#...#" } },
  { 'Y', { "#.#", "#.#", ".#.", ".#.", ".#." } },
  { '*', { ".#.#.", "#####", "#####", ".###.", "..#.." } },          // сердечко
  { '-', { "...", "...", "###", "...", "..." } }, { '.', { ".", ".", ".", ".", "#" } },
  { '%', { "#.#", "..#", ".#.", "#..", "#.#" } },
};

static const char *const *ck_small(char c) {
  for (const CkGlyph &g : CK_SMALL) if (g.c == c) return g.r;
  return nullptr;                                     // пробел и неизвестные — пусто
}

// рисует рисунок из клеток size×size; подряд идущие клетки строки — одним прямоугольником
static void ck_cells(lv_draw_ctx_t *ctx, const char *const *rows, int n, int x, int y, int u, uint32_t col) {
  lv_draw_rect_dsc_t d;
  lv_draw_rect_dsc_init(&d);
  d.bg_color = lv_color_hex(col);
  for (int j = 0; j < n; j++)
    for (int i = 0; rows[j][i];) {
      if (rows[j][i] != '#') { i++; continue; }
      int k = i;
      while (rows[j][k] == '#') k++;
      lv_area_t a = { (lv_coord_t)(x + i * u), (lv_coord_t)(y + j * u), (lv_coord_t)(x + k * u - 1), (lv_coord_t)(y + (j + 1) * u - 1) };
      lv_draw_rect(ctx, &d, &a);
      i = k;
    }
}

static int ck_big_w(const char *s) {                // ширина строки часов в клетках
  int w = 0;
  for (; *s; s++) w += (*s == ':' ? 2 : 5) + (s[1] ? 1 : 0);
  return w;
}
static int ck_small_w(const char *s) {
  int w = 0;
  for (; *s; s++) {
    const char *const *g = ck_small(*s);
    w += (g ? (int)strlen(g[0]) : 2) + (s[1] ? 1 : 0);
  }
  return w;
}
static void ck_small_text(lv_draw_ctx_t *ctx, const char *s, int cx, int y, int u, uint32_t col) {
  int x = cx - ck_small_w(s) * u / 2;
  for (; *s; s++) {
    const char *const *g = ck_small(*s);
    if (g) ck_cells(ctx, g, 5, x, y, u, *s == '*' ? CK_HEART_COL : col);
    x += ((g ? (int)strlen(g[0]) : 2) + 1) * u;
  }
}

static void clock_draw_cb(lv_event_t *e) {
  lv_draw_ctx_t *ctx = lv_event_get_draw_ctx(e);
  lv_area_t o;
  lv_obj_get_coords(aodBox, &o);
  const int cx = o.x1 + 233;
  const int timeH = 7 * CK_TIME_U, dateH = 5 * CK_DATE_U, hintH = 5 * CK_HINT_U;
  const int gap1 = 24, gap2 = 26;
  int y = o.y1 + 233 - (timeH + gap1 + dateH + gap2 + hintH) / 2;
  // время: сначала тень (на клетку вниз-вправо), потом сами цифры
  for (int pass = 0; pass < 2; pass++) {
    const int sh = pass ? 0 : CK_TIME_U / 2;
    int x = cx - ck_big_w(clockTime) * CK_TIME_U / 2;
    for (const char *p = clockTime; *p; p++) {
      const int gi = *p == ':' ? 10 : *p - '0';
      ck_cells(ctx, CK_BIG[gi], 7, x + sh, y + sh, CK_TIME_U, pass ? CK_TIME_COL : CK_SHADOW_COL);
      x += ((*p == ':' ? 2 : 5) + 1) * CK_TIME_U;
    }
  }
  y += timeH + gap1;
  ck_small_text(ctx, clockDate, cx, y, CK_DATE_U, CK_DATE_COL);
  y += dateH + gap2;
  ck_small_text(ctx, WAKE_HOLD_MS > 0 ? (SHAKE_TO_WAKE ? "HOLD OR SHAKE TO WAKE" : "HOLD TO WAKE")
                                      : (SHAKE_TO_WAKE ? "TAP OR SHAKE TO WAKE" : "TAP TO WAKE"),
                cx, y, CK_HINT_U, CK_HINT_COL);
}

// ---- Настройки (свайп двумя пальцами сверху вниз по главному экрану) ----
// Тот же пиксельный стиль, что у часов: время (стрелки над и под часами/минутами), громкость
// (5 ступеней сердечками, − и +), кнопка "CHECK UPDATES" (на будущее — обновление по Wi-Fi), крестик.
// Рисует один объект на весь экран; кнопки — прозрачные зоны касания поверх. Перерисовка только по нажатию.
static int aodLastMin = -1;                         // минута, показанная на часах ожидания (-1 — перерисовать)
static lv_obj_t *setScr, *setDraw;
enum SetBtn { SB_H_UP, SB_M_UP, SB_H_DN, SB_M_DN, SB_VOL_DN, SB_VOL_UP, SB_UPDATE, SB_CLOSE, SB_COUNT };
static lv_obj_t *setBtn[SB_COUNT];
static const lv_area_t SET_ZONE[SB_COUNT] = {        // зоны касания (координаты экрана)
  { 110, 112, 222, 150 }, { 244, 112, 356, 150 },    // ▲ часы, ▲ минуты
  { 110, 226, 222, 260 }, { 244, 226, 356, 260 },    // ▼ часы, ▼ минуты
  {  83, 296, 135, 342 }, { 331, 296, 383, 342 },    // − и + громкости
  { 113, 360, 353, 402 },                            // CHECK UPDATES
  { 205, 410, 261, 450 },                            // крестик
};
#define SET_VOL_STEPS 5
static lv_timer_t *otaTimer = nullptr;               // следит за Wi-Fi-обновлением, пока оно включено
static bool otaAwake = false;                        // мы держим экран включённым ради обновления
#define SET_ACCENT 0xFF9EB5

static const char *const SET_ARROW_UP[] = { "..#..", ".###.", "#####", nullptr };
static const char *const SET_ARROW_DN[] = { "#####", ".###.", "..#..", nullptr };
static const char *const SET_MINUS[]    = { "#####", nullptr };
static const char *const SET_PLUS[]     = { "..#..", "..#..", "#####", "..#..", "..#..", nullptr };
static const char *const SET_CROSS[]    = { "#...#", ".#.#.", "..#..", ".#.#.", "#...#", nullptr };
static const char *const SET_HEART[]    = { ".#.#.", "#####", "#####", ".###.", "..#..", nullptr };
static const char *const SET_HEART_O[]  = { ".#.#.", "#.#.#", "#...#", ".#.#.", "..#..", nullptr };

static int pat_rows(const char *const *p) { int n = 0; while (p[n]) n++; return n; }
static void set_pat(lv_draw_ctx_t *ctx, const char *const *p, int cx, int cy, int u, uint32_t col) {
  const int w = (int)strlen(p[0]), h = pat_rows(p);
  ck_cells(ctx, p, h, cx - w * u / 2, cy - h * u / 2, u, col);
}
static void set_fill(lv_draw_ctx_t *ctx, int x1, int y1, int x2, int y2, uint32_t col) {
  lv_draw_rect_dsc_t d;
  lv_draw_rect_dsc_init(&d);
  d.bg_color = lv_color_hex(col);
  lv_area_t a = { (lv_coord_t)x1, (lv_coord_t)y1, (lv_coord_t)x2, (lv_coord_t)y2 };
  lv_draw_rect(ctx, &d, &a);
}
// пиксельная рамка со срезанными углами и тенью; нажатая — "вдавлена" (сдвинута на тень вниз)
static void set_frame(lv_draw_ctx_t *ctx, const lv_area_t &z, bool pressed, uint32_t col) {
  const int u = 3, sh = pressed ? u : 0;
  const int x1 = z.x1, x2 = z.x2, y1 = z.y1 + sh, y2 = z.y2 - u + sh;
  if (!pressed) {                                    // тень
    set_fill(ctx, x1 + u, y2 + 1, x2 - u, y2 + u, CK_SHADOW_COL);
  }
  set_fill(ctx, x1 + u, y1, x2 - u, y1 + u - 1, col);           // верх
  set_fill(ctx, x1 + u, y2 - u + 1, x2 - u, y2, col);           // низ
  set_fill(ctx, x1, y1 + u, x1 + u - 1, y2 - u, col);           // лево
  set_fill(ctx, x2 - u + 1, y1 + u, x2, y2 - u, col);           // право
}
static bool set_pressed(int b) { return setBtn[b] && lv_obj_has_state(setBtn[b], LV_STATE_PRESSED); }

static void settings_draw_cb(lv_event_t *e) {
  lv_draw_ctx_t *ctx = lv_event_get_draw_ctx(e);
  ck_small_text(ctx, "SETTINGS", 233, 58, 4, CK_DATE_COL);
  // время
  time_t t = hal_now();
  struct tm tmv;
  gmtime_r(&t, &tmv);
  char hm[8];
  snprintf(hm, sizeof hm, "%02d:%02d", tmv.tm_hour, tmv.tm_min);
  const int U = 9, ty = 154;                          // цифры 5×7 клеток по 9 точек: 234×63
  for (int pass = 0; pass < 2; pass++) {
    const int sh = pass ? 0 : 4;
    int x = 233 - ck_big_w(hm) * U / 2;
    for (const char *p = hm; *p; p++) {
      ck_cells(ctx, CK_BIG[*p == ':' ? 10 : *p - '0'], 7, x + sh, ty + sh, U, pass ? CK_TIME_COL : CK_SHADOW_COL);
      x += ((*p == ':' ? 2 : 5) + 1) * U;
    }
  }
  for (int b = SB_H_UP; b <= SB_M_DN; b++) {
    const lv_area_t &z = SET_ZONE[b];
    const int dy = set_pressed(b) ? 3 : 0;
    set_pat(ctx, b <= SB_M_UP ? SET_ARROW_UP : SET_ARROW_DN, (z.x1 + z.x2) / 2, (z.y1 + z.y2) / 2 + dy, 6,
            set_pressed(b) ? SET_ACCENT : CK_DATE_COL);
  }
  // громкость
  ck_small_text(ctx, "VOLUME", 233, 274, 3, CK_HINT_COL);
  const int lvl = (audio_volume() + 10) / 20;         // 0..5
  for (int b = SB_VOL_DN; b <= SB_VOL_UP; b++) {
    const lv_area_t &z = SET_ZONE[b];
    set_frame(ctx, z, set_pressed(b), CK_DATE_COL);
    set_pat(ctx, b == SB_VOL_DN ? SET_MINUS : SET_PLUS, (z.x1 + z.x2) / 2, (z.y1 + z.y2) / 2 - 1 + (set_pressed(b) ? 3 : 0), 4, CK_TIME_COL);
  }
  for (int i = 0; i < SET_VOL_STEPS; i++)
    set_pat(ctx, i < lvl ? SET_HEART : SET_HEART_O, 233 + (i - 2) * 34, 318, 5, i < lvl ? SET_ACCENT : CK_HINT_COL);
  // обновления
  {
    const lv_area_t &z = SET_ZONE[SB_UPDATE];
    const bool pr = set_pressed(SB_UPDATE);
    const OtaState st = ota_state();
    const bool accent = st != OTA_OFF && st != OTA_CONNECTING;
    set_frame(ctx, z, pr, accent ? SET_ACCENT : CK_DATE_COL);
    char txt[24] = "CHECK UPDATES";
    const int dots = (int)(millis() / 300) % 4;
    switch (st) {
      case OTA_NO_CONFIG:  strcpy(txt, "NO WI-FI SETUP"); break;
      case OTA_CONNECTING: snprintf(txt, sizeof txt, "WI-FI%.*s", dots, "..."); break;
      case OTA_NO_WIFI:    strcpy(txt, "WI-FI NOT FOUND"); break;
      case OTA_READY:      snprintf(txt, sizeof txt, "%s", ota_ip()); break;      // адрес — он же виден в Arduino IDE
      case OTA_FAILED:     strcpy(txt, "UPLOAD FAILED"); break;
      case OTA_UPDATING: {                                // полоска прогресса внутри кнопки
        const int w = (z.x2 - z.x1 - 12) * ota_progress() / 100;
        if (w > 0) set_fill(ctx, z.x1 + 6, z.y1 + 6, z.x1 + 6 + w, z.y2 - 9, 0x6A3048);
        snprintf(txt, sizeof txt, "UPDATING %d%%", ota_progress());
        break;
      }
      default: break;
    }
    ck_small_text(ctx, txt, 233, (z.y1 + z.y2) / 2 - 9 + (pr ? 3 : 0), 3, accent ? SET_ACCENT : CK_TIME_COL);
  }
  set_pat(ctx, SET_CROSS, 233, (SET_ZONE[SB_CLOSE].y1 + SET_ZONE[SB_CLOSE].y2) / 2 + (set_pressed(SB_CLOSE) ? 3 : 0), 5,
          set_pressed(SB_CLOSE) ? SET_ACCENT : CK_DATE_COL);
}

static void settings_change_time(int dh, int dm) {
  const uint32_t now = hal_now();
  time_t t = now;
  struct tm tmv;
  gmtime_r(&t, &tmv);
  const int h = (tmv.tm_hour + dh + 24) % 24, m = (tmv.tm_min + dm + 60) % 60;   // без переноса между часами и минутами
  const uint32_t day = now - (now % 86400);
  const uint32_t nt = day + h * 3600 + m * 60;      // секунды обнуляем — время "ровное"
  hal_set_time(nt);
  if (pet) pet->shiftTime((int32_t)(nt - now));     // питомец не "проживает" переведённые часы
  aodLastMin = -1;
}

// ---- Переход в настройки: тёмная пиксельная волна ----
// Открытие: волна стекает сверху и закрывает комнату, под ней сразу появляется экран настроек.
// Закрытие: под волной включается комната, и волна уходит вверх, открывая её.
// За кадр перерисовывается только полоска у края волны, поэтому плавно даже на 24 к/с
// (сдвиг целого экрана перерисовывал бы все 466×466 точек каждый кадр — отсюда были рывки).
#define CUR_FRAMES 10                                // кадров на переход при 24 к/с (~0.4 с)
#define CUR_FRAME_MS 42
static int   curY = -1;                              // средняя линия края волны (-1 — волны нет)
static float curPhase = 0;
static int   curFrame = 0;
static bool  curUp = false;                          // true — волна уходит вверх (закрытие)
static lv_timer_t *curTimer = nullptr;

static lv_obj_t *curObj = nullptr;                   // на каком экране сейчас идёт волна
static void (*curDone)() = nullptr;                  // что сделать, когда волна дошла до края

static void curtain_draw_cb(lv_event_t *e) {
  if (curY < 0 || lv_event_get_target(e) != curObj) return;
  lv_draw_ctx_t *ctx = lv_event_get_draw_ctx(e);
  lv_draw_rect_dsc_t d;
  lv_draw_rect_dsc_init(&d);
  d.bg_color = C_BG;
  if (curY - WAVE_A > 0) {
    lv_area_t a = { 0, 0, SCR_H - 1, (lv_coord_t)(curY - WAVE_A - 1) };
    lv_draw_rect(ctx, &d, &a);
  }
  for (int x = 0; x < SCR_H; x += WAVE_STEP) {       // край — столбики-ступеньки, как у волны пробуждения
    const float y = curY + WAVE_A * sinf((x / WAVE_LEN) * 2 * 3.14159f + curPhase);
    const int yy = ((int)y / WAVE_STEP) * WAVE_STEP;
    if (yy <= curY - WAVE_A) continue;
    lv_area_t c = { (lv_coord_t)x, (lv_coord_t)LV_MAX(0, curY - WAVE_A), (lv_coord_t)(x + WAVE_STEP - 1), (lv_coord_t)yy };
    lv_draw_rect(ctx, &d, &c);
  }
}

// Там, где волна закрывает всё, LVGL не рисует комнату под ней
static void curtain_cover_cb(lv_event_t *e) {
  const lv_area_t *a = lv_event_get_cover_area(e);
  lv_event_set_cover_res(e, (curY >= 0 && lv_event_get_target(e) == curObj && a->y2 < curY - WAVE_A) ? LV_COVER_RES_COVER
                                                                                                   : LV_COVER_RES_NOT_COVER);
}

static void curtain_set(int y) {
  const int lo = LV_MIN(y, curY), hi = LV_MAX(y, curY);
  curY = y;
  lv_area_t a = { 0, (lv_coord_t)LV_MAX(0, lo - WAVE_A - WAVE_STEP), SCR_H - 1, (lv_coord_t)LV_MIN(SCR_H - 1, hi + WAVE_A + WAVE_STEP) };
  if (a.y1 <= a.y2) lv_obj_invalidate_area(curObj, &a);
}

static void curtain_tick(lv_timer_t *) {
  curFrame++;
  curPhase += 0.9f;
  const float k = (1 - cosf(3.14159f * curFrame / CUR_FRAMES)) / 2;   // плавно разгоняется и тормозит
  const int full = SCR_H + 2 * WAVE_A;
  curtain_set(curUp ? (int)(full * (1 - k)) - WAVE_A : (int)(full * k) - WAVE_A);
  hal_no_sleep_for(200);
  if (curFrame < CUR_FRAMES) return;
  lv_timer_del(curTimer);
  curTimer = nullptr;
  curY = -1;                                         // волна уже за краем: прятать объект не нужно (это перерисовало бы весь экран)
  lv_obj_clear_flag(curObj, LV_OBJ_FLAG_CLICKABLE);
  void (*done)() = curDone;
  curDone = nullptr;
  if (done) done();                                  // например: экран закрыт — показать следующий
}

// Волна на объекте-занавесе obj (он лежит поверх всего на своём экране).
// up = false: стекает сверху и закрывает экран; up = true: экран сразу закрыт, волна уходит вверх.
static void curtain_start(lv_obj_t *obj, bool up, void (*done)()) {
  if (curTimer) return;
  curObj = obj;
  curDone = done;
  curUp = up;
  curFrame = 0;
  curY = up ? SCR_H + WAVE_A : -WAVE_A;
  lv_obj_add_flag(obj, LV_OBJ_FLAG_CLICKABLE);       // пока идёт — ловит касания, чтобы не нажать яйцо
  lv_obj_t *par = lv_obj_get_parent(obj);
  if ((uint32_t)lv_obj_get_index(obj) + 1 != lv_obj_get_child_cnt(par)) lv_obj_move_foreground(obj);   // на всякий случай
  if (up) lv_obj_invalidate(obj);                    // открытие экрана: он сразу целиком под волной
  curTimer = lv_timer_create(curtain_tick, CUR_FRAME_MS, NULL);
}

static lv_obj_t *make_curtain(lv_obj_t *scr) {
  lv_obj_t *c = lv_obj_create(scr);
  lv_obj_remove_style_all(c);
  lv_obj_set_size(c, SCR_H, SCR_H);
  lv_obj_clear_flag(c, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);   // пустой, пока волны нет
  lv_obj_add_event_cb(c, curtain_draw_cb, LV_EVENT_DRAW_MAIN, NULL);
  lv_obj_add_event_cb(c, curtain_cover_cb, LV_EVENT_COVER_CHECK, NULL);
  return c;
}

static void settings_show() {                        // комната закрыта волной — показываем настройки
  if (lv_scr_act() != mainScr) return;
  lv_obj_invalidate(setDraw);
  lv_scr_load(setScr);
}

// Пока Wi-Fi включён: экран не гаснет (иначе плата уснёт и не примет прошивку), кнопка показывает состояние.
// Началась загрузка из Arduino IDE — показываем настройки с полоской прогресса, где бы ни были.
static void ota_watch(lv_timer_t *) {
  static OtaState last = OTA_OFF;
  static int lastP = -1;
  const OtaState st = ota_state();
  if (st == OTA_UPDATING && lv_scr_act() != setScr) {
    if (curTimer) { lv_timer_del(curTimer); curTimer = nullptr; curY = -1; }
    lv_scr_load(setScr);
  }
  const bool busy = st == OTA_CONNECTING || st == OTA_READY || st == OTA_UPDATING || st == OTA_FAILED;
  if (busy != otaAwake) { otaAwake = busy; hal_set_keep_awake(busy); }
  if (st != last || st == OTA_CONNECTING || (st == OTA_UPDATING && ota_progress() != lastP))
    lv_obj_invalidate_area(setDraw, &SET_ZONE[SB_UPDATE]);
  last = st;
  lastP = ota_progress();
  if (st == OTA_OFF) { lv_timer_del(otaTimer); otaTimer = nullptr; }
}

static void settings_close() {
  if (lv_scr_act() != setScr || curTimer || ota_state() == OTA_UPDATING) return;
  curtain_start(curtain, true, nullptr);             // комната включается уже под волной (её почти не рисуем)
  lv_scr_load(mainScr);
}

static void settings_btn_cb(lv_event_t *e) {
  const int b = (int)(intptr_t)lv_event_get_user_data(e);
  const lv_event_code_t code = lv_event_get_code(e);
  if (code == LV_EVENT_PRESSED || code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
    lv_obj_invalidate(setDraw);                       // нажатая кнопка "вдавливается"
    return;
  }
  // CLICKED, а стрелки и громкость — ещё и повтор при удержании
  if (code != LV_EVENT_CLICKED && !(code == LV_EVENT_LONG_PRESSED_REPEAT && b <= SB_VOL_UP)) return;
  switch (b) {
    case SB_H_UP: settings_change_time(1, 0); break;
    case SB_H_DN: settings_change_time(-1, 0); break;
    case SB_M_UP: settings_change_time(0, 1); break;
    case SB_M_DN: settings_change_time(0, -1); break;
    case SB_VOL_DN:
    case SB_VOL_UP: {
      const int lvl = LV_CLAMP(0, (audio_volume() + 10) / 20 + (b == SB_VOL_UP ? 1 : -1), SET_VOL_STEPS);
      audio_set_volume(lvl * 20);
      audio_play(SFX_TAP);                            // сразу слышно, какая громкость
      break;
    }
    case SB_UPDATE:
      // Wi-Fi для обновления: включить; если уже включён — выключить
      if (ota_state() == OTA_CONNECTING || ota_state() == OTA_READY || ota_state() == OTA_FAILED) ota_stop();
      else if (ota_state() != OTA_UPDATING) ota_start();
      if (!otaTimer) otaTimer = lv_timer_create(ota_watch, 250, NULL);
      break;
    case SB_CLOSE: settings_close(); return;
  }
  haptics_play(HAP_TICK);
  lv_obj_invalidate(setDraw);
}

static void settings_gesture_cb(lv_event_t *) {
  if (lv_indev_get_gesture_dir(lv_indev_get_act()) == LV_DIR_TOP) settings_close();   // свайп вверх — закрыть
}

// свайп двумя пальцами сверху вниз на главном экране (ловит hal по двум точкам тача)
static void settings_open() {
  if (lv_scr_act() != mainScr || curTimer) return;
  if (popLayer && !lv_obj_has_flag(popLayer, LV_OBJ_FLAG_HIDDEN)) return;   // открыто окно состояния
  if (actions_open_now()) return;                                          // открыто окно действий
  haptics_play(HAP_TICK);
  curtain_start(curtain, false, settings_show);
}

static void settings_init() {
  setScr = lv_obj_create(NULL);
  lv_obj_set_style_bg_color(setScr, C_BG, 0);
  lv_obj_clear_flag(setScr, LV_OBJ_FLAG_SCROLLABLE);
  setDraw = lv_obj_create(setScr);
  lv_obj_remove_style_all(setDraw);
  lv_obj_set_size(setDraw, SCR_H, SCR_H);
  lv_obj_clear_flag(setDraw, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(setDraw, settings_draw_cb, LV_EVENT_DRAW_MAIN, NULL);
  for (int b = 0; b < SB_COUNT; b++) {
    const lv_area_t &z = SET_ZONE[b];
    lv_obj_t *o = lv_obj_create(setScr);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, z.x1, z.y1);
    lv_obj_set_size(o, z.x2 - z.x1 + 1, z.y2 - z.y1 + 1);
    lv_obj_add_event_cb(o, settings_btn_cb, LV_EVENT_ALL, (void *)(intptr_t)b);
    setBtn[b] = o;
  }
  lv_obj_add_event_cb(setScr, settings_gesture_cb, LV_EVENT_GESTURE, NULL);
  curtain = make_curtain(mainScr);                  // волна перехода — поверх всего на главном экране
  kitchen_init();
  hal_set_two_finger_swipe_cb(settings_open);
}

// ---- Кухня: локация еды (кнопка еды в окне действий) ----
// Фон art/bg/bg_kitchen.png, стол art/kitchen/kit_table.png поверх яйца — яйцо сидит "за столом"
// (tools/make_kitchen.py). На столе — еда, стрелками ◀ ▶ её листаем, нажатие на еду — покормить.
// Пока еда не нарисована, на столе пиксельные заглушки (рисует код). Переход — та же тёмная волна.
#define KIT_TABLE_X (45 * 3)                      // где стол (пиксели арта ×3), как в tools/make_kitchen.py
#define KIT_TABLE_Y (98 * 3)
#define KIT_EGG_TOP 149                           // верх картинки яйца: его низ прячется за столешницей
#define KIT_FOOD_Y  336                           // низ еды на столе
static lv_obj_t *kitScr = nullptr, *kitDraw, *kitEgg, *kitCurtain;
enum KitBtn { KB_PREV, KB_NEXT, KB_FOOD, KB_EAT, KB_BACK, KB_COUNT };
static lv_obj_t *kitBtn[KB_COUNT];
static const lv_area_t KIT_ZONE[KB_COUNT] = {     // кнопки 44×44 (22×22 пикселя арта ×2, как крестик окон)
  { 110, 304, 153, 347 },                         // ◀ у левого края стола
  { 313, 304, 356, 347 },                         // ▶ у правого
  { 190, 270, 276, 344 },                         // еда
  { 163, 22, 302, 69 },                           // EAT — накормить выбранным (вверху; 70×24 пикселя арта ×2)
  { 163, 76, 302, 123 },                          // CANCEL — назад в комнату (под EAT)
};
static int kitFood = 0;

// Заглушки еды: '#' — обводка, остальные буквы — цвета из палитры
struct KitDish { const char *const *rows; const char *keys; const uint32_t *cols; };
static const char *const KF_APPLE[] = { ".....#....", "....#gg...", "..##s#g#..", ".#rrrrrr#.", "#rwrrrrrr#", "#wrrrrrrr#",
                                        "#rrrrrrrr#", "#rrrrrrrr#", ".#rrrrrr#.", "..##..##..", nullptr };
static const char *const KF_COOKIE[] = { "...######...", ".##cccccc##.", "#ccdcccccdc#", "#cccccdcccc#", "#cdcccccccc#",
                                         "#cccccccdcc#", ".##ccdccc##.", "...######...", nullptr };
static const char *const KF_CAKE2[] = { "....#.....", "....y.....", "...#w#....", ".########.", "#pwpwpwpw#", "#wwwwwwww#",
                                        "#cccccccc#", "#wwwwwwww#", "#cccccccc#", ".########.", nullptr };
static const uint32_t KC_APPLE[] = { 0x3B3254, 0xE8505B, 0xFFF4F4, 0x7BC043, 0x8B5A2B };
static const uint32_t KC_COOKIE[] = { 0x3B3254, 0xE3A75A, 0x6B3F2A };
static const uint32_t KC_CAKE[] = { 0x3B3254, 0xFF9EB5, 0xFFFFFF, 0xF2C46B, 0xFFE08A };
static const KitDish KIT_DISHES[] = {
  { KF_APPLE, "#rwgs", KC_APPLE },
  { KF_COOKIE, "#cd", KC_COOKIE },
  { KF_CAKE2, "#pwcy", KC_CAKE },
};
#define KIT_DISH_N ((int)(sizeof(KIT_DISHES) / sizeof(KIT_DISHES[0])))
// Значки кнопок в стиле крестика окон (пиксели арта ×2, как у окон)
static const char *const KIT_ARROW_L[] = { "....###", "...###.", "..###..", ".###...", "###....", ".###...", "..###..", "...###.", "....###", nullptr };
static const char *const KIT_ARROW_R[] = { "###....", ".###...", "..###..", "...###.", "....###", "...###.", "..###..", ".###...", "###....", nullptr };
[[maybe_unused]] static const char *const KIT_CROSS[] = { "##......##", "###....###", ".###..###.", "..######..", "...####...", "..######..",
                                           ".###..###.", "###....###", "##......##", nullptr };
#define POPBTN_INK  0x3B3254                      // цвета крестика окон (art/ui/ui_popup_*.png)
#define POPBTN_FILL 0xFEF6ED
#define POPBTN_U    2                             // окна увеличены ×2 — кнопки тоже
#define POPBTN_TEXT_U 4                           // буквы 3×5 по 2 пикселя арта

// Кнопка как крестик на окнах: светлый квадрат со скруглёнными углами, тёмная обводка в 2 пикселя.
// Нажатая — сжимается на пиксель с каждой стороны (как кнопки окна действий).
static void popbtn_draw(lv_draw_ctx_t *ctx, const lv_area_t &z, const char *const *glyph, bool pressed,
                        const char *text = nullptr, uint32_t fill = POPBTN_FILL, uint32_t pressCol = SET_ACCENT) {
  const int u = POPBTN_U;
  const int sh = pressed ? 1 : 0;                 // сжатие, в пикселях арта
  const int W = (z.x2 - z.x1 + 1) / u - 2 * sh, H = (z.y2 - z.y1 + 1) / u - 2 * sh;
  const int x0 = z.x1 + sh * u, y0 = z.y1 + sh * u;
  static const int8_t INSET[] = { 4, 2, 1, 1 };   // скругление углов: отступ рядов сверху/снизу
  for (int j = 0; j < H; j++) {
    const int k = LV_MIN(j, H - 1 - j);
    const int in = k < 4 ? INSET[k] : 0;
    const int xa = x0 + in * u, xb = x0 + (W - in) * u - 1, y = y0 + j * u;
    if (k < 2) { set_fill(ctx, xa, y, xb, y + u - 1, POPBTN_INK); continue; }
    set_fill(ctx, xa, y, xa + 2 * u - 1, y + u - 1, POPBTN_INK);          // обводка слева
    set_fill(ctx, xb - 2 * u + 1, y, xb, y + u - 1, POPBTN_INK);          // справа
    set_fill(ctx, xa + 2 * u, y, xb - 2 * u, y + u - 1, fill);            // светлая середина
  }
  const uint32_t col = pressed ? pressCol : POPBTN_INK;
  if (text) ck_small_text(ctx, text, (z.x1 + z.x2 + 1) / 2, (z.y1 + z.y2 + 1) / 2 - 5 * POPBTN_TEXT_U / 2, POPBTN_TEXT_U, col);
  else set_pat(ctx, glyph, (z.x1 + z.x2 + 1) / 2, (z.y1 + z.y2 + 1) / 2, u, col);
}

// "Объёмная" кнопка с надписью: внизу тёмная ступенька-тень, сверху блик, снизу внутри полоса потемнее,
// слева значок. Нажатая — проваливается на 2 пикселя арта и теряет тень. Всё прямоугольниками по сетке ×2.
struct TagBtn { const char *const *icon; const char *text; uint32_t fill, shade, iconCol, pressCol; };
static const char *const ICON_FORK[] = { "#.#.#", "#.#.#", ".###.", "..#..", "..#..", nullptr };
static const char *const ICON_BACK[] = { "#...#", ".#.#.", "..#..", ".#.#.", "#...#", nullptr };
static const TagBtn TAG_EAT    = { ICON_FORK, "EAT",    0xFEF6ED, 0xF0D9BF, 0xE0864A, 0xE0864A };
static const TagBtn TAG_CANCEL = { ICON_BACK, "CANCEL", 0xF9C3CD, 0xE9A0B1, 0xC4506E, 0xC4506E };

static void tagbtn_draw(lv_draw_ctx_t *ctx, const lv_area_t &z, const TagBtn &t, bool pressed) {
  const int u = POPBTN_U, D = 2;                  // D — высота тени-ступеньки (пиксели арта)
  const int W = (z.x2 - z.x1 + 1) / u, H = (z.y2 - z.y1 + 1) / u - D;
  const int x0 = z.x1, y0 = z.y1 + (pressed ? D : 0) * u;
  static const int8_t INSET[] = { 3, 1, 1 };      // скругление углов
  auto inset = [&](int k) { return k < 3 ? INSET[k] : 0; };
  if (!pressed)                                   // тень: тот же силуэт, сдвинутый вниз
    for (int j = H - 3; j < H + D; j++) {
      const int k = LV_MIN(3, H + D - 1 - j);
      set_fill(ctx, x0 + inset(k) * u, z.y1 + j * u, x0 + (W - inset(k)) * u - 1, z.y1 + (j + 1) * u - 1, POPBTN_INK);
    }
  for (int j = 0; j < H; j++) {
    const int k = LV_MIN(j, H - 1 - j), in = inset(k);
    const int xa = x0 + in * u, xb = x0 + (W - in) * u - 1, y = y0 + j * u;
    if (k < 2) { set_fill(ctx, xa, y, xb, y + u - 1, POPBTN_INK); continue; }
    set_fill(ctx, xa, y, xa + 2 * u - 1, y + u - 1, POPBTN_INK);
    set_fill(ctx, xb - 2 * u + 1, y, xb, y + u - 1, POPBTN_INK);
    uint32_t c = t.fill;
    if (j == 2) c = 0xFFFFFF;                     // блик сверху
    else if (j >= H - 4) c = t.shade;             // низ потемнее
    set_fill(ctx, xa + 2 * u, y, xb - 2 * u, y + u - 1, c);
  }
  set_fill(ctx, x0 + 3 * u, y0 + 3 * u, x0 + 4 * u - 1, y0 + 4 * u - 1, 0xFFFFFF);   // искорка в углу
  // значок + надпись по центру (клетка букв = 2 пикселя арта)
  const int cu = POPBTN_TEXT_U, tw = ck_small_w(t.text), total = 5 + 2 + tw;
  const int cx = (z.x1 + z.x2 + 1) / 2, cy = y0 + (H - 1) * u / 2;
  const int lx = cx - total * cu / 2, ty = cy - 5 * cu / 2;
  ck_cells(ctx, t.icon, 5, lx, ty, cu, t.iconCol);
  ck_small_text(ctx, t.text, lx + 7 * cu + tw * cu / 2, ty, cu, pressed ? t.pressCol : POPBTN_INK);
}

// рисунок из нескольких цветов: для каждой буквы — свой проход (подряд идущие клетки — одним прямоугольником)
static void kit_stamp(lv_draw_ctx_t *ctx, const KitDish &dsh, int cx, int bottom, int u) {
  const int h = pat_rows(dsh.rows), w = (int)strlen(dsh.rows[0]);
  const int x0 = cx - w * u / 2, y0 = bottom - h * u;
  lv_draw_rect_dsc_t d;
  lv_draw_rect_dsc_init(&d);
  for (int k = 0; dsh.keys[k]; k++) {
    d.bg_color = lv_color_hex(dsh.cols[k]);
    for (int j = 0; j < h; j++)
      for (int i = 0; dsh.rows[j][i];) {
        if (dsh.rows[j][i] != dsh.keys[k]) { i++; continue; }
        int e = i;
        while (dsh.rows[j][e] == dsh.keys[k]) e++;
        lv_area_t a = { (lv_coord_t)(x0 + i * u), (lv_coord_t)(y0 + j * u), (lv_coord_t)(x0 + e * u - 1), (lv_coord_t)(y0 + (j + 1) * u - 1) };
        lv_draw_rect(ctx, &d, &a);
        i = e;
      }
  }
}

static bool kit_pressed(int b) { return kitBtn[b] && lv_obj_has_state(kitBtn[b], LV_STATE_PRESSED); }

static void kit_draw_cb(lv_event_t *e) {
  lv_draw_ctx_t *ctx = lv_event_get_draw_ctx(e);
  // еда (нажатая — чуть "вдавливается")
  kit_stamp(ctx, KIT_DISHES[kitFood], 233, KIT_FOOD_Y + (kit_pressed(KB_FOOD) ? 3 : 0), kit_pressed(KB_FOOD) ? 4 : 5);
  // стрелки
  popbtn_draw(ctx, KIT_ZONE[KB_PREV], KIT_ARROW_L, kit_pressed(KB_PREV));
  popbtn_draw(ctx, KIT_ZONE[KB_NEXT], KIT_ARROW_R, kit_pressed(KB_NEXT));
  // вверху: EAT и CANCEL (вместо крестика)
  tagbtn_draw(ctx, KIT_ZONE[KB_EAT], TAG_EAT, kit_pressed(KB_EAT));
  tagbtn_draw(ctx, KIT_ZONE[KB_BACK], TAG_CANCEL, kit_pressed(KB_BACK));
}

static void kit_anim_ty(void *o, int32_t v) { lv_obj_set_style_translate_y((lv_obj_t *)o, v, 0); }
static void kit_anim_tx(void *o, int32_t v) { lv_obj_set_style_translate_x((lv_obj_t *)o, v, 0); }

static void kit_egg_react(bool ok) {
  lv_anim_t a;
  lv_anim_init(&a);
  lv_anim_set_var(&a, kitEgg);
  if (ok) {                                       // ням — подпрыгнул (шаг 3 точки = 1 пиксель арта)
    lv_anim_set_exec_cb(&a, kit_anim_ty);
    lv_anim_set_values(&a, 0, -24);
    lv_anim_set_time(&a, 160);
    lv_anim_set_playback_time(&a, 200);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
  } else {                                        // не хочет — помотал "головой"
    lv_anim_set_exec_cb(&a, kit_anim_tx);
    lv_anim_set_values(&a, -9, 9);
    lv_anim_set_time(&a, 70);
    lv_anim_set_playback_time(&a, 70);
    lv_anim_set_repeat_count(&a, 2);
  }
  lv_anim_set_ready_cb(&a, [](lv_anim_t *an) {
    lv_obj_set_style_translate_x((lv_obj_t *)an->var, 0, 0);
    lv_obj_set_style_translate_y((lv_obj_t *)an->var, 0, 0);
  });
  lv_anim_start(&a);
}

static void kitchen_back();

static void kit_btn_cb(lv_event_t *e) {
  const int b = (int)(intptr_t)lv_event_get_user_data(e);
  const lv_event_code_t code = lv_event_get_code(e);
  if (code == LV_EVENT_PRESSED || code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
    if (code == LV_EVENT_PRESSED) haptics_play(HAP_TICK);
    lv_obj_invalidate_area(kitDraw, &KIT_ZONE[b]);
    if (b == KB_FOOD) {                           // еда "вдавливается" чуть шире своей зоны
      lv_area_t a = KIT_ZONE[b];
      lv_area_increase(&a, 12, 12);
      lv_obj_invalidate_area(kitDraw, &a);
    }
    return;
  }
  if (code != LV_EVENT_CLICKED || curTimer) return;
  switch (b) {
    case KB_PREV: kitFood = (kitFood + KIT_DISH_N - 1) % KIT_DISH_N; break;
    case KB_NEXT: kitFood = (kitFood + 1) % KIT_DISH_N; break;
    case KB_FOOD:
    case KB_EAT: {
      const PetResult r = pet->feed();
      if (r == RES_OK) { audio_play(SFX_EAT); haptics_play(HAP_EAT); }
      else { audio_play(SFX_NO); haptics_play(HAP_NO); }
      kit_egg_react(r == RES_OK);
      curMood = -1;
      ui_update(hal_now());
      return;
    }
    case KB_BACK: kitchen_back(); return;
  }
  lv_area_t a = { 170, 250, 296, 350 };           // еда
  lv_obj_invalidate_area(kitDraw, &a);
}

static void kitchen_shown() {                     // комната закрыта волной — включаем кухню, волна уходит вверх
  actions_close_now();
  lv_scr_load(kitScr);
  curtain_start(kitCurtain, true, nullptr);
}
static void room_shown() {
  lv_scr_load(mainScr);
  curtain_start(curtain, true, nullptr);
}

static void kitchen_open() {
  if (!kitScr || curTimer || lv_scr_act() != mainScr) return;
  curtain_start(curtain, false, kitchen_shown);
}
static void kitchen_back() {
  if (curTimer || lv_scr_act() != kitScr) return;
  curtain_start(kitCurtain, false, room_shown);
}

static void kitchen_init() {
#if defined(HAVE_SPR_BG_KITCHEN) && defined(HAVE_SPR_KIT_TABLE)
  kitScr = lv_obj_create(NULL);
  lv_obj_set_style_bg_color(kitScr, C_BG, 0);
  lv_obj_clear_flag(kitScr, LV_OBJ_FLAG_SCROLLABLE);
  const lv_img_dsc_t *bg = expand_bg(spr_bg_kitchen);
  if (bg) {
    lv_obj_t *img = lv_img_create(kitScr);
    lv_img_set_src(img, bg);
    lv_obj_set_pos(img, (SCR_H - (int)bg->header.w) / 2, (SCR_H - (int)bg->header.h) / 2);
    lv_obj_clear_flag(img, LV_OBJ_FLAG_CLICKABLE);
  }
  kitchen_fx_init(kitScr);                        // снег в окне, гирлянда, духовка
  kitEgg = lv_img_create(kitScr);                 // яйцо — между фоном и столом
  lv_img_set_src(kitEgg, &spr_egg_idle_0);
  lv_obj_set_pos(kitEgg, (SCR_H - (int)spr_egg_idle_0.header.w) / 2, KIT_EGG_TOP);
  lv_obj_clear_flag(kitEgg, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_t *table = lv_img_create(kitScr);
  lv_img_set_src(table, &spr_kit_table);
  lv_obj_set_pos(table, KIT_TABLE_X, KIT_TABLE_Y);
  lv_obj_clear_flag(table, LV_OBJ_FLAG_CLICKABLE);
  kitDraw = lv_obj_create(kitScr);                // еда, стрелки, точки, крестик
  lv_obj_remove_style_all(kitDraw);
  lv_obj_set_size(kitDraw, SCR_H, SCR_H);
  lv_obj_clear_flag(kitDraw, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(kitDraw, kit_draw_cb, LV_EVENT_DRAW_MAIN, NULL);
  for (int b = 0; b < KB_COUNT; b++) {
    const lv_area_t &z = KIT_ZONE[b];
    lv_obj_t *o = lv_obj_create(kitScr);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, z.x1, z.y1);
    lv_obj_set_size(o, z.x2 - z.x1 + 1, z.y2 - z.y1 + 1);
    lv_obj_add_event_cb(o, kit_btn_cb, LV_EVENT_ALL, (void *)(intptr_t)b);
    kitBtn[b] = o;
  }
  kitCurtain = make_curtain(kitScr);              // последним — поверх всего
#endif
}

static void aod_update(uint32_t now) {
  static const char *WD[] = { "SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT" };
  static const char *MO[] = { "JAN", "FEB", "MAR", "APR", "MAY", "JUN", "JUL", "AUG", "SEP", "OCT", "NOV", "DEC" };
  time_t t = now;
  struct tm tmv;
  gmtime_r(&t, &tmv);
  if (tmv.tm_min == aodLastMin) return;
  aodLastMin = tmv.tm_min;
  snprintf(clockTime, sizeof clockTime, "%02d:%02d", tmv.tm_hour, tmv.tm_min);
  snprintf(clockDate, sizeof clockDate, "%s * %d %s", WD[tmv.tm_wday], tmv.tm_mday, MO[tmv.tm_mon]);   // * — сердечко
  // Каждую минуту чуть сдвигаем часы, чтобы AMOLED не "выгорал" от неподвижной картинки
  lv_obj_set_pos(aodBox, (int)random(-14, 15), (int)random(-14, 15));
  lv_obj_invalidate(aodBox);
  lv_obj_set_pos(sleepBox, (int)random(-12, 13), (int)random(-12, 13));   // и сцену сна
}

void ui_set_aod(bool on) {
  if (on == aodOn) return;
  aodOn = on;
  if (on) {
    aod_update(hal_now());
    aod_mode(hal_usb_power());                 // на зарядке — спит, иначе часы
    lv_scr_load(aodScr);
  } else {
    aod_mode(false);
    holding = false;
    haptics_stop();
    lv_scr_load(mainScr);
    haptics_play(HAP_WAKE);
    if (fillTop < SCR_H) {                     // разбудили удержанием: белое открывается "глазом" или рассыпается
      hal_set_brightness(SCREEN_BRIGHTNESS);
#if WAKE_REVEAL == 1
      iris_start();
#else
      dissolve_start();
#endif
    } else {
      brightness_to(0, SCREEN_BRIGHTNESS, 450);  // разбудили кнопкой: проявление из темноты
    }
  }
}

static void battery_update() {
#if SHOW_BATTERY
  const int pct = hal_battery_percent();
  const bool usb = hal_usb_power(), charging = hal_is_charging();
  const char *icon = pct < 0   ? LV_SYMBOL_BATTERY_EMPTY
                   : pct >= 85 ? LV_SYMBOL_BATTERY_FULL
                   : pct >= 60 ? LV_SYMBOL_BATTERY_3
                   : pct >= 35 ? LV_SYMBOL_BATTERY_2
                   : pct >= 10 ? LV_SYMBOL_BATTERY_1 : LV_SYMBOL_BATTERY_EMPTY;
  const char *state = charging ? " " LV_SYMBOL_CHARGE " charging" : (usb ? " " LV_SYMBOL_USB " full" : "");
  if (pct < 0 && !usb) lv_label_set_text_fmt(lblBattery, "%s ?%%", icon);   // работаем от батареи, но заряд не прочитался
  else if (pct < 0) lv_label_set_text_fmt(lblBattery, "%s no battery " LV_SYMBOL_USB, icon);
  else         lv_label_set_text_fmt(lblBattery, "%s %d%%%s", icon, pct, state);
  lv_obj_set_style_text_color(lblBattery, charging ? lv_color_hex(0x9BE564)
                                         : pct >= 0 && pct < 15 ? lv_color_hex(0xFF6B6B)
                                         : lv_color_hex(0xD0D0DA), 0);
#endif
}

void ui_update(uint32_t now) {
  battery_update();
  const PetState &s = pet->state();
  popup_update(s.satiety, s.fun);
  if (barsObj) {
    bars_update(s.satiety, s.fun, s.hygiene);
  } else if (arcSatiety) {
    lv_arc_set_value(arcSatiety, (int)s.satiety);
    lv_arc_set_value(arcFun,     (int)s.fun);
    lv_arc_set_value(arcHygiene, (int)s.hygiene);
  }

  if (aodOn) {
    aod_update(now);
    static bool lastUsb = false;
    const bool usb = hal_usb_power();
    if (sleepMode && !usb) aod_mode(false);              // сняли с зарядки — часы
    if (!sleepMode && usb && !lastUsb) aod_mode(true);   // поставили на зарядку — сон
    lastUsb = usb;
  }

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
