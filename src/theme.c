#include "theme.h"

#include <string.h>
#include "font.h"
#include "grad.h"

// Release eases back, the press itself shows at once: a slow press-in feels like lag
#define TH_ANIM_MS 160
#define TH_PRESS_MS 60
#define TH_ARC_ANIM_MS 250
#define TH_TOAST_W 176
#define TH_TOAST_H 34
#define TH_TOAST_Y (-70)
#define TH_TOAST_IN_MS 200
#define TH_TOAST_HOLD_MS 1500
// Slides in from above the screen edge
#define TH_TOAST_FROM (-60)

static lv_style_t st_button;
static lv_style_t st_pressed;
static lv_style_t st_disabled;
static lv_color_filter_dsc_t lighten;
static lv_style_transition_dsc_t trans;
static lv_style_transition_dsc_t trans_press;
static lv_obj_t *toast;
static bool ready;

// Pressed: 20 % towards white, a colour filter needs no layer buffer
static lv_color_t lighten_cb(const lv_color_filter_dsc_t *f, lv_color_t c, lv_opa_t opa)
{
    (void)f;
    return lv_color_mix(lv_color_white(), c, opa);
}

void th_init(void)
{
    static const lv_style_prop_t props[] = { LV_STYLE_TRANSFORM_WIDTH, LV_STYLE_TRANSFORM_HEIGHT,
                                             LV_STYLE_COLOR_FILTER_OPA, 0 };

    if (ready)
        return;
    ready = true;
    lv_color_filter_dsc_init(&lighten, lighten_cb);
    lv_style_transition_dsc_init(&trans, props, lv_anim_path_ease_out, TH_ANIM_MS, 0, NULL);
    lv_style_transition_dsc_init(&trans_press, props, lv_anim_path_ease_out, TH_PRESS_MS, 0, NULL);

    lv_style_init(&st_button);
    lv_style_set_radius(&st_button, LV_RADIUS_CIRCLE);
    lv_style_set_bg_opa(&st_button, LV_OPA_COVER);
    lv_style_set_pad_all(&st_button, 0);
    lv_style_set_text_font(&st_button, TH_FONT_BODY);
    lv_style_set_transition(&st_button, &trans);

    // Shrinks 2 px: transform_scale would allocate a layer
    lv_style_init(&st_pressed);
    lv_style_set_transform_width(&st_pressed, -2);
    lv_style_set_transform_height(&st_pressed, -2);
    lv_style_set_color_filter_dsc(&st_pressed, &lighten);
    lv_style_set_color_filter_opa(&st_pressed, LV_OPA_20);
    // The transition into a state is the one of that state's style
    lv_style_set_transition(&st_pressed, &trans_press);

    lv_style_init(&st_disabled);
    lv_style_set_bg_color(&st_disabled, lv_color_hex(TH_SURFACE));
    lv_style_set_text_color(&st_disabled, lv_color_hex(TH_TEXT_3));
}

void th_screen_bg(lv_obj_t *obj)
{
    lv_obj_set_style_bg_color(obj, lv_color_hex(TH_BG), 0);
    lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_image_src(obj, grad_idle(), 0);
}
lv_color_t th_tint(uint32_t accent, uint8_t pct)
{
    return lv_color_mix(lv_color_hex(accent), lv_color_hex(TH_BG), (uint8_t)(pct * 255 / 100));
}

lv_obj_t *th_label(lv_obj_t *parent, const char *text, const lv_font_t *font, uint32_t color, int32_t x,
                   int32_t y)
{
    lv_obj_t *l = lv_label_create(parent);

    lv_label_set_text(l, text);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(l, LV_ALIGN_CENTER, x, y);
    return l;
}

lv_obj_t *th_pill(lv_obj_t *parent, const char *text, int32_t w, int32_t h, int32_t x, int32_t y, lv_color_t bg,
                  uint32_t fg, lv_event_cb_t cb, void *user)
{
    lv_obj_t *b = lv_button_create(parent);
    lv_obj_t *l;

    lv_obj_remove_style_all(b);
    lv_obj_add_style(b, &st_button, 0);
    lv_obj_add_style(b, &st_pressed, LV_STATE_PRESSED);
    lv_obj_add_style(b, &st_disabled, LV_STATE_DISABLED);
    lv_obj_set_style_bg_color(b, bg, 0);
    // On the button so the disabled style can override it
    lv_obj_set_style_text_color(b, lv_color_hex(fg), 0);
    lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(b, w, h);
    lv_obj_align(b, LV_ALIGN_CENTER, x, y);
    if (h < TH_TOUCH_MIN)
        lv_obj_set_ext_click_area(b, (TH_TOUCH_MIN - h + 1) / 2);
    if (cb)
        lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, user);
    l = lv_label_create(b);
    lv_label_set_text(l, text);
    lv_obj_center(l);
    return b;
}

// Farther than this between press and release is a drag, LVGL's scroll limit
#define TH_TAP_SLOP 10

struct tap {
    th_tap_cb cb;
    void *user;
    lv_point_t at;
};

