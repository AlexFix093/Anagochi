// Интерфейс на LVGL 8.4 для круглого экрана 466x466.
// Питомец пока нарисован примитивами LVGL (заглушка) — на этапе графики заменим на спрайты.
#include "ui.h"
#include "hal.h"
#include "config.h"
#include "audio.h"
#include <Arduino.h>
#include <lvgl.h>
#include <time.h>
#include "src/sprites/sprites.h"

static Pet *pet;

#define C_BG       lv_color_hex(0x000000)
#define C_SATIETY  lv_color_hex(0xFFB347)
#define C_FUN      lv_color_hex(0xFF6FA8)
#define C_HYGIENE  lv_color_hex(0x5BC0EB)
#define C_ENERGY   lv_color_hex(0x9BE564)
#define C_EYE      lv_color_hex(0x1E1E2A)

#define PET_Y      (-30)     // центр питомца чуть выше центра экрана

static lv_obj_t *arcSatiety, *arcFun, *arcHygiene, *arcEnergy;
static lv_obj_t *lblClock, *lblInfo, *lblBubble, *lblZzz;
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

// ---------------- Дыхание яйца ----------------
// Второй кадр ("вдох") собирается из спрайта при запуске: дублируем два столбика
// пикселей по бокам от лапки (+2 пикселя арта в ширину) и убираем одну строку
// внизу (-1 в высоту, низ остаётся на месте). Пиксели остаются ровными квадратами.
#define SPR_SCALE 3                       // во сколько раз увеличены спрайты (tools/png2lvgl.py)
#define SPR_BPP   3                       // LV_IMG_CF_TRUE_COLOR_ALPHA при 16 битах: 2 байта цвета + альфа

static lv_img_dsc_t eggInhale;            // кадр "вдох"
static bool breathIn = false;

static void build_inhale_frame(const lv_img_dsc_t *src, lv_img_dsc_t *dst) {
  const int S = SPR_SCALE;
  const int W = src->header.w, H = src->header.h;
  const int OW = W + 2 * S;
  const int p1 = (W / 3) / S * S;        // где вставить столбики (в пикселях экрана)
  const int p2 = (2 * W / 3) / S * S;
  const int q  = (H * 78 / 100) / S * S; // какую строку убрать (белая часть под лапкой)

  size_t size = (size_t)OW * H * SPR_BPP;
#ifdef ARDUINO
  uint8_t *out = (uint8_t *)ps_malloc(size);   // кадр живёт в PSRAM
#else
  uint8_t *out = (uint8_t *)malloc(size);
#endif
  if (!out) { *dst = *src; return; }

  for (int oy = 0; oy < H; oy++) {
    uint8_t *o = out + (size_t)oy * OW * SPR_BPP;
    if (oy < S) { memset(o, 0, (size_t)OW * SPR_BPP); continue; }   // сверху пустая строка
    int sy = (oy < q + S) ? oy - S : oy;
    const uint8_t *row = src->data + (size_t)sy * W * SPR_BPP;
    for (int ox = 0; ox < OW; ox++) {
      int sx = ox;
      if (ox >= p1) sx -= S;               // повтор столбика слева от p1
      if (ox >= p2 + S) sx -= S;           // повтор столбика слева от p2
      memcpy(o + ox * SPR_BPP, row + sx * SPR_BPP, SPR_BPP);
    }
  }
  *dst = *src;
  dst->header.w = OW;
  dst->data = out;
  dst->data_size = size;
}

static void breath_cb(lv_timer_t *t) {
  if (curStage != STAGE_EGG) return;
  breathIn = !breathIn;
  lv_img_set_src(eggImg, breathIn ? &eggInhale : &spr_egg_idle_0);
  // Во сне дышит медленнее. Вдох короче выдоха.
  bool sleeping = pet->state().sleeping;
  lv_timer_set_period(t, breathIn ? (sleeping ? 1600 : 1000) : (sleeping ? 2600 : 1600));
}

