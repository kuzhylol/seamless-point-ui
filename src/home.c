#include "home.h"

#include <netinet/in.h>

#include <stdlib.h>
#include <string.h>

// Public but not pulled in by lvgl.h
#include "src/misc/cache/instance/lv_image_cache.h"

#include "airplay.h"
#include "bt_ui.h"
#include "cover.h"
#include "font.h"
#include "meta.h"
#include "net.h"
#include "ui.h"

#if LV_FONT_MONTSERRAT_24
#define HOME_FONT_BIG (&lv_font_montserrat_24)
#else
#define HOME_FONT_BIG LV_FONT_DEFAULT
#endif

// Brand colours from the logo
#define HOME_COLOR_BG 0x10151c
#define HOME_COLOR_LOGO 0xa3a3a3
#define HOME_COLOR_DIM 0x6b7480
#define HOME_COLOR_BTN 0x1f2731
#define HOME_IFNAME "eth0"
#define HOME_POLL_MS 1000
// Metadata pipes are drained this often so shairport-sync never waits on them
#define HOME_META_MS 100

// Now playing view, top to bottom: cover, progress bar, title, artist, controls.
// Every part stays inside the 240 px circle.
#define NOW_COVER_BOX 112
#define NOW_COVER_Y (-32)
#define NOW_COVER_RADIUS 12
// 12 px below the cover's bottom edge (y 24)
#define NOW_BAR_Y 38
#define NOW_BAR_W 150
#define NOW_BAR_H 4
#define NOW_BAR_MAX 1000
#define NOW_TITLE_Y 52
#define NOW_ARTIST_Y 68
// Round buttons: the outer ones end 119 px from the centre
#define NOW_CTRL_Y 95
// New track text waits this long for its cover, the art is only resent when it changes
#define NOW_TEXT_WAIT_MS 2000
#define NOW_CTRL_DX 44
#define NOW_CTRL_SIZE 28
#define NOW_PLAY_SIZE 34
// Extra touch margin, the control gaps are 13 px
#define NOW_CTRL_PAD 6

// Idle content, moved up so the Bluetooth pill sits fully inside the circle
#define IDLE_NAME_Y (-4)
#define IDLE_IP_Y 20
#define IDLE_DEVICES_Y 46
#define IDLE_BT_Y 86
// The pills are 9 px apart
#define IDLE_PILL_PAD 4

// Logo mark: two rings open at the bottom, a small centre ring and a stem
#define MARK_Y (-66)
#define MARK_OUTER 84
#define MARK_INNER 52
#define MARK_RING_W 8
#define MARK_DOT 18
#define MARK_GAP 28

static lv_obj_t *pager_scr;
static lv_obj_t *scr;
static lv_obj_t *content;
static lv_obj_t *now_view;
static lv_obj_t *cover_img;
static lv_obj_t *bar;
static lv_obj_t *title_lbl;
static lv_obj_t *artist_lbl;
static lv_obj_t *ctrl_row[3];
static lv_obj_t *play_lbl;
static lv_obj_t *ip_lbl;
static lv_obj_t *btn_lbl;
static lv_timer_t *timer;
static struct airplay_dev devs[AIRPLAY_DEV_MAX];
static int ndevs;
static uint32_t last_refresh;
// The cover overlay is wanted, it shows while a cover exists
static bool cover_on;
static unsigned cover_serial;
// Cover serial when the text was last shown, and since when newer text waits
static unsigned text_cover_serial;
static uint32_t text_wait_at;
static bool text_waiting;
static uint8_t *cover_px;
static lv_image_dsc_t cover_dsc;