static lv_timer_t *tap_timer;
static struct tap *tap_pending;
static uint32_t tap_last;
static bool tap_seen;
// Until the next press: a long hold of this touch
static bool tap_held;

static bool touching(void)
{
    for (lv_indev_t *in = lv_indev_get_next(NULL); in; in = lv_indev_get_next(in))
        if (lv_indev_get_type(in) == LV_INDEV_TYPE_POINTER && lv_indev_get_state(in) == LV_INDEV_STATE_PRESSED)
            return true;
    return false;
}

static void tap_fire(lv_timer_t *t)
{
    struct tap *p = tap_pending;

    lv_timer_pause(t);
    tap_pending = NULL;
    if (p && !touching())
        p->cb(p->user);
}

static void tap_event(lv_event_t *e)
{
    struct tap *p = lv_event_get_user_data(e);
    lv_indev_t *in = lv_indev_active();
    lv_point_t pt;

    switch (lv_event_get_code(e)) {
    case LV_EVENT_PRESSED:
        // A new touch: the tap before it was the start of something else
        tap_pending = NULL;
        tap_held = false;
        if (in)
            lv_indev_get_point(in, &p->at);
        break;
    case LV_EVENT_SHORT_CLICKED:
        if (tap_held || !in || lv_indev_get_gesture_dir(in) != LV_DIR_NONE)
            break;
        lv_indev_get_point(in, &pt);
        if (LV_ABS(pt.x - p->at.x) > TH_TAP_SLOP || LV_ABS(pt.y - p->at.y) > TH_TAP_SLOP)
            break;
        if (tap_seen && lv_tick_elaps(tap_last) < TH_TAP_MS) {
            tap_last = lv_tick_get();
            break;
        }
        tap_seen = true;
        tap_last = lv_tick_get();
        tap_pending = p;
        if (!tap_timer)
            tap_timer = lv_timer_create(tap_fire, TH_TAP_MS, NULL);
        lv_timer_reset(tap_timer);
        lv_timer_resume(tap_timer);
        break;
    case LV_EVENT_DELETE:
        if (tap_pending == p)
            tap_pending = NULL;
        lv_free(p);
        break;
    default:
        break;
    }
}

void th_tap_cancel(void)
{
    tap_pending = NULL;
    tap_held = true;
}

void th_on_tap(lv_obj_t *obj, th_tap_cb cb, void *user)
{
    struct tap *p = lv_malloc_zeroed(sizeof(*p));

    LV_ASSERT_MALLOC(p);
    if (!p)
        return;
    p->cb = cb;
    p->user = user;
    lv_obj_add_event_cb(obj, tap_event, LV_EVENT_ALL, p);
}

