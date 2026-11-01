#include "ui.h"

#if LV_FONT_MONTSERRAT_24
#define SP_FONT_TITLE (&lv_font_montserrat_24)
#else
#define SP_FONT_TITLE LV_FONT_DEFAULT
#endif

#define SP_RING_SIZE 220
#define SP_RING_WIDTH 10
#define SP_COLOR_TRACK 0x202830
#define SP_COLOR_TEXT_DIM 0xA0A0A0

static lv_obj_t *arc;
static lv_obj_t *value_lbl;
static lv_obj_t *tap_lbl;
static unsigned int taps;
static bool alt_color;

static void arc_anim_cb(void *obj, int32_t v)
{
    lv_arc_set_value(obj, v);
    lv_label_set_text_fmt(value_lbl, "%d%%", (int)v);
}

static void on_tap(lv_event_t *e)
{
    (void)e;
    taps++;
    alt_color = !alt_color;
    lv_label_set_text_fmt(tap_lbl, "tap: %u", taps);
    lv_obj_set_style_arc_color(arc,
                               lv_palette_main(alt_color ? LV_PALETTE_ORANGE : LV_PALETTE_CYAN),
                               LV_PART_INDICATOR);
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
    // let taps fall through to the screen
    lv_obj_remove_flag(arc, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_opa(arc, LV_OPA_TRANSP, LV_PART_KNOB);
    lv_obj_set_style_pad_all(arc, 0, LV_PART_KNOB);
    lv_obj_set_style_arc_width(arc, SP_RING_WIDTH, LV_PART_MAIN);
    lv_obj_set_style_arc_width(arc, SP_RING_WIDTH, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(arc, lv_color_hex(SP_COLOR_TRACK), LV_PART_MAIN);
    lv_obj_set_style_arc_color(arc, lv_palette_main(LV_PALETTE_CYAN), LV_PART_INDICATOR);

    label_create(scr, "Seamless Point", lv_color_white(), SP_FONT_TITLE, -16);
    value_lbl = label_create(scr, "0%", lv_color_hex(SP_COLOR_TEXT_DIM), LV_FONT_DEFAULT, 12);
    tap_lbl = label_create(scr, "tap: 0", lv_color_hex(SP_COLOR_TEXT_DIM), LV_FONT_DEFAULT, 40);

    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, arc);
    lv_anim_set_exec_cb(&a, arc_anim_cb);
    lv_anim_set_values(&a, 0, 100);
    lv_anim_set_duration(&a, 2000);
    lv_anim_set_reverse_duration(&a, 2000);
    lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE);
    lv_anim_start(&a);

    lv_obj_add_event_cb(scr, on_tap, LV_EVENT_CLICKED, NULL);
}

void ui_destroy(void)
{
    if (arc)
        lv_anim_delete(arc, NULL);
}
