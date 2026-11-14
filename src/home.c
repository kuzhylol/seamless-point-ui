#include "home.h"

#include <netinet/in.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// Public but not pulled in by lvgl.h
#include "src/misc/cache/instance/lv_image_cache.h"

#include "airplay.h"
#include "bt_ui.h"
#include "cover.h"
#include "font.h"
#include "grad.h"
#include "meta.h"
#include "net.h"
#include "theme.h"
#include "ui.h"

#define HOME_IFNAME "eth0"
#define HOME_POLL_MS 1000
// Metadata pipes are drained this often so shairport-sync never waits on them
#define HOME_META_MS 100

// Now playing view, top to bottom: cover with previous and next beside it, title, artist,
// progress bar with the times under it, play. Every part stays inside the 240 px circle.
#define NOW_COVER_BOX 112
#define NOW_COVER_Y (-38)
#define NOW_COVER_RADIUS 12
// Sender above the cover, one 12 px line: its corners stay inside r 120
#define NOW_HOST_Y (-103)
#define NOW_HOST_W 88
#define NOW_TITLE_Y 30
#define NOW_ARTIST_Y 47
#define NOW_BAR_Y 64
#define NOW_BAR_W 140
#define NOW_BAR_H 4
#define NOW_BAR_MAX 1000
// Elapsed under the bar's left end, remaining under its right end
#define NOW_TIME_Y 80
// New track text waits this long for its cover, the art is only resent when it changes
#define NOW_TEXT_WAIT_MS 2000
// Previous and next beside the cover, 8 px extra touch margin: 52 px targets
#define NOW_SIDE_DX 82
#define NOW_SIDE_SIZE 36
#define NOW_SIDE_PAD 8
// Filled play at the bottom, ends 116 px from the centre
#define NOW_PLAY_Y 92
#define NOW_PLAY_SIZE 48

// Idle content, moved up so the Bluetooth pill sits fully inside the circle
#define IDLE_NAME_Y (-6)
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
static lv_obj_t *elapsed_lbl;
static lv_obj_t *remain_lbl;
static lv_obj_t *title_lbl;
static lv_obj_t *artist_lbl;
static lv_obj_t *host_lbl;
// Sender text last set, the label's own text ends in dots when cut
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
    lv_obj_set_style_arc_color(a, lv_color_hex(TH_TEXT_2), LV_PART_MAIN);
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
    lv_obj_set_style_border_color(dot, lv_color_hex(TH_TEXT_2), 0);

    // From the centre ring down through both gaps
    lv_obj_remove_style_all(stem);
    lv_obj_set_size(stem, 6, MARK_OUTER / 2 - MARK_DOT / 2 + 2);
    lv_obj_align(stem, LV_ALIGN_TOP_MID, 0, 120 + MARK_Y + MARK_DOT / 2 - 1);
    lv_obj_set_style_radius(stem, 3, 0);
    lv_obj_set_style_bg_opa(stem, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(stem, lv_color_hex(TH_TEXT_2), 0);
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
        // The background glows in the cover's colour
        const struct grad_spot glow = { 0, -60, 200, grad_cover_tint(px, w, h), 100 };
        const lv_image_dsc_t *bg = grad_get(GRAD_NOW, &glow, 1);

        cover_dsc.header.w = (uint32_t)w;
        cover_dsc.header.h = (uint32_t)h;
        cover_dsc.header.stride = (uint32_t)w * 2;
        cover_dsc.data_size = (uint32_t)w * (uint32_t)h * 2;
        cover_dsc.data = px;
        lv_image_set_src(cover_img, &cover_dsc);
        lv_obj_set_style_bg_image_src(now_view, bg, 0);
        lv_obj_invalidate(now_view);
    }
}

// Only touch labels on change, setting the text restarts the scroll
static void label_sync(lv_obj_t *l, const char *text)
{
    lv_obj_set_flag(l, LV_OBJ_FLAG_HIDDEN, !*text);
    if (strcmp(lv_label_get_text(l), text))
        lv_label_set_text(l, text);
}