lv_obj_t *th_chip(lv_obj_t *parent, const char *text, uint32_t accent, bool dot, int32_t x, int32_t y)
{
    lv_obj_t *c = lv_obj_create(parent);
    lv_obj_t *l;

    lv_obj_remove_style_all(c);
    lv_obj_set_size(c, LV_SIZE_CONTENT, 22);
    lv_obj_set_style_radius(c, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(c, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_hor(c, 10, 0);
    lv_obj_set_style_pad_column(c, 6, 0);
    lv_obj_set_flex_flow(c, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(c, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_remove_flag(c, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    if (dot) {
        lv_obj_t *d = lv_obj_create(c);

        lv_obj_remove_style_all(d);
        lv_obj_set_size(d, 6, 6);
        lv_obj_set_style_radius(d, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_opa(d, LV_OPA_COVER, 0);
        lv_obj_remove_flag(d, LV_OBJ_FLAG_CLICKABLE);
    }
    l = lv_label_create(c);
    lv_obj_set_style_text_font(l, font_small(), 0);
    lv_label_set_text(l, "");
    th_chip_set(c, text, accent);
    lv_obj_align(c, LV_ALIGN_CENTER, x, y);
    return c;
}

// Only on change, setting a style or text redraws
void th_chip_set(lv_obj_t *chip, const char *text, uint32_t accent)
{
    lv_obj_t *l = lv_obj_get_child(chip, -1);
    lv_color_t c = lv_color_hex(accent);

    if (strcmp(lv_label_get_text(l), text))
        lv_label_set_text(l, text);
    if (lv_color_eq(lv_obj_get_style_text_color(l, 0), c))
        return;
    lv_obj_set_style_text_color(l, c, 0);
    lv_obj_set_style_bg_color(chip, th_tint(accent, 22), 0);
    // The dot
    if (lv_obj_get_child_count(chip) > 1)
        lv_obj_set_style_bg_color(lv_obj_get_child(chip, 0), c, 0);
}

lv_obj_t *th_ring(lv_obj_t *parent, int32_t width, uint32_t track, uint32_t indicator)
{
    lv_obj_t *a = lv_arc_create(parent);

    lv_obj_set_size(a, TH_RING_D, TH_RING_D);
    lv_obj_center(a);
    lv_obj_remove_flag(a, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_opa(a, LV_OPA_TRANSP, LV_PART_KNOB);
    lv_obj_set_style_arc_width(a, width, LV_PART_MAIN);
    lv_obj_set_style_arc_width(a, width, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(a, lv_color_hex(track), LV_PART_MAIN);
    lv_obj_set_style_arc_color(a, lv_color_hex(indicator), LV_PART_INDICATOR);
    return a;
}

lv_obj_t *th_back(lv_obj_t *parent, lv_event_cb_t cb)
{
    lv_obj_t *b = th_pill(parent, LV_SYMBOL_LEFT, 52, 32, 0, -88, lv_color_hex(TH_SURFACE), TH_TEXT, cb, NULL);

    th_name(b, "back");
    return b;
}

static void toast_y_cb(void *obj, int32_t v)
{
    lv_obj_set_style_translate_y(obj, v, 0);
}

static void toast_gone(lv_anim_t *a)
{
    if (a->var == toast)
        toast = NULL;
    lv_obj_delete_async(a->var);
}

void th_toast(const char *sym, const char *text, uint32_t accent)
{
    lv_obj_t *l;
    lv_anim_t a;

    // Deleting the object also stops its animation
    if (toast)
        lv_obj_delete(toast);
    toast = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(toast);
    lv_obj_set_size(toast, TH_TOAST_W, TH_TOAST_H);
    lv_obj_align(toast, LV_ALIGN_CENTER, 0, TH_TOAST_Y);
    lv_obj_set_style_radius(toast, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(toast, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(toast, th_tint(accent, 25), 0);
    lv_obj_set_style_border_width(toast, 1, 0);
    lv_obj_set_style_border_color(toast, lv_color_hex(accent), 0);
    // Touches go to the screen below
    lv_obj_remove_flag(toast, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    th_name(toast, "toast");
    l = lv_label_create(toast);
    lv_label_set_text_fmt(l, "%s  %s", sym, text);
    // One line, a long name ends in dots
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_size(l, TH_TOAST_W - 12, lv_font_get_line_height(TH_FONT_BODY));
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(TH_TEXT), 0);
    lv_obj_center(l);

    // Translate only, opacity would need a layer
    lv_anim_init(&a);
    lv_anim_set_var(&a, toast);
    lv_anim_set_exec_cb(&a, toast_y_cb);
    lv_anim_set_values(&a, TH_TOAST_FROM, 0);
    lv_anim_set_duration(&a, TH_TOAST_IN_MS);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_set_reverse_delay(&a, TH_TOAST_HOLD_MS);
    lv_anim_set_reverse_duration(&a, TH_TOAST_IN_MS);
    lv_anim_set_completed_cb(&a, toast_gone);
    lv_anim_start(&a);
}

bool th_touching(void)
{
    for (lv_indev_t *in = lv_indev_get_next(NULL); in; in = lv_indev_get_next(in))
        if (lv_indev_get_type(in) == LV_INDEV_TYPE_POINTER && lv_indev_get_state(in) == LV_INDEV_STATE_PRESSED)
            return true;
    return false;
}

static void arc_anim_cb(void *obj, int32_t v)
{
    lv_arc_set_value(obj, v);
}

void th_arc_to(lv_obj_t *arc, int32_t v, bool anim)
{
    lv_anim_t a;

    lv_anim_delete(arc, arc_anim_cb);
    if (!anim || lv_arc_get_value(arc) == v) {
        lv_arc_set_value(arc, v);
        return;
    }
    lv_anim_init(&a);
    lv_anim_set_var(&a, arc);
    lv_anim_set_exec_cb(&a, arc_anim_cb);
    lv_anim_set_values(&a, lv_arc_get_value(arc), v);
    lv_anim_set_duration(&a, TH_ARC_ANIM_MS);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_start(&a);
}

const char *th_host_icon(enum meta_host kind)
{
    switch (kind) {
    case META_HOST_IPHONE:
        return LV_SYMBOL_CALL;
    case META_HOST_IPAD:
        return LV_SYMBOL_IMAGE;
    case META_HOST_MAC:
    case META_HOST_PC:
        return LV_SYMBOL_KEYBOARD;
    case META_HOST_APPLE_TV:
        return LV_SYMBOL_VIDEO;
    case META_HOST_HOMEPOD:
        return LV_SYMBOL_VOLUME_MAX;
    default:
        return LV_SYMBOL_AUDIO;
    }
}

const char *th_battery_icon(int level)
{
    if (level >= 80)
        return LV_SYMBOL_BATTERY_FULL;
    if (level >= 55)
        return LV_SYMBOL_BATTERY_3;
    if (level >= 30)
        return LV_SYMBOL_BATTERY_2;
    if (level >= 10)
        return LV_SYMBOL_BATTERY_1;
    return LV_SYMBOL_BATTERY_EMPTY;
}

void th_name(lv_obj_t *obj, const char *name)
{
#if LV_USE_OBJ_NAME
    lv_obj_set_name(obj, name);
#else
    (void)obj;
    (void)name;
#endif
}
