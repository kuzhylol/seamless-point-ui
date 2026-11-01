#include "bt_ui.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "bt.h"

#if LV_FONT_MONTSERRAT_24
#define BT_FONT_BIG (&lv_font_montserrat_24)
#else
#define BT_FONT_BIG LV_FONT_DEFAULT
#endif

#define BT_COLOR_TRACK 0x202830
#define BT_COLOR_ROW 0x1c2128
#define BT_COLOR_DIM 0x5a6470
#define BT_COLOR_TEXT_DIM 0xA0A0A0
#define BT_RING_SIZE 226
#define BT_RING_WIDTH 6
#define BT_ROW_W 176
#define BT_ROW_H 36
#define BT_LIST_W 190
#define BT_LIST_H 112
#define BT_SCAN_SECONDS "30"
#define BT_POLL_MS 250
#define BT_FORGET_MS 1500
#define BT_DONE_MS 1500
// Extra touch margin around small targets, fingers miss them on the round screen
#define BT_TOUCH_PAD 10
// Top and bottom button rows, inside the circle
#define BT_TOP_Y (-90)
#define BT_BOTTOM_Y 76
#define BT_ROW_PAD 2

enum view {
    VIEW_LIST,
    VIEW_SCAN,
    VIEW_PAIR,
    VIEW_DETAIL,
};

static lv_obj_t *home_scr;
// Screen to return to on close: the idle screen or the pager
static lv_obj_t *back_scr;
static lv_obj_t *scr;
static lv_timer_t *timer;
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

static lv_obj_t *label_at(lv_obj_t *parent, const char *text, lv_color_t color,
                          const lv_font_t *font, int32_t y)
{
    lv_obj_t *l = lv_label_create(parent);

    lv_label_set_text(l, text);
    lv_obj_set_style_text_color(l, color, 0);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(l, LV_ALIGN_CENTER, 0, y);
    return l;
}

static lv_obj_t *pill(lv_obj_t *parent, const char *text, int32_t w, int32_t y, lv_color_t bg,
                      lv_event_cb_t cb, lv_obj_t **lbl)
{
    lv_obj_t *b = lv_button_create(parent);
    lv_obj_t *l;

    lv_obj_set_size(b, w, 34);
    lv_obj_align(b, LV_ALIGN_CENTER, 0, y);
    lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(b, bg, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(BT_COLOR_TRACK), LV_STATE_DISABLED);
    lv_obj_set_ext_click_area(b, BT_TOUCH_PAD);
    if (cb)
        lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, NULL);
    l = lv_label_create(b);
    lv_label_set_text(l, text);
    lv_obj_set_style_text_color(l, lv_color_white(), 0);
    lv_obj_center(l);
    if (lbl)
        *lbl = l;
    return b;
}

static lv_obj_t *ring_create(lv_color_t color)
{
    lv_obj_t *a = lv_arc_create(scr);

    lv_obj_set_size(a, BT_RING_SIZE, BT_RING_SIZE);
    lv_obj_center(a);
    lv_arc_set_rotation(a, 270);
    lv_arc_set_bg_angles(a, 0, 360);
    lv_arc_set_value(a, 0);
    lv_obj_remove_flag(a, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_opa(a, LV_OPA_TRANSP, LV_PART_KNOB);
    lv_obj_set_style_arc_width(a, BT_RING_WIDTH, LV_PART_MAIN);
    lv_obj_set_style_arc_width(a, BT_RING_WIDTH, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(a, lv_color_hex(BT_COLOR_TRACK), LV_PART_MAIN);
    lv_obj_set_style_arc_color(a, color, LV_PART_INDICATOR);
    return a;
}

static void stop_scan(void)
{
    if (view == VIEW_SCAN)
        bt_cancel();
}

static void on_back(lv_event_t *e)
{
    (void)e;
    if (view == VIEW_LIST) {
        bt_ui_close();
        return;
    }
    stop_scan();
    show_later(VIEW_LIST);
}

// Small chevron, at the top of every view but the list
static void back_create(int32_t y)
{
    lv_obj_t *b = lv_button_create(scr);
    lv_obj_t *l;

    lv_obj_set_size(b, 44, 28);
    lv_obj_align(b, LV_ALIGN_CENTER, 0, y);
    lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(BT_COLOR_ROW), 0);
    lv_obj_set_ext_click_area(b, BT_TOUCH_PAD);
    lv_obj_add_event_cb(b, on_back, LV_EVENT_CLICKED, NULL);
    l = lv_label_create(b);
    lv_label_set_text(l, LV_SYMBOL_LEFT);
    lv_obj_set_style_text_color(l, lv_color_white(), 0);
    lv_obj_center(l);
}

static void view_reset(enum view v)
{
    lv_obj_clean(scr);
    list = title = status = ring = spinner = action_btn = action_lbl = forget_btn = NULL;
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
            d[i].connected != rows[i].connected)
            return false;
    return true;
}

