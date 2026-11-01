#include "home.h"

#include <netinet/in.h>

#include <stdlib.h>

// Public but not pulled in by lvgl.h
#include "src/misc/cache/instance/lv_image_cache.h"

#include "airplay.h"
#include "bt_ui.h"
#include "cover.h"
#include "meta.h"
#include "net.h"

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
// A tap on the cover shows the idle content this long
#define HOME_PEEK_MS 10000
#define HOME_COVER_SIZE 240

// Logo mark: two rings open at the bottom, a small centre ring and a stem
#define MARK_Y (-50)
#define MARK_OUTER 84
#define MARK_INNER 52
#define MARK_RING_W 8
#define MARK_DOT 18
#define MARK_GAP 28

static lv_obj_t *pager_scr;
static lv_obj_t *scr;
static lv_obj_t *content;
static lv_obj_t *cover_img;
static lv_obj_t *ip_lbl;
static lv_obj_t *btn_lbl;
static lv_timer_t *timer;
static struct airplay_dev devs[AIRPLAY_DEV_MAX];
static int ndevs;
static uint32_t last_refresh;
static uint32_t peek_at;
static unsigned cover_serial;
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

    if (n == 1)
        lv_label_set_text(btn_lbl, "1 device  " LV_SYMBOL_RIGHT);
    else if (n > 1)
        lv_label_set_text_fmt(btn_lbl, "%d devices  " LV_SYMBOL_RIGHT, n);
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

    if (s == cover_serial)
        return;
    cover_serial = s;
    px = data ? cover_decode(data, len, HOME_COVER_SIZE) : NULL;
    // Detach first so LVGL never draws a freed buffer
    lv_image_set_src(cover_img, NULL);
    lv_image_cache_drop(&cover_dsc);
    free(cover_px);
    cover_px = px;
    if (px) {
        cover_dsc.data = px;
        lv_image_set_src(cover_img, &cover_dsc);
    }
}

static void poll_cb(lv_timer_t *t)
{
    bool show_cover;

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

    show_cover = cover_px && lv_tick_elaps(peek_at) > HOME_PEEK_MS;
    if (show_cover == lv_obj_has_flag(cover_img, LV_OBJ_FLAG_HIDDEN)) {
        lv_obj_set_flag(cover_img, LV_OBJ_FLAG_HIDDEN, !show_cover);
        lv_obj_set_flag(content, LV_OBJ_FLAG_HIDDEN, show_cover);
    }
}

static void on_cover_tap(lv_event_t *e)
{
    (void)e;
    peek_at = lv_tick_get();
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

static lv_obj_t *pill(int32_t w, int32_t h, int32_t y, lv_event_cb_t cb, lv_obj_t **lbl)
{
    lv_obj_t *b = lv_button_create(content);

    lv_obj_set_size(b, w, h);
    lv_obj_align(b, LV_ALIGN_CENTER, 0, y);
    lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(HOME_COLOR_BTN), 0);
    lv_obj_set_style_shadow_width(b, 0, 0);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, NULL);
    *lbl = lv_label_create(b);
    lv_obj_set_style_text_color(*lbl, lv_color_hex(HOME_COLOR_LOGO), 0);
    lv_obj_center(*lbl);
    return b;
}

void home_init(lv_obj_t *pager)
{
    lv_obj_t *bt_lbl;

    pager_scr = pager;
    scr = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(scr, lv_color_hex(HOME_COLOR_BG), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_remove_flag(scr, LV_OBJ_FLAG_SCROLLABLE);

    // Normal idle content, hidden while a cover is shown. Presses bubble to scr.
    content = lv_obj_create(scr);
    lv_obj_remove_style_all(content);
    lv_obj_set_size(content, LV_PCT(100), LV_PCT(100));
    lv_obj_remove_flag(content, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(content, LV_OBJ_FLAG_EVENT_BUBBLE);

    cover_dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    cover_dsc.header.cf = LV_COLOR_FORMAT_RGB565;
    cover_dsc.header.w = HOME_COVER_SIZE;
    cover_dsc.header.h = HOME_COVER_SIZE;
    cover_dsc.header.stride = HOME_COVER_SIZE * 2;
    cover_dsc.data_size = HOME_COVER_SIZE * HOME_COVER_SIZE * 2;
    cover_img = lv_image_create(scr);
    lv_obj_set_size(cover_img, HOME_COVER_SIZE, HOME_COVER_SIZE);
    lv_obj_center(cover_img);
    lv_obj_add_flag(cover_img, LV_OBJ_FLAG_HIDDEN | LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_EVENT_BUBBLE);
    lv_obj_add_event_cb(cover_img, on_cover_tap, LV_EVENT_SHORT_CLICKED, NULL);
    // No peek pending at boot
    peek_at = lv_tick_get() - HOME_PEEK_MS - 1;

    mark_create();
    label_at("Seamless Point", lv_color_hex(HOME_COLOR_LOGO), HOME_FONT_BIG, 12);
    ip_lbl = label_at("", lv_color_hex(HOME_COLOR_DIM), LV_FONT_DEFAULT, 37);

    // Both buttons stay inside the circle at their height
    pill(124, 30, 64, on_devices, &btn_lbl);
    pill(112, 28, 97, on_bluetooth, &bt_lbl);
    lv_label_set_text(bt_lbl, LV_SYMBOL_BLUETOOTH " Bluetooth");
    // Long press anywhere also opens Bluetooth
    lv_obj_add_event_cb(scr, on_bluetooth, LV_EVENT_LONG_PRESSED, NULL);

    ndevs = airplay_devices(devs, AIRPLAY_DEV_MAX);
    last_refresh = lv_tick_get();
    refresh();
    timer = lv_timer_create(poll_cb, HOME_META_MS, NULL);
    lv_screen_load(scr);
}

void home_show(void)
{
    if (!home_active())
        lv_screen_load_anim(scr, LV_SCR_LOAD_ANIM_FADE_IN, 300, 0, false);
}

void home_back(void)
{
    if (!home_active())
        lv_screen_load_anim(scr, LV_SCR_LOAD_ANIM_MOVE_RIGHT, 250, 0, false);
}

bool home_active(void)
{
    return lv_screen_active() == scr;
}
