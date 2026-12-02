#include "bt_ui.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "bt.h"
#include "grad.h"
#include "theme.h"

#define BT_RING_WIDTH 6
#define BT_ROW_W 184
#define BT_ROW_H 44
#define BT_ROW_GAP 6
#define BT_ROW_ICON 30
// Name and status line start right of the icon disc
#define BT_ROW_TEXT_X 46
#define BT_ROW_BATTERY_W 48
#define BT_LIST_W 196
// Paired speakers, then the ones found, from under the back button down to the round edge
#define BT_LIST_H 156
#define BT_LIST_Y 11
#define BT_SPINNER 18
// Back button is 52 px wide at the top centre, the spinner sits 8 px left of it
#define BT_SPINNER_X (-(52 / 2 + 8 + BT_SPINNER / 2))
#define BT_SPINNER_Y (-88)
#define BT_KEEP_TEXT_X 16
#define BT_KEEP_SW_W 40
#define BT_KEEP_SW_H 22
#define BT_SCAN_SECONDS "30"
#define BT_POLL_MS 250
#define BT_FORGET_MS 1500
#define BT_DONE_MS 1500
// Rows are 6 px apart, the margin must not reach the next one
#define BT_ROW_PAD 3
// A scrolled list returns to the top after this long untouched, in BT_RETURN_MS
#define BT_RETURN_IDLE_MS 4000
#define BT_RETURN_MS 300

enum view {
    VIEW_LIST,
    VIEW_PAIR,
    VIEW_DETAIL,
};

static lv_obj_t *home_scr;
// Screen to return to on close: the idle screen or the pager
static lv_obj_t *back_scr;
static lv_obj_t *scr;
static lv_timer_t *timer;
// Brings a scrolled list back to the top, runs only while the list is scrolled
static lv_timer_t *return_timer;
static bool return_armed;
static enum view view;

// Widgets of the current view
static lv_obj_t *list;
static lv_obj_t *title;
static lv_obj_t *status;
static lv_obj_t *ring;
static lv_obj_t *spinner;
static lv_obj_t *action_btn;
static lv_obj_t *action_lbl;
static lv_obj_t *forget_btn;
static lv_obj_t *keep_btn;
static int keep_want = -1;
// Rows shown in the list or scan view
static struct bt_dev rows[BT_DEV_MAX];
static int nrows;
// Device of the pairing or details view
static struct bt_dev dev;
static bool waiting;
// Connect (true) or disconnect (false) running from the details view
static bool connecting;

static void show(enum view v);
static void show_later(enum view v);
static void keep_sync(void);

// Setting a label to the same text still redraws it, skip that on every poll
static void text_sync(lv_obj_t *l, const char *text)
{
    if (strcmp(lv_label_get_text(l), text))
        lv_label_set_text(l, text);
}

static void color_sync(lv_obj_t *obj, lv_color_t c)
{
    if (!lv_color_eq(lv_obj_get_style_text_color(obj, 0), c))
        lv_obj_set_style_text_color(obj, c, 0);
}

static void on_back(lv_event_t *e)
{
    (void)e;
    if (view == VIEW_LIST) {
        bt_ui_close();
        return;
    }
    show_later(VIEW_LIST);
}

// Chevron at the top of every view
static void back_create(void)
{
    th_back(scr, on_back);
}

static void return_stop(void)
{
    if (!return_armed)
        return;
    return_armed = false;
    lv_timer_pause(return_timer);
}

static void return_arm(void)
{
    if (!return_armed) {
        return_armed = true;
        lv_timer_resume(return_timer);
    }
    lv_timer_reset(return_timer);
}

static void view_reset(enum view v)
{
    return_stop();
    lv_obj_clean(scr);
    list = title = status = ring = spinner = action_btn = action_lbl = forget_btn = keep_btn = NULL;
    nrows = 0;
    waiting = false;
    view = v;
}