// m:ss, h:mm:ss from an hour
static void time_fmt(char *out, size_t n, const char *sign, int s)
{
    if (s < 0)
        s = 0;
    if (s >= 3600)
        snprintf(out, n, "%s%d:%02d:%02d", sign, s / 3600, s / 60 % 60, s % 60);
    else
        snprintf(out, n, "%s%d:%02d", sign, s / 60, s % 60);
}

static void now_update(void)
{
    const struct meta_now *n = meta_now();
    const char *sym;
    bool timed;
    int32_t v = 0;
    char el[16] = "", rem[16] = "";

    if (!n)
        return;
    // No bar and no times until the source tells the position and length
    timed = n->has_elapsed && n->duration > 0;
    lv_obj_set_flag(bar, LV_OBJ_FLAG_HIDDEN, !timed);
    if (timed) {
        double pos = meta_position(n);

        if (pos > n->duration)
            pos = n->duration;
        v = (int32_t)(pos / n->duration * NOW_BAR_MAX);
        time_fmt(el, sizeof(el), "", (int)pos);
        time_fmt(rem, sizeof(rem), "-", (int)(n->duration + 0.5) - (int)pos);
    }
    if (lv_bar_get_value(bar) != v)
        lv_bar_set_value(bar, v, LV_ANIM_OFF);
    label_sync(elapsed_lbl, el);
    label_sync(remain_lbl, rem);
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

static lv_obj_t *now_label(int32_t y, int32_t w, lv_color_t color)
{
    lv_obj_t *l = lv_label_create(now_view);

    lv_label_set_text(l, "");
    lv_obj_set_width(l, w);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_SCROLL_CIRCULAR);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(l, color, 0);
    // Song text comes in any language
    lv_obj_set_style_text_font(l, TH_FONT_SONG, 0);
    lv_obj_align(l, LV_ALIGN_CENTER, 0, y);
    lv_obj_add_flag(l, LV_OBJ_FLAG_HIDDEN);
    return l;
}

static lv_obj_t *ctrl_create(int32_t x, int32_t y, int32_t size, lv_color_t bg, uint32_t fg, const char *sym,
                             const char *cmd)
{
    lv_obj_t *b = th_pill(now_view, sym, size, size, x, y, bg, fg, on_remote, (void *)cmd);

    lv_obj_add_flag(b, LV_OBJ_FLAG_HIDDEN);
    return b;
}

static lv_obj_t *time_label(int32_t x, lv_align_t align)
{
    lv_obj_t *l = th_label(now_view, "", TH_FONT_CAPTION, TH_TEXT_2, 0, 0);

    lv_obj_align(l, align, x, NOW_TIME_Y);
    lv_obj_add_flag(l, LV_OBJ_FLAG_HIDDEN);
    return l;
}