/* ---- Paired list ---- */

// The row closest to the middle is bright, the others are dimmed
static void on_list_scroll(lv_event_t *e)
{
    lv_obj_t *cont = lv_event_get_target(e);
    lv_area_t ca;
    int32_t mid, best = -1, best_d = 0;
    uint32_t n = lv_obj_get_child_count(cont);

    lv_obj_get_coords(cont, &ca);
    mid = (ca.y1 + ca.y2) / 2;
    for (uint32_t i = 0; i < n; i++) {
        lv_area_t a;
        int32_t d;

        lv_obj_get_coords(lv_obj_get_child(cont, (int32_t)i), &a);
        d = LV_ABS((a.y1 + a.y2) / 2 - mid);
        if (best < 0 || d < best_d) {
            best = (int32_t)i;
            best_d = d;
        }
    }
    for (uint32_t i = 0; i < n; i++) {
        lv_obj_t *row = lv_obj_get_child(cont, (int32_t)i);
        bool on = (int32_t)i == best;

        lv_obj_t *name = lv_obj_get_child(row, 0);

        // Runs on every scroll step, restyle only the rows that change
        if (lv_obj_get_style_bg_opa(row, 0) != (on ? LV_OPA_COVER : LV_OPA_TRANSP))
            lv_obj_set_style_bg_opa(row, on ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
        color_sync(row, on ? lv_color_white() : lv_color_hex(BT_COLOR_DIM));
        // Long names roll on the focused row only, the dimmed rows stay still
        if (lv_label_get_long_mode(name) != (on ? LV_LABEL_LONG_MODE_SCROLL_CIRCULAR : LV_LABEL_LONG_MODE_DOTS))
            lv_label_set_long_mode(name, on ? LV_LABEL_LONG_MODE_SCROLL_CIRCULAR : LV_LABEL_LONG_MODE_DOTS);
    }
}

static void on_row(lv_event_t *e)
{
    struct bt_dev *d = lv_event_get_user_data(e);

    dev = *d;
    show_later(view == VIEW_SCAN ? VIEW_PAIR : VIEW_DETAIL);
}

static void row_create(lv_obj_t *cont, struct bt_dev *d, bool dot)
{
    lv_obj_t *row = lv_button_create(cont);
    lv_obj_t *name = lv_label_create(row);

    lv_obj_set_size(row, BT_ROW_W, BT_ROW_H);
    lv_obj_set_style_radius(row, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(row, lv_palette_darken(LV_PALETTE_CYAN, 4), 0);
    lv_obj_set_style_shadow_width(row, 0, 0);
    // Rows are 4 px apart, the margin must not reach the next one
    lv_obj_set_ext_click_area(row, BT_ROW_PAD);
    lv_obj_add_event_cb(row, on_row, LV_EVENT_CLICKED, d);

    lv_label_set_text(name, d->name);
    lv_label_set_long_mode(name, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_width(name, BT_ROW_W - 40);
    lv_obj_set_style_text_align(name, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_center(name);
    if (dot) {
        lv_obj_t *c = lv_obj_create(row);

        lv_obj_remove_style_all(c);
        lv_obj_set_size(c, 8, 8);
        lv_obj_set_style_radius(c, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_opa(c, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(c, lv_palette_main(LV_PALETTE_CYAN), 0);
        lv_obj_align(c, LV_ALIGN_LEFT_MID, 4, 0);
        lv_obj_remove_flag(c, LV_OBJ_FLAG_CLICKABLE);
    }
}

static lv_obj_t *list_create(int32_t y)
{
    lv_obj_t *cont = lv_obj_create(scr);

    lv_obj_remove_style_all(cont);
    lv_obj_set_size(cont, BT_LIST_W, BT_LIST_H);
    lv_obj_align(cont, LV_ALIGN_CENTER, 0, y);
    lv_obj_set_flex_flow(cont, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(cont, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(cont, 4, 0);
    // Padding lets the first and last row reach the middle
    lv_obj_set_style_pad_ver(cont, (BT_LIST_H - BT_ROW_H) / 2, 0);
    lv_obj_set_scroll_dir(cont, LV_DIR_VER);
    lv_obj_set_scroll_snap_y(cont, LV_SCROLL_SNAP_CENTER);
    lv_obj_set_scrollbar_mode(cont, LV_SCROLLBAR_MODE_OFF);
    lv_obj_add_event_cb(cont, on_list_scroll, LV_EVENT_SCROLL, NULL);
    return cont;
}

static void rows_fill(const struct bt_dev *d, int n, bool dots)
{
    lv_obj_clean(list);
    nrows = n;
    for (int i = 0; i < n; i++) {
        rows[i] = d[i];
        row_create(list, &rows[i], dots && rows[i].connected);
    }
    if (n)
        lv_obj_scroll_to_view(lv_obj_get_child(list, 0), LV_ANIM_OFF);
    lv_obj_send_event(list, LV_EVENT_SCROLL, NULL);
}

static void list_refresh(void)
{
    struct bt_dev d[BT_DEV_MAX];
    int n = bt_paired(d, BT_DEV_MAX);

    if (!same_rows(d, n) || !lv_obj_get_child_count(list))
        rows_fill(d, n, true);
    text_sync(status, n ? "" : "No paired speakers");
}

static void on_add(lv_event_t *e)
{
    (void)e;
    show_later(VIEW_SCAN);
}

static void list_create_view(void)
{
    // Add on top, back at the bottom
    pill(scr, LV_SYMBOL_PLUS " Add", 96, BT_TOP_Y, lv_palette_darken(LV_PALETTE_CYAN, 2), on_add, NULL);
    title = label_at(scr, "Bluetooth", lv_color_hex(BT_COLOR_TEXT_DIM), LV_FONT_DEFAULT, -64);
    list = list_create(0);
    status = label_at(scr, "", lv_color_hex(BT_COLOR_DIM), LV_FONT_DEFAULT, 0);
    back_create(BT_BOTTOM_Y);
    bt_run("list", NULL);
    list_refresh();
}

/* ---- Scan ---- */

static void on_scan_action(lv_event_t *e)
{
    (void)e;
    if (bt_busy()) {
        bt_cancel();
        return;
    }
    show_later(VIEW_SCAN);
}

static void scan_refresh(void)
{
    struct bt_dev d[BT_DEV_MAX];
    int n = bt_found(d, BT_DEV_MAX);
    bool running = bt_busy();

    if (!same_rows(d, n))
        rows_fill(d, n, false);
    if (running) {
        text_sync(title, "Searching...");
        text_sync(status, n ? "" : "Hold the speaker's BT button");
        text_sync(action_lbl, "Stop");
    } else {
        text_sync(title, n ? "Tap to pair" : "Nothing found");
        text_sync(status, "");
        text_sync(action_lbl, "Search again");
    }
    if (lv_obj_has_flag(spinner, LV_OBJ_FLAG_HIDDEN) == running)
        lv_obj_set_flag(spinner, LV_OBJ_FLAG_HIDDEN, !running);
}

static void scan_create_view(void)
{
    spinner = lv_spinner_create(scr);
    lv_obj_set_size(spinner, BT_RING_SIZE, BT_RING_SIZE);
    lv_obj_center(spinner);
    lv_obj_remove_flag(spinner, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_arc_width(spinner, BT_RING_WIDTH, LV_PART_MAIN);
    lv_obj_set_style_arc_width(spinner, BT_RING_WIDTH, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(spinner, lv_color_hex(BT_COLOR_TRACK), LV_PART_MAIN);
    lv_obj_set_style_arc_color(spinner, lv_palette_main(LV_PALETTE_CYAN), LV_PART_INDICATOR);

    back_create(BT_TOP_Y);
    title = label_at(scr, "Searching...", lv_color_hex(BT_COLOR_TEXT_DIM), LV_FONT_DEFAULT, -64);
    list = list_create(0);
    status = label_at(scr, "", lv_color_hex(BT_COLOR_DIM), LV_FONT_DEFAULT, 0);
    action_btn = pill(scr, "Stop", 120, 76, lv_color_hex(0x2a2f36), on_scan_action, &action_lbl);
    bt_run("scan", BT_SCAN_SECONDS);
    scan_refresh();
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
        lv_label_set_text(status, LV_SYMBOL_OK " Connected");
        lv_obj_set_style_text_color(status, lv_palette_main(LV_PALETTE_GREEN), 0);
        lv_timer_set_repeat_count(lv_timer_create(on_done, BT_DONE_MS, NULL), 1);
        break;
    case BT_PAIR_FAIL:
        waiting = true;
        lv_obj_set_style_arc_color(ring, lv_palette_main(LV_PALETTE_RED), LV_PART_INDICATOR);
        lv_label_set_text(status, LV_SYMBOL_CLOSE " Couldn't pair");
        lv_obj_set_style_text_color(status, lv_palette_main(LV_PALETTE_RED), 0);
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

static void pair_create_view(void)
{
    ring = ring_create(lv_palette_main(LV_PALETTE_CYAN));
    lv_arc_set_range(ring, 0, 3);
    back_create(BT_TOP_Y);
    label_at(scr, LV_SYMBOL_BLUETOOTH, lv_color_hex(BT_COLOR_TEXT_DIM), BT_FONT_BIG, -50);
    title = label_at(scr, dev.name, lv_color_white(), BT_FONT_BIG, -12);
    lv_obj_set_width(title, 180);
    lv_label_set_long_mode(title, LV_LABEL_LONG_MODE_SCROLL_CIRCULAR);
    status = label_at(scr, "", lv_color_hex(BT_COLOR_TEXT_DIM), LV_FONT_DEFAULT, 22);
    action_btn = pill(scr, "Retry", 100, 66, lv_palette_darken(LV_PALETTE_CYAN, 2), on_retry, NULL);
    lv_obj_add_flag(action_btn, LV_OBJ_FLAG_HIDDEN);
    // The scan is stopped first, pairing starts once it has exited
    bt_cancel();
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
    (void)a;
    bt_run("remove", dev.mac);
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

static void detail_refresh(void)
{
    struct bt_dev d[BT_DEV_MAX];
    int n = bt_paired(d, BT_DEV_MAX);
    bool busy = bt_busy();

    for (int i = 0; i < n; i++)
        if (!strcmp(d[i].mac, dev.mac))
            dev.connected = d[i].connected;
    if (!busy)
        waiting = false;
    if (waiting)
        text_sync(status, connecting ? "Connecting..." : "Disconnecting...");
    else
        text_sync(status, dev.connected ? LV_SYMBOL_OK " Connected" : "Paired");
    color_sync(status, dev.connected && !waiting ? lv_palette_main(LV_PALETTE_CYAN) : lv_color_hex(BT_COLOR_TEXT_DIM));
    text_sync(action_lbl, waiting ? LV_SYMBOL_REFRESH : dev.connected ? "Disconnect" : "Connect");
    if (lv_obj_has_state(action_btn, LV_STATE_DISABLED) != waiting)
        lv_obj_set_state(action_btn, LV_STATE_DISABLED, waiting);
}

static void detail_create_view(void)
{
    lv_obj_t *l;

    ring = ring_create(lv_palette_main(LV_PALETTE_RED));
    lv_arc_set_range(ring, 0, 100);
    back_create(BT_TOP_Y);
    title = label_at(scr, dev.name, lv_color_white(), LV_FONT_DEFAULT, -58);
    lv_obj_set_width(title, 170);
    lv_label_set_long_mode(title, LV_LABEL_LONG_MODE_SCROLL_CIRCULAR);
    status = label_at(scr, "", lv_color_hex(BT_COLOR_TEXT_DIM), LV_FONT_DEFAULT, -38);
    label_at(scr, dev.mac, lv_color_hex(BT_COLOR_DIM), LV_FONT_DEFAULT, -20);
    action_btn = pill(scr, "", 140, 14, lv_color_hex(0x2a2f36), on_connect, &action_lbl);
    forget_btn = pill(scr, "Hold to forget", 140, 56, lv_color_hex(0x3b1416), NULL, &l);
    lv_obj_set_style_text_color(l, lv_palette_lighten(LV_PALETTE_RED, 2), 0);
    lv_obj_set_style_border_color(forget_btn, lv_palette_main(LV_PALETTE_RED), 0);
    lv_obj_set_style_border_width(forget_btn, 1, 0);
    lv_obj_add_event_cb(forget_btn, on_forget, LV_EVENT_ALL, NULL);
    bt_run("list", NULL);
    detail_refresh();
}

/* ---- Navigation ---- */

static void show(enum view v)
{
    view_reset(v);
    switch (v) {
    case VIEW_LIST:
        list_create_view();
        break;
    case VIEW_SCAN:
        scan_create_view();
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
    if (!bt_ui_active())
        return;
    switch (view) {
    case VIEW_LIST:
        list_refresh();
        break;
    case VIEW_SCAN:
        scan_refresh();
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
    lv_obj_set_style_bg_color(scr, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_remove_flag(scr, LV_OBJ_FLAG_SCROLLABLE);
    timer = lv_timer_create(poll_cb, BT_POLL_MS, NULL);
}

void bt_ui_open(void)
{
    back_scr = lv_screen_active();
    show(VIEW_LIST);
    lv_screen_load_anim(scr, LV_SCR_LOAD_ANIM_FADE_IN, 200, 0, false);
}

void bt_ui_close(void)
{
    stop_scan();
    lv_screen_load_anim(back_scr ? back_scr : home_scr, LV_SCR_LOAD_ANIM_FADE_IN, 200, 0, false);
}

bool bt_ui_active(void)
{
    return lv_screen_active() == scr;
}

bool bt_ui_working(void)
{
    switch (view) {
    case VIEW_SCAN:
        return bt_busy();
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