static bool same_rows(const struct bt_dev *d, int n)
{
    if (n != nrows)
        return false;
    for (int i = 0; i < n; i++)
        if (strcmp(d[i].mac, rows[i].mac) || strcmp(d[i].name, rows[i].name) ||
            d[i].connected != rows[i].connected || d[i].paired != rows[i].paired ||
            d[i].battery != rows[i].battery)
            return false;
    return true;
}

/* ---- Paired list ---- */

static void on_row(lv_event_t *e)
{
    struct bt_dev *d = lv_event_get_user_data(e);

    dev = *d;
    show_later(d->paired ? VIEW_DETAIL : VIEW_PAIR);
}

// Paired: connected speakers are highlighted, any number of them, the rest dimmed, name only.
// Found: every row plain, name with "Tap to pair" under it.
static void row_create(lv_obj_t *cont, struct bt_dev *d)
{
    bool paired = d->paired;
    bool on = paired && d->connected;
    lv_color_t bg = on ? th_tint(TH_BT, 30) : lv_color_hex(TH_SURFACE);
    lv_obj_t *row = th_pill(cont, d->name, BT_ROW_W, BT_ROW_H, 0, 0, bg, on || !paired ? TH_TEXT : TH_TEXT_2,
                            on_row, d);
    lv_obj_t *name = lv_obj_get_child(row, 0);
    lv_obj_t *icon = lv_obj_create(row);
    lv_obj_t *l;

    th_name(row, "row");
    // A press on a row counts as a press on the list
    lv_obj_add_flag(row, LV_OBJ_FLAG_EVENT_BUBBLE);
    lv_obj_set_ext_click_area(row, BT_ROW_PAD);

    lv_obj_remove_style_all(icon);
    lv_obj_set_size(icon, BT_ROW_ICON, BT_ROW_ICON);
    lv_obj_set_style_radius(icon, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(icon, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(icon, lv_color_hex(on ? TH_BT : TH_SURFACE_HI), 0);
    lv_obj_remove_flag(icon, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_align(icon, LV_ALIGN_LEFT_MID, 7, 0);
    th_label(icon, LV_SYMBOL_BLUETOOTH, TH_FONT_BODY, on ? TH_ON_ACCENT : TH_TEXT_2, 0, 0);

    // Long names roll on every row
    lv_label_set_long_mode(name, LV_LABEL_LONG_MODE_SCROLL_CIRCULAR);
    lv_obj_set_width(name, BT_ROW_W - BT_ROW_TEXT_X - 14 - (on && d->battery > 0 ? BT_ROW_BATTERY_W : 0));
    if (on && d->battery > 0) {
        char text[24];

        snprintf(text, sizeof(text), "%s %d%%", th_battery_icon(d->battery), d->battery);
        l = th_label(row, text, TH_FONT_CAPTION, TH_TEXT, 0, 0);
        lv_obj_align(l, LV_ALIGN_RIGHT_MID, -12, 0);
        th_name(l, "battery");
    }
    // The highlight says connected, a paired row needs no status line
    lv_obj_align(name, LV_ALIGN_LEFT_MID, BT_ROW_TEXT_X, paired ? 0 : -8);
    if (paired)
        return;

    l = lv_label_create(row);
    lv_obj_set_style_text_font(l, TH_FONT_CAPTION, 0);
    lv_label_set_text(l, "Tap to pair");
    // TH_TEXT_3 is too faint on a surface
    lv_obj_set_style_text_color(l, lv_color_hex(TH_TEXT_2), 0);
    lv_obj_align(l, LV_ALIGN_LEFT_MID, BT_ROW_TEXT_X, 9);
}

static void scroll_y_cb(void *obj, int32_t v)
{
    lv_obj_scroll_to_y(obj, v, LV_ANIM_OFF);
}

static bool pointer_down(void)
{
    for (lv_indev_t *in = lv_indev_get_next(NULL); in; in = lv_indev_get_next(in))
        if (lv_indev_get_state(in) == LV_INDEV_STATE_PRESSED)
            return true;
    return false;
}

// The list was untouched for BT_RETURN_IDLE_MS: slide back to the first row
static void on_return(lv_timer_t *t)
{
    lv_anim_t a;
    int32_t y;

    (void)t;
    if (!list || lv_obj_get_scroll_y(list) <= 0) {
        return_stop();
        return;
    }
    // Never while a finger is down
    if (pointer_down()) {
        lv_timer_reset(return_timer);
        return;
    }
    y = lv_obj_get_scroll_y(list);
    lv_anim_init(&a);
    lv_anim_set_var(&a, list);
    lv_anim_set_exec_cb(&a, scroll_y_cb);
    lv_anim_set_values(&a, y, 0);
    lv_anim_set_duration(&a, BT_RETURN_MS);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_start(&a);
    // Paused until the next scroll, the animation's own scroll events are ignored
    return_stop();
}

// A press or a scroll on the list: the countdown starts again, a running return stops
static void on_list(lv_event_t *e)
{
    lv_obj_t *l = lv_event_get_current_target(e);

    if (lv_event_get_code(e) == LV_EVENT_PRESSED)
        lv_anim_delete(l, scroll_y_cb);
    if (lv_anim_get(l, scroll_y_cb))
        return;
    if (lv_obj_get_scroll_y(l) > 0)
        return_arm();
    else
        return_stop();
}

static lv_obj_t *list_create(void)
{
    lv_obj_t *cont = lv_obj_create(scr);

    lv_obj_remove_style_all(cont);
    lv_obj_set_size(cont, BT_LIST_W, BT_LIST_H);
    lv_obj_align(cont, LV_ALIGN_CENTER, 0, BT_LIST_Y);
    lv_obj_set_flex_flow(cont, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(cont, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(cont, BT_ROW_GAP, 0);
    lv_obj_set_scroll_dir(cont, LV_DIR_VER);
    lv_obj_set_scroll_snap_y(cont, LV_SCROLL_SNAP_START);
    lv_obj_set_scrollbar_mode(cont, LV_SCROLLBAR_MODE_OFF);
    lv_obj_add_event_cb(cont, on_list, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(cont, on_list, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(cont, on_list, LV_EVENT_SCROLL, NULL);
    th_name(cont, "list");
    return cont;
}

static bool list_busy(void)
{
    return pointer_down() || lv_obj_is_scrolling(list);
}

static void on_keep(lv_event_t *e);

static void keep_row_create(lv_obj_t *cont)
{
    lv_obj_t *row = th_pill(cont, "Keep awake", BT_ROW_W, BT_ROW_H, 0, 0, lv_color_hex(TH_SURFACE), TH_TEXT,
                            on_keep, NULL);

    th_name(row, "keep-on");
    lv_obj_add_flag(row, LV_OBJ_FLAG_EVENT_BUBBLE);
    lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLL_ON_FOCUS);
    lv_obj_set_ext_click_area(row, BT_ROW_PAD);
    lv_obj_align(lv_obj_get_child(row, 0), LV_ALIGN_LEFT_MID, BT_KEEP_TEXT_X, 0);
    keep_btn = lv_switch_create(row);
    lv_obj_set_size(keep_btn, BT_KEEP_SW_W, BT_KEEP_SW_H);
    lv_obj_align(keep_btn, LV_ALIGN_RIGHT_MID, -BT_KEEP_TEXT_X, 0);
    lv_obj_remove_flag(keep_btn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(keep_btn, lv_color_hex(TH_SURFACE_HI), LV_PART_MAIN);
    lv_obj_set_style_bg_color(keep_btn, lv_color_hex(TH_SUCCESS), LV_PART_INDICATOR | LV_STATE_CHECKED);
    lv_obj_set_style_bg_color(keep_btn, lv_color_hex(TH_TEXT), LV_PART_KNOB);
    keep_sync();
}

static void rows_fill(const struct bt_dev *d, int n)
{
    // The position stays while the user is scrolling, else the list starts at the top
    int32_t keep = return_armed ? lv_obj_get_scroll_y(list) : 0;

    keep_btn = NULL;
    lv_obj_clean(list);
    nrows = n;
    for (int i = 0; i < n; i++) {
        rows[i] = d[i];
        row_create(list, &rows[i]);
    }
    keep_row_create(list);
    lv_obj_update_layout(list);
    lv_obj_scroll_to_y(list, 0, LV_ANIM_OFF);
    if (keep <= 0)
        return;
    lv_obj_update_layout(list);
    keep = LV_MIN(keep, lv_obj_get_scroll_bottom(list));
    if (keep > 0)
        lv_obj_scroll_to_y(list, keep, LV_ANIM_OFF);
}

// Connected speakers first, each group in bt-device-ctl's order (stable)
static void connected_first(struct bt_dev *d, int n)
{
    struct bt_dev tmp[BT_DEV_MAX];
    int k = 0;

    for (int pass = 0; pass < 2; pass++)
        for (int i = 0; i < n; i++)
            if (d[i].connected == (pass == 0))
                tmp[k++] = d[i];
    for (int i = 0; i < k; i++)
        d[i] = tmp[i];
}

// Paired first, then the found ones not paired meanwhile. A scan runs again once one ends.
static void list_refresh(void)
{
    struct bt_dev d[BT_DEV_MAX], f[BT_DEV_MAX];
    int n = bt_paired(d, BT_DEV_MAX);
    int nf = bt_found(f, BT_DEV_MAX);
    bool scanning;

    connected_first(d, n);
    for (int i = 0; i < nf && n < BT_DEV_MAX; i++) {
        bool dup = false;

        for (int j = 0; j < n; j++)
            dup |= !strcmp(d[j].mac, f[i].mac);
        if (!dup)
            d[n++] = f[i];
    }
    if ((!same_rows(d, n) || !lv_obj_get_child_count(list)) && !list_busy())
        rows_fill(d, n);
    if (!bt_busy())
        bt_scan(BT_SCAN_SECONDS);
    scanning = bt_scanning();
    keep_sync();
    text_sync(status, n ? "" : scanning ? "Searching..." : "No speakers found");
    if (lv_obj_has_flag(spinner, LV_OBJ_FLAG_HIDDEN) == scanning)
        lv_obj_set_flag(spinner, LV_OBJ_FLAG_HIDDEN, !scanning);
}

// Small spinner left of the back button, a full-screen one redraws the whole ring every frame
static void spinner_create(void)
{
    spinner = lv_spinner_create(scr);
    lv_obj_set_size(spinner, BT_SPINNER, BT_SPINNER);
    lv_obj_align(spinner, LV_ALIGN_CENTER, BT_SPINNER_X, BT_SPINNER_Y);
    lv_obj_remove_flag(spinner, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_arc_width(spinner, 3, LV_PART_MAIN);
    lv_obj_set_style_arc_width(spinner, 3, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(spinner, lv_color_hex(TH_SURFACE_HI), LV_PART_MAIN);
    lv_obj_set_style_arc_color(spinner, lv_color_hex(TH_BT), LV_PART_INDICATOR);
    lv_obj_add_flag(spinner, LV_OBJ_FLAG_HIDDEN);
    th_name(spinner, "spinner");
}

static void keep_sync(void)
{
    bool on = bt_keep_on();

    if (keep_want >= 0 && on == (keep_want == 1))
        keep_want = -1;
    if (keep_want >= 0)
        on = keep_want == 1;
    if (keep_btn && lv_obj_has_state(keep_btn, LV_STATE_CHECKED) != on)
        lv_obj_set_state(keep_btn, LV_STATE_CHECKED, on);
}

static void on_keep(lv_event_t *e)
{
    bool on = keep_want >= 0 ? keep_want == 1 : bt_keep_on();

    (void)e;
    keep_want = on ? 0 : 1;
    bt_run("keep-on", on ? "off" : "on");
    th_toast(on ? LV_SYMBOL_OK : LV_SYMBOL_BLUETOOTH, on ? "Speakers sleep as usual" : "Speakers stay on",
             on ? TH_TEXT_2 : TH_SUCCESS);
    keep_sync();
}

static void list_create_view(void)
{
    back_create();
    spinner_create();
    list = list_create();
    status = th_label(scr, "", TH_FONT_BODY, TH_TEXT_2, 0, BT_LIST_Y);
    bt_run("list", NULL);
    bt_scan(BT_SCAN_SECONDS);
    list_refresh();
}

/* ---- Pairing ---- */

static void on_done(lv_timer_t *t)
{
    (void)t;
    // To the pager, the new device gets its own screen there. Not after the idle timeout.
    if (view == VIEW_PAIR && bt_ui_active()) {
        back_scr = home_scr;
        bt_ui_close();
    }
}

static void on_retry(lv_event_t *e)
{
    (void)e;
    show_later(VIEW_PAIR);
}

static void pair_refresh(void)
{
    int step;
    enum bt_pair st = bt_pair_state(dev.mac, &step);

    if (waiting)
        return;
    if (st == BT_PAIR_NONE && !bt_busy())
        st = BT_PAIR_FAIL;
    switch (st) {
    case BT_PAIR_OK:
        waiting = true;
        lv_arc_set_value(ring, 3);
        lv_obj_set_style_arc_color(ring, lv_color_hex(TH_SUCCESS), LV_PART_INDICATOR);
        lv_label_set_text(status, LV_SYMBOL_OK " Connected");
        lv_obj_set_style_text_color(status, lv_color_hex(TH_SUCCESS), 0);
        lv_timer_set_repeat_count(lv_timer_create(on_done, BT_DONE_MS, NULL), 1);
        break;
    case BT_PAIR_FAIL:
        waiting = true;
        lv_obj_set_style_arc_color(ring, lv_color_hex(TH_DANGER), LV_PART_INDICATOR);
        lv_label_set_text(status, LV_SYMBOL_CLOSE " Couldn't pair");
        lv_obj_set_style_text_color(status, lv_color_hex(TH_DANGER), 0);
        lv_obj_remove_flag(action_btn, LV_OBJ_FLAG_HIDDEN);
        break;
    default: {
        char text[32];

        snprintf(text, sizeof(text), "Pairing... %d / 3", step > 0 ? step : 1);
        if (lv_arc_get_value(ring) != (step > 0 ? step - 1 : 0))
            lv_arc_set_value(ring, step > 0 ? step - 1 : 0);
        text_sync(status, text);
        break;
    }
    }
}

static lv_obj_t *ring_create(uint32_t track, uint32_t color)
{
    lv_obj_t *a = th_ring(scr, BT_RING_WIDTH, track, color);

    lv_arc_set_rotation(a, 270);
    lv_arc_set_bg_angles(a, 0, 360);
    lv_arc_set_value(a, 0);
    th_name(a, "ring");
    return a;
}

static void pair_create_view(void)
{
    ring = ring_create(TH_SURFACE_HI, TH_BT);
    lv_arc_set_range(ring, 0, 3);
    back_create();
    th_label(scr, LV_SYMBOL_BLUETOOTH, TH_FONT_ICON, TH_BT, 0, -46);
    title = th_label(scr, dev.name, TH_FONT_LABEL, TH_TEXT, 0, -12);
    lv_obj_set_width(title, 180);
    lv_label_set_long_mode(title, LV_LABEL_LONG_MODE_SCROLL_CIRCULAR);
    status = th_label(scr, "", TH_FONT_BODY, TH_BT, 0, 14);
    action_btn = th_pill(scr, "Retry", 100, 36, 0, 62, lv_color_hex(TH_PRIMARY), TH_ON_ACCENT, on_retry, NULL);
    lv_obj_add_flag(action_btn, LV_OBJ_FLAG_HIDDEN);
    // Pairing starts once the scan has exited
    bt_run("pair", dev.mac);
    pair_refresh();
}

/* ---- Details ---- */

static void detail_refresh(void);

static void on_connect(lv_event_t *e)
{
    (void)e;
    connecting = !dev.connected;
    bt_run(connecting ? "connect" : "disconnect", dev.mac);
    waiting = true;
    // Show it right away, the command takes seconds
    detail_refresh();
}

static void forget_anim_cb(void *obj, int32_t v)
{
    lv_arc_set_value(obj, v);
}

static void forget_done(lv_anim_t *a)
{
    char text[80];

    (void)a;
    bt_run("remove", dev.mac);
    snprintf(text, sizeof(text), "Forgot %s", dev.name);
    th_toast(LV_SYMBOL_TRASH, text, TH_DANGER);
    show_later(VIEW_LIST);
}

// Holding the button fills the red ring, releasing early cancels
static void on_forget(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);

    if (code == LV_EVENT_PRESSED) {
        lv_anim_t a;

        lv_anim_init(&a);
        lv_anim_set_var(&a, ring);
        lv_anim_set_exec_cb(&a, forget_anim_cb);
        lv_anim_set_values(&a, 0, 100);
        lv_anim_set_duration(&a, BT_FORGET_MS);
        lv_anim_set_completed_cb(&a, forget_done);
        lv_anim_start(&a);
    } else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        if (lv_anim_delete(ring, forget_anim_cb))
            lv_arc_set_value(ring, 0);
    }
}

// The connect or disconnect from the details view just ended
static void result_toast(void)
{
    if (connecting && dev.connected)
        th_toast(LV_SYMBOL_OK, "Connected", TH_SUCCESS);
    else if (connecting)
        th_toast(LV_SYMBOL_CLOSE, "Couldn't connect", TH_DANGER);
    else if (!dev.connected)
        th_toast(LV_SYMBOL_OK, "Disconnected", TH_SUCCESS);
    else
        th_toast(LV_SYMBOL_CLOSE, "Disconnect failed", TH_DANGER);
}

static void detail_refresh(void)
{
    struct bt_dev d[BT_DEV_MAX];
    int n = bt_paired(d, BT_DEV_MAX);
    bool busy = bt_busy();
    uint32_t c;

    for (int i = 0; i < n; i++)
        if (!strcmp(d[i].mac, dev.mac))
            dev.connected = d[i].connected;
    if (!busy && waiting) {
        waiting = false;
        result_toast();
    }
    if (waiting)
        text_sync(status, connecting ? "Connecting..." : "Disconnecting...");
    else
        text_sync(status, dev.connected ? LV_SYMBOL_OK " Connected" : "Paired");
    c = waiting ? TH_WARNING : dev.connected ? TH_SUCCESS : TH_TEXT_2;
    color_sync(status, lv_color_hex(c));
    text_sync(action_lbl, waiting ? LV_SYMBOL_REFRESH : dev.connected ? "Disconnect" : "Connect");
    // Connect is the primary action, Disconnect a secondary one
    c = dev.connected ? TH_SURFACE_HI : TH_PRIMARY;
    if (!lv_color_eq(lv_obj_get_style_bg_color(action_btn, 0), lv_color_hex(c))) {
        lv_obj_set_style_bg_color(action_btn, lv_color_hex(c), 0);
        lv_obj_set_style_text_color(action_btn, lv_color_hex(dev.connected ? TH_TEXT : TH_ON_ACCENT), 0);
    }
    if (lv_obj_has_state(action_btn, LV_STATE_DISABLED) != waiting)
        lv_obj_set_state(action_btn, LV_STATE_DISABLED, waiting);
}

static void detail_create_view(void)
{
    ring = ring_create(TH_SURFACE, TH_DANGER);
    lv_arc_set_range(ring, 0, 100);
    back_create();
    title = th_label(scr, dev.name, TH_FONT_TITLE, TH_TEXT, 0, -54);
    lv_obj_set_width(title, 170);
    lv_label_set_long_mode(title, LV_LABEL_LONG_MODE_SCROLL_CIRCULAR);
    status = th_label(scr, "", TH_FONT_BODY, TH_TEXT_2, 0, -28);
    th_label(scr, dev.mac, TH_FONT_CAPTION, TH_TEXT_3, 0, -8);
    action_btn = th_pill(scr, "", 160, 44, 0, 30, lv_color_hex(TH_PRIMARY), TH_ON_ACCENT, on_connect, NULL);
    action_lbl = lv_obj_get_child(action_btn, 0);
    th_name(action_btn, "connect");
    forget_btn = th_pill(scr, LV_SYMBOL_TRASH "  Hold to forget", 136, 36, 0, 78, th_tint(TH_DANGER, 20),
                         TH_DANGER_TEXT, NULL, NULL);
    th_name(forget_btn, "forget");
    lv_obj_set_style_text_font(forget_btn, TH_FONT_CAPTION, 0);
    lv_obj_set_style_border_color(forget_btn, lv_color_hex(TH_DANGER), 0);
    lv_obj_set_style_border_width(forget_btn, 1, 0);
    lv_obj_add_event_cb(forget_btn, on_forget, LV_EVENT_ALL, NULL);
    bt_run("list", NULL);
    detail_refresh();
}

/* ---- Navigation ---- */

static void show(enum view v)
{
    // Only the list scans, the other views talk to one speaker
    if (v != VIEW_LIST)
        bt_scan_stop();
    view_reset(v);
    switch (v) {
    case VIEW_LIST:
        list_create_view();
        break;
    case VIEW_PAIR:
        pair_create_view();
        break;
    case VIEW_DETAIL:
        detail_create_view();
        break;
    }
}

// Views are rebuilt outside widget events, the clicked widget is deleted on rebuild
static void show_async(void *v)
{
    show((enum view)(intptr_t)v);
}

static void show_later(enum view v)
{
    lv_async_call(show_async, (void *)(intptr_t)v);
}

static void poll_cb(lv_timer_t *t)
{
    (void)t;
    // Queued commands keep running after the screens are closed
    bt_busy();
    bt_scanning();
    if (!bt_ui_active())
        return;
    switch (view) {
    case VIEW_LIST:
        list_refresh();
        break;
    case VIEW_PAIR:
        pair_refresh();
        break;
    case VIEW_DETAIL:
        detail_refresh();
        break;
    }
}

void bt_ui_init(lv_obj_t *home)
{

    home_scr = home;
    scr = lv_obj_create(NULL);
    th_screen_bg(scr);
    lv_obj_remove_flag(scr, LV_OBJ_FLAG_SCROLLABLE);
    timer = lv_timer_create(poll_cb, BT_POLL_MS, NULL);
    return_timer = lv_timer_create(on_return, BT_RETURN_IDLE_MS, NULL);
    lv_timer_pause(return_timer);
}

void bt_ui_open(void)
{
    // Opened twice (long press key, then the button's click): back_scr must not become this screen
    if (bt_ui_active())
        return;
    back_scr = lv_screen_active();
    show(VIEW_LIST);
    lv_screen_load_anim(scr, LV_SCR_LOAD_ANIM_FADE_IN, 200, 0, false);
}

void bt_ui_close(void)
{
    bt_scan_stop();
    lv_screen_load_anim(back_scr ? back_scr : home_scr, LV_SCR_LOAD_ANIM_FADE_IN, 200, 0, false);
}

bool bt_ui_active(void)
{
    return lv_screen_active() == scr;
}

bool bt_ui_working(void)
{
    switch (view) {
    case VIEW_PAIR:
        // Until the result shows
        return !waiting;
    case VIEW_DETAIL:
        return waiting || bt_ui_holding();
    default:
        return false;
    }
}

bool bt_ui_holding(void)
{
    return forget_btn && lv_obj_has_state(forget_btn, LV_STATE_PRESSED);
}
