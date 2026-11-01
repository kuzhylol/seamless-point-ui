#include "ui.h"

#include <string.h>

#include "airplay.h"

#if LV_FONT_MONTSERRAT_24
#define SP_FONT_TITLE (&lv_font_montserrat_24)
#else
#define SP_FONT_TITLE LV_FONT_DEFAULT
#endif

#define SP_RING_SIZE 220
#define SP_RING_WIDTH 10
#define SP_COLOR_TRACK 0x202830
#define SP_COLOR_TEXT_DIM 0xA0A0A0
// Button stays inside the ring's inner circle (r = 100)
#define SP_BTN_W 120
#define SP_BTN_H 40
#define SP_BTN_Y 40
#define SP_AIRPLAY_POLL_MS 500

static lv_obj_t *arc;
static lv_obj_t *value_lbl;
static lv_obj_t *airplay_btn;
static lv_obj_t *airplay_lbl;
static lv_timer_t *airplay_timer;

static void arc_anim_cb(void *obj, int32_t v)
{
    lv_arc_set_value(obj, v);
    lv_label_set_text_fmt(value_lbl, "%d%%", (int)v);
}

static void airplay_refresh(void)
{
    bool v1 = !strcmp(airplay_get(), "v1");
    lv_palette_t p = v1 ? LV_PALETTE_ORANGE : LV_PALETTE_CYAN;

    if (airplay_busy()) {
        lv_label_set_text(airplay_lbl, "Switching...");
        lv_obj_add_state(airplay_btn, LV_STATE_DISABLED);
        return;
    }
    lv_label_set_text(airplay_lbl, v1 ? "AirPlay 1" : "AirPlay 2");
    lv_obj_remove_state(airplay_btn, LV_STATE_DISABLED);
    lv_obj_set_style_bg_color(airplay_btn, lv_palette_darken(p, 2), 0);
    lv_obj_set_style_arc_color(arc, lv_palette_main(p), LV_PART_INDICATOR);
}

static void airplay_timer_cb(lv_timer_t *t)
{
    (void)t;
    // Also picks up switches made with airplay-version-ctl on the CLI
    airplay_refresh();
}

static void on_airplay_click(lv_event_t *e)
{
    (void)e;
    const char *next = strcmp(airplay_get(), "v1") ? "v1" : "v2";

    if (airplay_set(next) != 0)
        LV_LOG_WARN("couldn't switch AirPlay to %s", next);
    airplay_refresh();
}

static lv_obj_t *label_create(lv_obj_t *parent, const char *text, lv_color_t color,
                              const lv_font_t *font, int32_t y)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, text);
    lv_obj_set_style_text_color(l, color, 0);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_align(l, LV_ALIGN_CENTER, 0, y);
    return l;
}

static void airplay_button_create(lv_obj_t *scr)
{
    airplay_btn = lv_button_create(scr);
    lv_obj_set_size(airplay_btn, SP_BTN_W, SP_BTN_H);
    lv_obj_align(airplay_btn, LV_ALIGN_CENTER, 0, SP_BTN_Y);
    lv_obj_set_style_radius(airplay_btn, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(airplay_btn, lv_color_hex(SP_COLOR_TRACK), LV_STATE_DISABLED);
    lv_obj_add_event_cb(airplay_btn, on_airplay_click, LV_EVENT_CLICKED, NULL);

    airplay_lbl = lv_label_create(airplay_btn);
    lv_obj_set_style_text_color(airplay_lbl, lv_color_white(), 0);
    lv_obj_center(airplay_lbl);

    airplay_timer = lv_timer_create(airplay_timer_cb, SP_AIRPLAY_POLL_MS, NULL);
    airplay_refresh();
}

void ui_create(lv_obj_t *scr)
{
    lv_obj_set_style_bg_color(scr, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_remove_flag(scr, LV_OBJ_FLAG_SCROLLABLE);

    arc = lv_arc_create(scr);
    lv_obj_set_size(arc, SP_RING_SIZE, SP_RING_SIZE);
    lv_obj_center(arc);
    lv_arc_set_rotation(arc, 135);
    lv_arc_set_bg_angles(arc, 0, 270);
    lv_arc_set_range(arc, 0, 100);
    lv_arc_set_value(arc, 0);
    // Ring is decoration only, the button handles input
    lv_obj_remove_flag(arc, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_opa(arc, LV_OPA_TRANSP, LV_PART_KNOB);
    lv_obj_set_style_pad_all(arc, 0, LV_PART_KNOB);
    lv_obj_set_style_arc_width(arc, SP_RING_WIDTH, LV_PART_MAIN);
    lv_obj_set_style_arc_width(arc, SP_RING_WIDTH, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(arc, lv_color_hex(SP_COLOR_TRACK), LV_PART_MAIN);
    lv_obj_set_style_arc_color(arc, lv_palette_main(LV_PALETTE_CYAN), LV_PART_INDICATOR);

    value_lbl = label_create(scr, "0%", lv_color_hex(SP_COLOR_TEXT_DIM), LV_FONT_DEFAULT, -48);
    label_create(scr, "Seamless Point", lv_color_white(), SP_FONT_TITLE, -16);
    airplay_button_create(scr);

    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, arc);
    lv_anim_set_exec_cb(&a, arc_anim_cb);
    lv_anim_set_values(&a, 0, 100);
    lv_anim_set_duration(&a, 2000);
    lv_anim_set_reverse_duration(&a, 2000);
    lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE);
    lv_anim_start(&a);
}

void ui_destroy(void)
{
    if (airplay_timer) {
        lv_timer_delete(airplay_timer);
        airplay_timer = NULL;
    }
    if (arc)
        lv_anim_delete(arc, NULL);
}