static void now_create(void)
{
    lv_color_t side;

    // Over every screen, opaque, takes the presses: a tap closes it, a hold is a long hold
    now_view = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(now_view);
    lv_obj_set_size(now_view, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_bg_color(now_view, lv_color_hex(TH_BG), 0);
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

    // Track progress under the text
    bar = lv_bar_create(now_view);
    lv_obj_set_size(bar, NOW_BAR_W, NOW_BAR_H);
    lv_obj_align(bar, LV_ALIGN_CENTER, 0, NOW_BAR_Y);
    lv_obj_remove_flag(bar, LV_OBJ_FLAG_CLICKABLE);
    lv_bar_set_range(bar, 0, NOW_BAR_MAX);
    lv_obj_set_style_bg_color(bar, lv_color_hex(TH_SURFACE_HI), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_bg_color(bar, lv_color_hex(TH_PRIMARY), LV_PART_INDICATOR);
    lv_obj_add_flag(bar, LV_OBJ_FLAG_HIDDEN);
    // Ends level with the bar's ends
    elapsed_lbl = time_label(120 - NOW_BAR_W / 2, LV_ALIGN_LEFT_MID);
    remain_lbl = time_label(-(120 - NOW_BAR_W / 2), LV_ALIGN_RIGHT_MID);
    th_name(elapsed_lbl, "elapsed");
    th_name(remain_lbl, "remaining");

    title_lbl = now_label(NOW_TITLE_Y, 170, lv_color_hex(TH_TEXT));
    host_lbl = th_label(now_view, "", font_small(), TH_TEXT_2, 0, NOW_HOST_Y);
    lv_obj_set_size(host_lbl, NOW_HOST_W, lv_font_get_line_height(font_small()));
    lv_label_set_long_mode(host_lbl, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_add_flag(host_lbl, LV_OBJ_FLAG_HIDDEN);
    th_name(host_lbl, "sender");
    artist_lbl = now_label(NOW_ARTIST_Y, 150, lv_color_hex(TH_TEXT_2));

    // DACP remote control, shown when the source advertises it
    side = lv_color_mix(lv_color_white(), lv_color_hex(TH_BG), LV_OPA_10);
    ctrl_row[0] = ctrl_create(-NOW_SIDE_DX, NOW_COVER_Y, NOW_SIDE_SIZE, side, TH_TEXT, LV_SYMBOL_PREV, "previtem");
    ctrl_row[1] = ctrl_create(0, NOW_PLAY_Y, NOW_PLAY_SIZE, lv_color_hex(TH_PRIMARY), TH_ON_ACCENT, LV_SYMBOL_PAUSE,
                              "playpause");
    ctrl_row[2] = ctrl_create(NOW_SIDE_DX, NOW_COVER_Y, NOW_SIDE_SIZE, side, TH_TEXT, LV_SYMBOL_NEXT, "nextitem");
    lv_obj_set_ext_click_area(ctrl_row[0], NOW_SIDE_PAD);
    lv_obj_set_ext_click_area(ctrl_row[2], NOW_SIDE_PAD);
    play_lbl = lv_obj_get_child(ctrl_row[1], 0);
    lv_obj_set_style_text_font(play_lbl, TH_FONT_LABEL, 0);
    th_name(ctrl_row[0], "prev");
    th_name(ctrl_row[1], "play");
    th_name(ctrl_row[2], "next");
}

void home_init(lv_obj_t *pager)
{
    // Brand violet from the top left, AirPlay cyan from the bottom right
    static const struct grad_spot idle_glow[] = { { -70, -80, 170, TH_PRIMARY, 18 }, { 80, 90, 150, TH_AP2, 10 } };
    lv_obj_t *b;

    pager_scr = pager;
    scr = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(scr, lv_color_hex(TH_BG), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_image_src(scr, grad_get(GRAD_IDLE, idle_glow, 2), 0);
    lv_obj_remove_flag(scr, LV_OBJ_FLAG_SCROLLABLE);

    // Idle content. Presses bubble to scr.
    content = lv_obj_create(scr);
    lv_obj_remove_style_all(content);
    lv_obj_set_size(content, LV_PCT(100), LV_PCT(100));
    lv_obj_remove_flag(content, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(content, LV_OBJ_FLAG_EVENT_BUBBLE);

    now_create();

    mark_create();
    th_label(content, "Seamless Point", TH_FONT_TITLE, TH_TEXT, 0, IDLE_NAME_Y);
    ip_lbl = th_label(content, "", TH_FONT_BODY, TH_TEXT_2, 0, IDLE_IP_Y);

    // Both buttons stay inside the circle at their height, the margins must not overlap
    b = th_pill(content, "", 124, 30, 0, IDLE_DEVICES_Y, lv_color_hex(TH_PRIMARY), TH_ON_ACCENT, on_devices, NULL);
    lv_obj_set_ext_click_area(b, IDLE_PILL_PAD);
    th_name(b, "devices");
    btn_lbl = lv_obj_get_child(b, 0);
    b = th_pill(content, LV_SYMBOL_BLUETOOTH " Bluetooth", 124, 32, 0, IDLE_BT_Y, lv_color_hex(TH_SURFACE_HI),
                TH_TEXT, on_bluetooth, NULL);
    lv_obj_set_ext_click_area(b, IDLE_PILL_PAD);
    th_name(b, "bluetooth");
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
    // A device just picked with meta_select() shows its own cover at once
    if (on)
        cover_update();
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