static void ring_create(int32_t size, int32_t width, int32_t gap)
{
    lv_obj_t *a = lv_arc_create(content);

    lv_obj_set_size(a, size, size);
    lv_obj_align(a, LV_ALIGN_CENTER, 0, MARK_Y);
    // 90 degrees is the bottom, leave the gap there
    lv_arc_set_bg_angles(a, 90 + gap / 2, 90 - gap / 2);
    lv_obj_remove_flag(a, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_arc_width(a, width, LV_PART_MAIN);
    lv_obj_set_style_arc_color(a, lv_color_hex(HOME_COLOR_LOGO), LV_PART_MAIN);
    lv_obj_set_style_arc_rounded(a, true, LV_PART_MAIN);
    lv_obj_set_style_arc_opa(a, LV_OPA_TRANSP, LV_PART_INDICATOR);
    lv_obj_set_style_opa(a, LV_OPA_TRANSP, LV_PART_KNOB);
}

static void mark_create(void)
{
    lv_obj_t *dot = lv_obj_create(content);
    lv_obj_t *stem = lv_obj_create(content);

    ring_create(MARK_OUTER, MARK_RING_W, MARK_GAP);
    ring_create(MARK_INNER, MARK_RING_W - 1, MARK_GAP + 10);

    lv_obj_remove_style_all(dot);
    lv_obj_set_size(dot, MARK_DOT, MARK_DOT);
    lv_obj_align(dot, LV_ALIGN_CENTER, 0, MARK_Y);
    lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_border_width(dot, 5, 0);
    lv_obj_set_style_border_color(dot, lv_color_hex(HOME_COLOR_LOGO), 0);

    // From the centre ring down through both gaps
    lv_obj_remove_style_all(stem);
    lv_obj_set_size(stem, 6, MARK_OUTER / 2 - MARK_DOT / 2 + 2);
    lv_obj_align(stem, LV_ALIGN_TOP_MID, 0, 120 + MARK_Y + MARK_DOT / 2 - 1);
    lv_obj_set_style_radius(stem, 3, 0);
    lv_obj_set_style_bg_opa(stem, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(stem, lv_color_hex(HOME_COLOR_LOGO), 0);
}

static lv_obj_t *label_at(const char *text, lv_color_t color, const lv_font_t *font, int32_t y)
{
    lv_obj_t *l = lv_label_create(content);

    lv_label_set_text(l, text);
    lv_obj_set_style_text_color(l, color, 0);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_align(l, LV_ALIGN_CENTER, 0, y);
    return l;
}

static void refresh(void)
{
    char ip[INET_ADDRSTRLEN];
    int n = ndevs;

    if (net_ipv4(HOME_IFNAME, ip, sizeof(ip)))
        lv_label_set_text_fmt(ip_lbl, "IP  %s", ip);
    else
        lv_label_set_text(ip_lbl, "No network");

    // A note in front while anyone streams to a device over AirPlay
    bool on_air = false;

    for (int i = 0; i < n; i++)
        on_air |= devs[i].clients > 0;
    if (n == 1)
        lv_label_set_text_fmt(btn_lbl, "%s1 device  " LV_SYMBOL_RIGHT, on_air ? LV_SYMBOL_AUDIO " " : "");
    else if (n > 1)
        lv_label_set_text_fmt(btn_lbl, "%s%d devices  " LV_SYMBOL_RIGHT, on_air ? LV_SYMBOL_AUDIO " " : "", n);
    else
        lv_label_set_text(btn_lbl, "Devices  " LV_SYMBOL_RIGHT);
}

// Decode a new cover into cover_dsc, or drop it when nothing plays
static void cover_update(void)
{
    size_t len;
    unsigned s;
    const uint8_t *data = meta_cover(&len, &s);
    uint8_t *px;
    int w = 0, h = 0;

    if (s == cover_serial)
        return;
    cover_serial = s;
    px = data ? cover_decode(data, len, NOW_COVER_BOX, &w, &h) : NULL;
    // Detach first so LVGL never draws a freed buffer
    lv_image_set_src(cover_img, NULL);
    lv_image_cache_drop(&cover_dsc);
    free(cover_px);
    cover_px = px;
    if (px) {
        cover_dsc.header.w = (uint32_t)w;
        cover_dsc.header.h = (uint32_t)h;
        cover_dsc.header.stride = (uint32_t)w * 2;
        cover_dsc.data_size = (uint32_t)w * (uint32_t)h * 2;
        cover_dsc.data = px;
        lv_image_set_src(cover_img, &cover_dsc);
    }
}

// Only touch labels on change, setting the text restarts the scroll
static void label_sync(lv_obj_t *l, const char *text)
{
    lv_obj_set_flag(l, LV_OBJ_FLAG_HIDDEN, !*text);
    if (strcmp(lv_label_get_text(l), text))
        lv_label_set_text(l, text);
}

static void now_update(void)
{
    const struct meta_now *n = meta_now();
    const char *sym;
    int32_t v = 0;

    if (!n)
        return;
    // No bar until the source tells the position and length
    lv_obj_set_flag(bar, LV_OBJ_FLAG_HIDDEN, !n->has_elapsed || n->duration <= 0);
    if (n->has_elapsed && n->duration > 0)
        v = (int32_t)(meta_position(n) / n->duration * NOW_BAR_MAX);
    if (lv_bar_get_value(bar) != v)
        lv_bar_set_value(bar, v, LV_ANIM_OFF);
    // A new cover first, then its text
    if (strcmp(lv_label_get_text(title_lbl), n->title) || strcmp(lv_label_get_text(artist_lbl), n->artist)) {
        if (!text_waiting) {
            text_waiting = true;
            text_wait_at = lv_tick_get();
        }
        if (cover_serial != text_cover_serial || lv_tick_elaps(text_wait_at) >= NOW_TEXT_WAIT_MS) {
            label_sync(title_lbl, n->title);
            label_sync(artist_lbl, n->artist);
            text_cover_serial = cover_serial;
            text_waiting = false;
        }
    } else {
        text_waiting = false;
        text_cover_serial = cover_serial;
    }
    for (int i = 0; i < 3; i++)
        lv_obj_set_flag(ctrl_row[i], LV_OBJ_FLAG_HIDDEN, !n->remote);
    sym = n->paused ? LV_SYMBOL_PLAY : LV_SYMBOL_PAUSE;
    if (strcmp(lv_label_get_text(play_lbl), sym))
        lv_label_set_text(play_lbl, sym);
}

// Now playing overlay on LVGL's top layer, above whatever screen is loaded
static void view_update(void)
{
    bool show_now = cover_on && cover_px;

    if (show_now == lv_obj_has_flag(now_view, LV_OBJ_FLAG_HIDDEN))
        lv_obj_set_flag(now_view, LV_OBJ_FLAG_HIDDEN, !show_now);
}

static void poll_cb(lv_timer_t *t)
{
    (void)t;
    if (lv_tick_elaps(last_refresh) >= HOME_POLL_MS) {
        last_refresh = lv_tick_get();
        ndevs = airplay_devices(devs, AIRPLAY_DEV_MAX);
        if (home_active())
            refresh();
    }
    // Drained on every screen, a full pipe stalls the writer
    meta_poll(devs, ndevs);
    cover_update();
    now_update();
    view_update();
}

// A tap closes the overlay and shows the device screen under it
static void on_cover_tap(lv_event_t *e)
{
    (void)e;
    home_cover_show(false);
}

static void on_remote(lv_event_t *e)
{
    meta_remote(lv_event_get_user_data(e));
}

static void on_devices(lv_event_t *e)
{
    (void)e;
    lv_screen_load_anim(pager_scr, LV_SCR_LOAD_ANIM_MOVE_LEFT, 250, 0, false);
}

static void on_bluetooth(lv_event_t *e)
{
    (void)e;
    bt_ui_open();
}

static void on_hold(lv_event_t *e)
{
    (void)e;
    ui_long_hold();
}

static lv_obj_t *pill(int32_t w, int32_t h, int32_t y, lv_event_cb_t cb, lv_obj_t **lbl)
{
    lv_obj_t *b = lv_button_create(content);

    lv_obj_set_size(b, w, h);
    lv_obj_align(b, LV_ALIGN_CENTER, 0, y);
    lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(HOME_COLOR_BTN), 0);
    lv_obj_set_style_shadow_width(b, 0, 0);
    lv_obj_set_ext_click_area(b, IDLE_PILL_PAD);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, NULL);
    *lbl = lv_label_create(b);
    lv_obj_set_style_text_color(*lbl, lv_color_hex(HOME_COLOR_LOGO), 0);
    lv_obj_center(*lbl);
    return b;
}

