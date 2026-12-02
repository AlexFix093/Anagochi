// Мини-игра "Прогулка".
// Шаг = пик ускорения: сглаженная сила |a| поднимается выше своего среднего на STEP_THRESHOLD_G,
// и с прошлого шага прошло не меньше STEP_MIN_MS (быстрее человек не шагает).
#include "game_steps.h"
#include "hal.h"
#include "ui.h"
#include "audio.h"
#include "haptics.h"
#include "config.h"
#include <Arduino.h>
#include <lvgl.h>
#include <math.h>

static Pet *pet = nullptr;
static bool active = false;
static int  steps = 0;
static bool won = false;

static lv_obj_t *scr, *prevScr, *arc, *lblCount, *lblGoal, *lblTitle, *btn, *btnLabel;

// ---- детектор шагов ----
static float lp = 1.0f, avg = 1.0f;
static bool  above = false;
static uint32_t lastStep = 0, lastRead = 0;

static void refresh() {
  lv_label_set_text_fmt(lblCount, "%d", steps);
  lv_arc_set_value(arc, steps > STEPS_GOAL ? STEPS_GOAL : steps);
}

static void add_steps(int n) {
  if (!active || won) return;
  int before = steps;
  steps += n;
  if (steps >= STEPS_GOAL) {
    steps = STEPS_GOAL;
    won = true;
    pet->play();                                   // радость за прогулку
    pet->debugAdd(1, 25);                          // и ещё бонус
    lv_label_set_text(lblTitle, "Goal! Thank you!");
    lv_obj_set_style_arc_color(arc, lv_color_hex(0x9BE564), LV_PART_INDICATOR);
    lv_label_set_text(btnLabel, LV_SYMBOL_OK " Done");
    audio_play(SFX_LOVE);
    haptics_play(HAP_LOVE);
  } else if (before / 50 != steps / 50) {          // каждые 50 шагов — маленькое "ура"
    audio_play(SFX_TAP);
    haptics_play(HAP_TICK);
  }
  refresh();
}

static void close_cb(lv_event_t *) {
  active = false;
  hal_set_keep_awake(false);
  lv_scr_load(prevScr);
  lv_obj_del_async(scr);
  ui_update(hal_now());
}

void steps_game_start(Pet *p) {
  pet = p;
  steps = 0;
  won = false;
  lp = avg = 1.0f;
  above = false;
  lastStep = 0;

  prevScr = lv_scr_act();
  scr = lv_obj_create(NULL);
  lv_obj_set_style_bg_color(scr, lv_color_hex(0x16161E), 0);
  lv_obj_clear_flag(scr, LV_OBJ_FLAG_SCROLLABLE);

  arc = lv_arc_create(scr);                        // кольцо прогресса по краю экрана
  lv_obj_set_size(arc, 440, 440);
  lv_obj_center(arc);
  lv_arc_set_rotation(arc, 270);
  lv_arc_set_bg_angles(arc, 0, 360);
  lv_arc_set_range(arc, 0, STEPS_GOAL);
  lv_arc_set_value(arc, 0);
  lv_obj_remove_style(arc, NULL, LV_PART_KNOB);
  lv_obj_clear_flag(arc, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_style_arc_width(arc, 16, LV_PART_MAIN);
  lv_obj_set_style_arc_width(arc, 16, LV_PART_INDICATOR);
  lv_obj_set_style_arc_color(arc, lv_color_hex(0x2E2E3A), LV_PART_MAIN);
  lv_obj_set_style_arc_color(arc, lv_color_hex(0xFF6FA8), LV_PART_INDICATOR);

  lblTitle = lv_label_create(scr);
  lv_label_set_text(lblTitle, "Walk with me!");
  lv_obj_set_style_text_font(lblTitle, &lv_font_montserrat_20, 0);
  lv_obj_set_style_text_color(lblTitle, lv_color_hex(0xD0D0DA), 0);
  lv_obj_align(lblTitle, LV_ALIGN_CENTER, 0, -95);

  lblCount = lv_label_create(scr);
  lv_obj_set_style_text_font(lblCount, &lv_font_montserrat_48, 0);
  lv_obj_set_style_text_color(lblCount, lv_color_white(), 0);
  lv_obj_align(lblCount, LV_ALIGN_CENTER, 0, -20);

  lblGoal = lv_label_create(scr);
  lv_label_set_text_fmt(lblGoal, "of %d steps", STEPS_GOAL);
  lv_obj_set_style_text_font(lblGoal, &lv_font_montserrat_20, 0);
  lv_obj_set_style_text_color(lblGoal, lv_color_hex(0x9A9AB0), 0);
  lv_obj_align(lblGoal, LV_ALIGN_CENTER, 0, 30);

  btn = lv_btn_create(scr);
  lv_obj_set_size(btn, 140, 56);
  lv_obj_align(btn, LV_ALIGN_CENTER, 0, 120);
  lv_obj_set_style_radius(btn, 28, 0);
  lv_obj_set_style_bg_color(btn, lv_color_hex(0x3A3A48), 0);
  lv_obj_set_style_shadow_width(btn, 0, 0);
  lv_obj_add_event_cb(btn, close_cb, LV_EVENT_CLICKED, NULL);
  btnLabel = lv_label_create(btn);
  lv_label_set_text(btnLabel, LV_SYMBOL_CLOSE " Stop");
  lv_obj_set_style_text_font(btnLabel, &lv_font_montserrat_20, 0);
  lv_obj_center(btnLabel);

  refresh();
  lv_scr_load(scr);
  active = true;
  hal_set_keep_awake(true);                        // пока гуляем — экран не засыпает
}

bool steps_game_active() { return active; }

void steps_game_debug_add(int n) { add_steps(n); }

void steps_game_loop() {
  if (!active || won) return;
  const uint32_t now = millis();
  if (now - lastRead < 20) return;                 // ~50 раз в секунду
  lastRead = now;
  float x, y, z;
  if (!hal_accel(&x, &y, &z)) return;
  const float m = sqrtf(x * x + y * y + z * z);
  lp  = lp * 0.75f + m * 0.25f;                    // убираем дрожание
  avg = avg * 0.98f + lp * 0.02f;                  // медленное среднее (~1 g)
  const bool up = lp > avg + STEP_THRESHOLD_G;
  if (up && !above && now - lastStep >= STEP_MIN_MS) {
    lastStep = now;
#if STEP_LOG && defined(ARDUINO)
    Serial.printf("[steps] %d  (peak %.2f g over %.2f)\n", steps + 1, lp - avg, (float)STEP_THRESHOLD_G);
#endif
    add_steps(1);
  }
  if (lp < avg + STEP_THRESHOLD_G * 0.4f) above = false;   // гистерезис: ждём, пока спадёт
  else if (up) above = true;
}