// ---------------- Внешний вид ----------------
static void apply_stage(PetStage st) {
  static const int sizes[]          = { 130, 110, 135, 160, 180 };
  static const uint32_t colors[]    = { 0xFFF3D6, 0xFFD1DC, 0xFFC1D9, 0xE8B4FF, 0xC9A7FF };
  int sz = sizes[st];
  bool egg = (st == STAGE_EGG);

  if (egg) {
    // Яйцо — нарисованный спрайт: тело становится прозрачной "рамкой" под картинку
    lv_obj_set_size(body, eggInhale.header.w, spr_egg_idle_0.header.h);   // с запасом под "вдох"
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
  if (pet->stage(now) == STAGE_EGG) { say("Still an egg..."); audio_play(SFX_NO); return; }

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
  if (pet->stage(now) == STAGE_EGG) {
    static char buf[40];
    uint32_t left = (pet->state().bornAt + STAGE_EGG_S - now + 59) / 60;
    snprintf(buf, sizeof(buf), "*crack*  %lu min", (unsigned long)left);
    say(buf);
    audio_play(SFX_TAP);
    jump();
    return;
  }
  if (pet->pat() == RES_SLEEPING) { say("Zzz..."); return; }
  jump();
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

static lv_obj_t *make_button(int x, int y, const char *text, lv_color_t c, Action act) {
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
  lv_obj_t *l = lv_label_create(b);
  lv_label_set_text(l, text);
  lv_obj_set_style_text_color(l, lv_color_white(), 0);
  lv_obj_set_style_text_font(l, &lv_font_montserrat_14, 0);
  lv_obj_center(l);
  return b;
}

// Долгое нажатие на часы — включить/выключить звук (при включении играет тест-гамма)
static void clock_long_cb(lv_event_t *) {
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
  lv_obj_set_style_bg_color(scr, C_BG, 0);
  lv_obj_clear_flag(scr, LV_OBJ_FLAG_SCROLLABLE);

  // Шкалы по верхнему краю: сытость, радость, чистота, энергия
  arcSatiety = make_stat_arc(192, 226, C_SATIETY);
  arcFun     = make_stat_arc(232, 266, C_FUN);
  arcHygiene = make_stat_arc(274, 308, C_HYGIENE);
  arcEnergy  = make_stat_arc(314, 348, C_ENERGY);

  lblClock = lv_label_create(scr);
  lv_obj_set_style_text_font(lblClock, &lv_font_montserrat_28, 0);
  lv_obj_set_style_text_color(lblClock, lv_color_white(), 0);
  lv_obj_align(lblClock, LV_ALIGN_TOP_MID, 0, 30);
  lv_obj_add_flag(lblClock, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_ext_click_area(lblClock, 20);
  lv_obj_add_event_cb(lblClock, clock_long_cb, LV_EVENT_LONG_PRESSED, NULL);

  lblInfo = lv_label_create(scr);
  lv_obj_set_style_text_font(lblInfo, &lv_font_montserrat_14, 0);
  lv_obj_set_style_text_color(lblInfo, lv_color_hex(0x9A9AB0), 0);
  lv_obj_align(lblInfo, LV_ALIGN_TOP_MID, 0, 64);

  // Питомец
  body = make_circle(scr, 130, 120, lv_color_hex(0xFFD1DC));
  lv_obj_add_flag(body, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_ext_click_area(body, 20);
  lv_obj_add_event_cb(body, pet_tap_cb, LV_EVENT_CLICKED, NULL);

  eggImg = lv_img_create(body);
  lv_img_set_src(eggImg, &spr_egg_idle_0);
  lv_obj_align(eggImg, LV_ALIGN_BOTTOM_MID, 0, 0);
  lv_obj_add_flag(eggImg, LV_OBJ_FLAG_HIDDEN);
  build_inhale_frame(&spr_egg_idle_0, &eggInhale);
  lv_timer_create(breath_cb, 1600, NULL);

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
  make_button(-120, 120, "EAT",  C_SATIETY, A_FEED);
  make_button( -44, 162, "PLAY", C_FUN,     A_PLAY);
  make_button(  44, 162, "WASH", C_HYGIENE, A_CLEAN);
  make_button( 120, 120, "ZZZ",  C_ENERGY,  A_SLEEP);

  lv_timer_create(blink_cb, 3000, NULL);
  start_idle_bounce();
  ui_update(hal_now());
}

void ui_update(uint32_t now) {
  const PetState &s = pet->state();
  lv_arc_set_value(arcSatiety, (int)s.satiety);
  lv_arc_set_value(arcFun,     (int)s.fun);
  lv_arc_set_value(arcHygiene, (int)s.hygiene);
  lv_arc_set_value(arcEnergy,  (int)s.energy);

  time_t t = now;
  struct tm tmv;
  gmtime_r(&t, &tmv);
  lv_label_set_text_fmt(lblClock, "%02d:%02d", tmv.tm_hour, tmv.tm_min);

  int bat = hal_battery_percent();
  char batStr[24] = "";
  if (bat >= 0) snprintf(batStr, sizeof(batStr), "  %s %d%%", hal_is_charging() ? LV_SYMBOL_CHARGE : LV_SYMBOL_BATTERY_FULL, bat);
  lv_label_set_text_fmt(lblInfo, "%s  day %lu%s%s", PET_NAME, (unsigned long)pet->ageDays(now) + 1, batStr,
                        audio_enabled() ? "" : "  " LV_SYMBOL_MUTE);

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