static lv_obj_t *now_label(int32_t y, int32_t w, lv_color_t color)
{
    lv_obj_t *l = lv_label_create(now_view);

    lv_label_set_text(l, "");
    lv_obj_set_width(l, w);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_SCROLL_CIRCULAR);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(l, color, 0);
    // Song text comes in any language
    lv_obj_set_style_text_font(l, font_text(), 0);
    lv_obj_align(l, LV_ALIGN_CENTER, 0, y);
    lv_obj_add_flag(l, LV_OBJ_FLAG_HIDDEN);
    return l;
}

static lv_obj_t *ctrl_create(int32_t x, int32_t size, const char *sym, const char *cmd)
{
    lv_obj_t *b = lv_button_create(now_view);
    lv_obj_t *l = lv_label_create(b);

    lv_obj_set_size(b, size, size);
    lv_obj_align(b, LV_ALIGN_CENTER, x, NOW_CTRL_Y);
    lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(HOME_COLOR_BTN), 0);
    lv_obj_set_style_shadow_width(b, 0, 0);
    lv_obj_set_style_pad_all(b, 0, 0);
    lv_obj_set_ext_click_area(b, NOW_CTRL_PAD);
    lv_obj_add_event_cb(b, on_remote, LV_EVENT_CLICKED, (void *)cmd);
    lv_obj_add_flag(b, LV_OBJ_FLAG_HIDDEN);
    lv_label_set_text(l, sym);
    lv_obj_set_style_text_color(l, lv_color_hex(HOME_COLOR_LOGO), 0);
    lv_obj_center(l);
    return b;
}

static void now_create(void)
{
    // Over every screen, opaque, takes the presses: a tap closes it, a hold is a long hold
    now_view = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(now_view);
    lv_obj_set_size(now_view, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_bg_color(now_view, lv_color_hex(HOME_COLOR_BG), 0);
    lv_obj_set_style_bg_opa(now_view, LV_OPA_COVER, 0);
    lv_obj_remove_flag(now_view, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(now_view, LV_OBJ_FLAG_HIDDEN | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(now_view, on_cover_tap, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_add_event_cb(now_view, on_hold, LV_EVENT_LONG_PRESSED, NULL);

    // Cover in the middle, scaled to fit NOW_COVER_BOX with its aspect ratio
    cover_dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    cover_dsc.header.cf = LV_COLOR_FORMAT_RGB565;
    cover_img = lv_image_create(now_view);
    lv_obj_align(cover_img, LV_ALIGN_CENTER, 0, NOW_COVER_Y);
    // LVGL clips the image to its radius when drawing
    lv_obj_set_style_radius(cover_img, NOW_COVER_RADIUS, 0);
    lv_obj_set_style_clip_corner(cover_img, true, 0);

    // Track progress right under the cover
    bar = lv_bar_create(now_view);
    lv_obj_set_size(bar, NOW_BAR_W, NOW_BAR_H);
    lv_obj_align(bar, LV_ALIGN_CENTER, 0, NOW_BAR_Y);
    lv_obj_remove_flag(bar, LV_OBJ_FLAG_CLICKABLE);
    lv_bar_set_range(bar, 0, NOW_BAR_MAX);
    lv_obj_set_style_bg_color(bar, lv_color_hex(HOME_COLOR_BTN), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_bg_color(bar, lv_color_hex(HOME_COLOR_LOGO), LV_PART_INDICATOR);
    lv_obj_add_flag(bar, LV_OBJ_FLAG_HIDDEN);

    title_lbl = now_label(NOW_TITLE_Y, 170, lv_color_white());
    artist_lbl = now_label(NOW_ARTIST_Y, 150, lv_color_hex(HOME_COLOR_DIM));

    // DACP remote control, shown when the source advertises it
    ctrl_row[0] = ctrl_create(-NOW_CTRL_DX, NOW_CTRL_SIZE, LV_SYMBOL_PREV, "previtem");
    ctrl_row[1] = ctrl_create(0, NOW_PLAY_SIZE, LV_SYMBOL_PAUSE, "playpause");
    ctrl_row[2] = ctrl_create(NOW_CTRL_DX, NOW_CTRL_SIZE, LV_SYMBOL_NEXT, "nextitem");
    play_lbl = lv_obj_get_child(ctrl_row[1], 0);
}

void home_init(lv_obj_t *pager)
{
    lv_obj_t *bt_lbl;

    pager_scr = pager;
    scr = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(scr, lv_color_hex(HOME_COLOR_BG), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_remove_flag(scr, LV_OBJ_FLAG_SCROLLABLE);

    // Idle content. Presses bubble to scr.
    content = lv_obj_create(scr);
    lv_obj_remove_style_all(content);
    lv_obj_set_size(content, LV_PCT(100), LV_PCT(100));
    lv_obj_remove_flag(content, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(content, LV_OBJ_FLAG_EVENT_BUBBLE);

    now_create();

    mark_create();
    label_at("Seamless Point", lv_color_hex(HOME_COLOR_LOGO), HOME_FONT_BIG, IDLE_NAME_Y);
    ip_lbl = label_at("", lv_color_hex(HOME_COLOR_DIM), LV_FONT_DEFAULT, IDLE_IP_Y);

    // Both buttons stay inside the circle at their height
    pill(124, 30, IDLE_DEVICES_Y, on_devices, &btn_lbl);
    pill(124, 32, IDLE_BT_Y, on_bluetooth, &bt_lbl);
    lv_label_set_text(bt_lbl, LV_SYMBOL_BLUETOOTH " Bluetooth");
    // Long press anywhere also opens Bluetooth
    lv_obj_add_event_cb(scr, on_hold, LV_EVENT_LONG_PRESSED, NULL);

    ndevs = airplay_devices(devs, AIRPLAY_DEV_MAX);
    last_refresh = lv_tick_get();
    refresh();
    timer = lv_timer_create(poll_cb, HOME_META_MS, NULL);
    lv_screen_load(scr);
}

// The idle screen itself, never under the cover
static void load(lv_screen_load_anim_t anim, uint32_t ms)
{
    home_cover_show(false);
    if (home_active())
        return;
    lv_screen_load_anim(scr, anim, ms, 0, false);
}

void home_show(void)
{
    load(LV_SCR_LOAD_ANIM_FADE_IN, 300);
}

void home_back(lv_dir_t swipe)
{
    load(swipe == LV_DIR_LEFT ? LV_SCR_LOAD_ANIM_MOVE_LEFT : LV_SCR_LOAD_ANIM_MOVE_RIGHT, 250);
}

void home_cover_show(bool on)
{
    cover_on = on;
    view_update();
}

bool home_cover_visible(void)
{
    return !lv_obj_has_flag(now_view, LV_OBJ_FLAG_HIDDEN);
}

bool home_has_cover(void)
{
    return cover_px != NULL;
}

bool home_active(void)
{
    return lv_screen_active() == scr;
}
