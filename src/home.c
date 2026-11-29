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
// Previous and next at the far left and right of the glass, 4 px extra touch margin.
// A circle of radius 28 at (88, -20) ends 118 px from the centre, inside the 240 px panel.
#define NOW_SIDE_DX 88
#define NOW_SIDE_Y (-20)
#define NOW_SIDE_SIZE 56
#define NOW_SIDE_PAD 4
// The cover may vanish this long between two tracks before the overlay hides
#define NOW_GONE_MS 3000
// Filled play at the bottom, centred under the bar (its top is 14 px below the bar), corners
// 115 px from the centre. Touch margin below.
#define NOW_PLAY_Y 96
#define NOW_PLAY_SIZE 36
#define NOW_PLAY_PAD 6
// The bar and the times stay up this long when a new track has no position yet
#define NOW_TIMED_GRACE_MS 3000

// The cover overlay fades in over this long, it closes at once
#define NOW_FADE_MS 200

// Idle content, the logo, name, IP and the two round buttons centred on the display as one group
#define IDLE_NAME_Y (-8)
#define IDLE_IP_Y 14
#define ETH_W 12
#define ETH_BODY_H 9
#define ETH_LINE 2
#define ETH_PINS 3
#define ETH_PIN_W 1
#define ETH_PIN_H 3
#define ETH_PIN_GAP 2
#define ETH_NECK_W 6
#define ETH_NECK_H 2
#define ETH_CABLE_W 2
#define ETH_CABLE_H 4
#define ETH_TEXT_GAP 6
// Round buttons 16 px apart, centres 58 px below the middle, ends at r 96
#define IDLE_BTN_D 60
#define IDLE_BTN_DX 38
#define IDLE_BTN_Y 58
#define IDLE_BTN_PAD 4
#define IDLE_SHADOW_W 12
#define IDLE_SHADOW_Y 4
#define IDLE_SHADOW_PRESSED_Y 1
#define IDLE_RING_W 3

// Logo mark: a full ring, an open ring with round ends and a solid dot, one flat grey
#define MARK_Y (-60)
#define MARK_OUTER 76
#define MARK_MID 44
#define MARK_RING_W 7
#define MARK_DOT 16
// Angle between the arc ends of the middle ring, the round caps leave a 12 px chord between their tips
#define MARK_GAP 62
#define MARK_COLOR 0xB8B8B0
// A sender without cover art: the logo and its name instead of the cover and the controls
#define BARE_MARK_Y 0
#define SPLASH_MS 1500
#define SPLASH_FADE_MS 400
#define BARE_CONN_Y 62
#define BARE_CONN_TEXT_W 150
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
// The cover with the track and the controls, or the logo with the sender's name
static lv_obj_t *play_box;
static lv_obj_t *bare_box;
static lv_obj_t *bare_conn;
// Sender text last set, the label's own text ends in dots when cut
static lv_obj_t *ctrl_row[3];
static lv_obj_t *play_lbl;
static lv_obj_t *ip_lbl;
static lv_obj_t *eth_icon;
static lv_obj_t *dev_btn;
static lv_obj_t *bt_btn;
static lv_timer_t *timer;
static struct airplay_dev devs[AIRPLAY_DEV_MAX];
static int ndevs;
static uint32_t last_refresh;
// The cover overlay is wanted, it shows while a cover exists
static bool cover_on;
// Opened by home_cover_open() without a cover yet
static bool cover_bare;
static unsigned cover_serial;
// Cover serial when the text was last shown, and since when newer text waits
static unsigned text_cover_serial;
static uint32_t text_wait_at;
static bool text_waiting;
static uint8_t *cover_px;
static lv_image_dsc_t cover_dsc;
// The overlay is wanted, it may still be fading in
static bool now_shown;
// Since when the cover is gone while the old one still shows, 0 when it is not
static uint32_t gone_at;
// Since when the source tells no position and length, 0 while it does
static uint32_t untimed_at;

static lv_obj_t *eth_part(lv_obj_t *parent, int32_t w, int32_t h, lv_align_t align, int32_t x, int32_t y)
{
    lv_obj_t *o = lv_obj_create(parent);

    lv_obj_remove_style_all(o);
    lv_obj_set_size(o, w, h);
    lv_obj_align(o, align, x, y);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(o, lv_color_hex(TH_DANGER), 0);
    return o;
}
static lv_obj_t *eth_create(lv_obj_t *parent, int32_t y)
{
    lv_obj_t *row = lv_obj_create(parent);
    lv_obj_t *box = lv_obj_create(row);
    lv_obj_t *body;

    lv_obj_remove_style_all(row);
    lv_obj_set_size(row, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(row, ETH_TEXT_GAP, 0);
    lv_obj_align(row, LV_ALIGN_CENTER, 0, y);
    lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_style_all(box);
    lv_obj_set_size(box, ETH_W, ETH_BODY_H + ETH_NECK_H + ETH_CABLE_H);
    lv_obj_remove_flag(box, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    body = lv_obj_create(box);
    lv_obj_remove_style_all(body);
    lv_obj_set_size(body, ETH_W, ETH_BODY_H);
    lv_obj_align(body, LV_ALIGN_TOP_MID, 0, 0);
    lv_obj_set_style_radius(body, ETH_LINE, 0);
    lv_obj_set_style_border_width(body, ETH_LINE, 0);
    lv_obj_set_style_border_color(body, lv_color_hex(TH_DANGER), 0);
    lv_obj_set_style_border_opa(body, LV_OPA_COVER, 0);
    lv_obj_remove_flag(body, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    for (int i = 0; i < ETH_PINS; i++)
        eth_part(body, ETH_PIN_W, ETH_PIN_H, LV_ALIGN_TOP_MID, (2 * i - (ETH_PINS - 1)) * ETH_PIN_GAP / 2,
                 ETH_LINE);
    eth_part(box, ETH_NECK_W, ETH_NECK_H, LV_ALIGN_TOP_MID, 0, ETH_BODY_H);
    eth_part(box, ETH_CABLE_W, ETH_CABLE_H, LV_ALIGN_TOP_MID, 0, ETH_BODY_H + ETH_NECK_H);
    th_label(row, "Disconnected", font_body(), TH_DANGER, 0, 0);
    lv_obj_add_flag(row, LV_OBJ_FLAG_HIDDEN);
    return row;
}
static void raise_btn(lv_obj_t *b, uint32_t color)
{
    lv_color_t c = lv_color_hex(color);

    lv_obj_set_style_bg_color(b, lv_color_lighten(c, LV_OPA_20), 0);
    lv_obj_set_style_bg_grad_color(b, lv_color_darken(c, LV_OPA_40), 0);
    lv_obj_set_style_bg_grad_dir(b, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_shadow_width(b, IDLE_SHADOW_W, 0);
    lv_obj_set_style_shadow_offset_y(b, IDLE_SHADOW_Y, 0);
    lv_obj_set_style_shadow_color(b, lv_color_black(), 0);
    lv_obj_set_style_shadow_opa(b, LV_OPA_70, 0);
    lv_obj_set_style_shadow_offset_y(b, IDLE_SHADOW_PRESSED_Y, LV_STATE_PRESSED);
    lv_obj_set_style_bg_grad_color(b, c, LV_STATE_PRESSED);
}
static void mark_create(lv_obj_t *parent, int32_t y)
{
    lv_obj_t *outer = lv_obj_create(parent);
    lv_obj_t *mid = lv_arc_create(parent);
    lv_obj_t *dot = lv_obj_create(parent);
    lv_obj_remove_style_all(outer);
    lv_obj_set_size(outer, MARK_OUTER, MARK_OUTER);
    lv_obj_align(outer, LV_ALIGN_CENTER, 0, y);
    lv_obj_set_style_radius(outer, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_border_width(outer, MARK_RING_W, 0);
    lv_obj_set_style_border_color(outer, lv_color_hex(MARK_COLOR), 0);
    lv_obj_remove_flag(outer, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(mid, MARK_MID, MARK_MID);
    lv_obj_align(mid, LV_ALIGN_CENTER, 0, y);
    // 90 degrees is the bottom, leave the gap there
    lv_arc_set_bg_angles(mid, 90 + MARK_GAP / 2, 90 - MARK_GAP / 2);
    lv_obj_remove_flag(mid, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_arc_width(mid, MARK_RING_W, LV_PART_MAIN);
    lv_obj_set_style_arc_color(mid, lv_color_hex(MARK_COLOR), LV_PART_MAIN);
    lv_obj_set_style_arc_rounded(mid, true, LV_PART_MAIN);
    lv_obj_set_style_arc_opa(mid, LV_OPA_TRANSP, LV_PART_INDICATOR);
    lv_obj_set_style_opa(mid, LV_OPA_TRANSP, LV_PART_KNOB);
    lv_obj_remove_style_all(dot);
    lv_obj_set_size(dot, MARK_DOT, MARK_DOT);
    lv_obj_align(dot, LV_ALIGN_CENTER, 0, y);
    lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(dot, lv_color_hex(MARK_COLOR), 0);
}
static void refresh(void)
{
    char ip[INET_ADDRSTRLEN];
    int n = ndevs;
    bool up = net_link(HOME_IFNAME) && net_ipv4(HOME_IFNAME, ip, sizeof(ip));

    if (lv_obj_has_flag(ip_lbl, LV_OBJ_FLAG_HIDDEN) == up) {
        lv_obj_set_flag(ip_lbl, LV_OBJ_FLAG_HIDDEN, !up);
        lv_obj_set_flag(eth_icon, LV_OBJ_FLAG_HIDDEN, up);
    }
    if (up)
        lv_label_set_text_fmt(ip_lbl, "IP  %s", ip);

    // An accent ring while there is a device to play on, with or without a sender
    bool bt_on = false;
    int32_t ring = 0;
    int32_t bt_ring = 0;

    for (int i = 0; i < n; i++)
        bt_on |= devs[i].bt;
    if (n > 0)
        ring = IDLE_RING_W;
    if (lv_obj_get_style_border_width(dev_btn, 0) != ring)
        lv_obj_set_style_border_width(dev_btn, ring, 0);
    // The same ring on Bluetooth while a speaker is connected
    if (bt_on)
        bt_ring = IDLE_RING_W;
    if (lv_obj_get_style_border_width(bt_btn, 0) != bt_ring)
        lv_obj_set_style_border_width(bt_btn, bt_ring, 0);
}
// Detach first so LVGL never draws a freed buffer
static void cover_drop(void)
{
    lv_image_set_src(cover_img, NULL);
    lv_image_cache_drop(&cover_dsc);
    free(cover_px);
    cover_px = NULL;
    gone_at = 0;
    // No glow of an earlier cover behind an empty art area
    lv_obj_set_style_bg_image_src(now_view, grad_idle(), 0);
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
    // Between two tracks the cover is gone for a moment: the old one stays, the next one replaces it
    if (!data && cover_px && cover_on) {
        if (!gone_at)
            gone_at = lv_tick_get() ? lv_tick_get() : 1;
        return;
    }
    px = data ? cover_decode(data, len, NOW_COVER_BOX, &w, &h) : NULL;
    // A cover that cannot be decoded keeps the old one for the grace as well
    if (data && !px && cover_px && cover_on) {
        if (!gone_at)
            gone_at = lv_tick_get() ? lv_tick_get() : 1;
        return;
    }
    cover_drop();
    cover_px = px;
    if (px) {
        // The idle background, glowing in the cover's colour on top
        struct grad_spot glow[GRAD_IDLE_SPOTS + 1];
        const lv_image_dsc_t *bg;
        memcpy(glow, grad_idle_glow, sizeof(grad_idle_glow));
        glow[GRAD_IDLE_SPOTS] = (struct grad_spot){ 0, -60, 200, grad_cover_tint(px, w, h), 100 };
        bg = grad_get(GRAD_NOW, glow, GRAD_IDLE_SPOTS + 1);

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

static void ctrl_sync(lv_obj_t *b, bool on)
{
    if (lv_obj_has_state(b, LV_STATE_DISABLED) == on)
        lv_obj_set_state(b, LV_STATE_DISABLED, !on);
}
static void now_update(void)
{
    const struct meta_now *n = meta_now();
    const char *sym;
    bool timed, hold;
    int32_t v = 0;
    char el[16] = "", rem[16] = "";

    if (!n)
        return;
    // The bar stays where it is drawn and only its value moves. A new track has no position
    // for a moment: bar and times keep their place for a grace, and the bar rewinds.
    // Without a position for longer (a stream) they hide.
    timed = n->has_elapsed && n->duration > 0;
    if (timed) {
        untimed_at = 0;
    } else if (!untimed_at) {
        untimed_at = lv_tick_get() ? lv_tick_get() : 1;
    }
    hold = !timed && lv_tick_elaps(untimed_at) < NOW_TIMED_GRACE_MS;
    if (lv_obj_has_flag(bar, LV_OBJ_FLAG_HIDDEN) != (!timed && !hold))
        lv_obj_set_flag(bar, LV_OBJ_FLAG_HIDDEN, !timed && !hold);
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
    if (!hold) {
        label_sync(elapsed_lbl, el);
        label_sync(remain_lbl, rem);
    }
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
        ctrl_sync(ctrl_row[i], n->remote);
    sym = n->paused ? LV_SYMBOL_PLAY : LV_SYMBOL_PAUSE;
    if (strcmp(lv_label_get_text(play_lbl), sym))
        lv_label_set_text(play_lbl, sym);
}

static void fade_cb(void *obj, int32_t v)
{
    lv_obj_set_style_opa(obj, (lv_opa_t)v, 0);
}

static void now_fade(bool show)
{
    lv_anim_t a;

    now_shown = show;
    if (!show) {
        lv_anim_delete(now_view, fade_cb);
        lv_obj_set_style_opa(now_view, LV_OPA_TRANSP, 0);
        lv_obj_add_flag(now_view, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    lv_obj_remove_flag(now_view, LV_OBJ_FLAG_HIDDEN);
    lv_anim_init(&a);
    lv_anim_set_var(&a, now_view);
    lv_anim_set_exec_cb(&a, fade_cb);
    lv_anim_set_values(&a, LV_OPA_TRANSP, LV_OPA_COVER);
    lv_anim_set_duration(&a, NOW_FADE_MS);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_start(&a);
}

// A sender that sends no cover art: the Seamless Point logo and the sender's name only, no
// controls. Back to the cover screen as soon as art arrives.
static void bare_sync(bool bare)
{
    const struct meta_now *n = meta_now();
    char text[128];

    if (lv_obj_has_flag(bare_box, LV_OBJ_FLAG_HIDDEN) == bare) {
        lv_obj_set_flag(bare_box, LV_OBJ_FLAG_HIDDEN, !bare);
        lv_obj_set_flag(play_box, LV_OBJ_FLAG_HIDDEN, bare);
    }
    if (!bare)
        return;
    snprintf(text, sizeof(text), "%s  %s", th_host_icon(meta_host_kind(n)), meta_host_label(n));
    th_chip_set(bare_conn, text, TH_SUCCESS);
}

// Now playing overlay on LVGL's top layer, above whatever screen is loaded
static void view_update(void)
{
    bool show_now;

    if (gone_at && lv_tick_elaps(gone_at) >= NOW_GONE_MS)
        cover_drop();
    // Opened before its cover arrived: an empty art area on the plain background while the
    // session lasts. Once the cover shows, the usual rules apply.
    if (cover_px || !meta_now())
        cover_bare = false;
    show_now = cover_on && (cover_px || cover_bare);
    if (show_now != now_shown)
        now_fade(show_now);
    bare_sync(show_now && !cover_px);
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

// A single tap closes the overlay and shows the device screen under it
static void on_cover_tap(void *user)
{
    (void)user;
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
    lv_obj_t *l = lv_label_create(play_box);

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
    lv_obj_t *b = th_pill(play_box, sym, size, size, x, y, bg, fg, on_remote, (void *)cmd);
    lv_obj_add_state(b, LV_STATE_DISABLED);
    return b;
}

static lv_obj_t *time_label(int32_t x, lv_align_t align)
{
    lv_obj_t *l = th_label(play_box, "", TH_FONT_CAPTION, TH_TEXT_2, 0, 0);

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
    th_screen_bg(now_view);
    lv_obj_remove_flag(now_view, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(now_view, LV_OBJ_FLAG_HIDDEN | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_opa(now_view, LV_OPA_TRANSP, 0);
    th_on_tap(now_view, on_cover_tap, NULL);
    lv_obj_add_event_cb(now_view, on_hold, LV_EVENT_LONG_PRESSED, NULL);

    // Neither box takes a press: taps and holds beside the controls reach the view
    play_box = lv_obj_create(now_view);
    lv_obj_remove_style_all(play_box);
    lv_obj_set_size(play_box, LV_PCT(100), LV_PCT(100));
    lv_obj_remove_flag(play_box, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    bare_box = lv_obj_create(now_view);
    lv_obj_remove_style_all(bare_box);
    lv_obj_set_size(bare_box, LV_PCT(100), LV_PCT(100));
    lv_obj_remove_flag(bare_box, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(bare_box, LV_OBJ_FLAG_HIDDEN);
    th_name(bare_box, "no-cover");
    mark_create(bare_box, BARE_MARK_Y);
    bare_conn = th_chip(bare_box, "", TH_SUCCESS, false, 0, BARE_CONN_Y);
    lv_obj_set_style_max_width(lv_obj_get_child(bare_conn, -1), BARE_CONN_TEXT_W, 0);
    lv_label_set_long_mode(lv_obj_get_child(bare_conn, -1), LV_LABEL_LONG_MODE_DOTS);
    // Cover in the middle, scaled to fit NOW_COVER_BOX with its aspect ratio
    cover_dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    cover_dsc.header.cf = LV_COLOR_FORMAT_RGB565;
    cover_img = lv_image_create(play_box);
    lv_obj_align(cover_img, LV_ALIGN_CENTER, 0, NOW_COVER_Y);
    // LVGL clips the image to its radius when drawing
    lv_obj_set_style_radius(cover_img, NOW_COVER_RADIUS, 0);
    lv_obj_set_style_clip_corner(cover_img, true, 0);

    // Track progress under the text
    bar = lv_bar_create(play_box);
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
    host_lbl = th_label(play_box, "", font_small(), TH_TEXT_2, 0, NOW_HOST_Y);
    lv_obj_set_size(host_lbl, NOW_HOST_W, lv_font_get_line_height(font_small()));
    lv_label_set_long_mode(host_lbl, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_add_flag(host_lbl, LV_OBJ_FLAG_HIDDEN);
    th_name(host_lbl, "sender");
    artist_lbl = now_label(NOW_ARTIST_Y, 150, lv_color_hex(TH_TEXT_2));

    // DACP remote control, greyed until the source advertises it
    side = lv_color_mix(lv_color_white(), lv_color_hex(TH_BG), LV_OPA_10);
    ctrl_row[0] = ctrl_create(-NOW_SIDE_DX, NOW_SIDE_Y, NOW_SIDE_SIZE, side, TH_TEXT, LV_SYMBOL_PREV, "previtem");
    ctrl_row[1] = ctrl_create(0, NOW_PLAY_Y, NOW_PLAY_SIZE, lv_color_hex(TH_PRIMARY), TH_ON_ACCENT, LV_SYMBOL_PAUSE,
                              "playpause");
    ctrl_row[2] = ctrl_create(NOW_SIDE_DX, NOW_SIDE_Y, NOW_SIDE_SIZE, side, TH_TEXT, LV_SYMBOL_NEXT, "nextitem");
    lv_obj_set_ext_click_area(ctrl_row[0], NOW_SIDE_PAD);
    lv_obj_set_ext_click_area(ctrl_row[2], NOW_SIDE_PAD);
    lv_obj_set_ext_click_area(ctrl_row[1], NOW_PLAY_PAD);
    lv_obj_set_style_text_font(lv_obj_get_child(ctrl_row[0], 0), TH_FONT_LABEL, 0);
    lv_obj_set_style_text_font(lv_obj_get_child(ctrl_row[2], 0), TH_FONT_LABEL, 0);
    play_lbl = lv_obj_get_child(ctrl_row[1], 0);
    lv_obj_set_style_text_font(play_lbl, TH_FONT_LABEL, 0);
    th_name(ctrl_row[0], "prev");
    th_name(ctrl_row[1], "play");
    th_name(ctrl_row[2], "next");
}

void home_init(lv_obj_t *pager)
{
    lv_obj_t *b;
    lv_obj_t *splash;

    pager_scr = pager;
    scr = lv_obj_create(NULL);
    th_screen_bg(scr);
    lv_obj_remove_flag(scr, LV_OBJ_FLAG_SCROLLABLE);

    // Idle content. Presses bubble to scr.
    content = lv_obj_create(scr);
    lv_obj_remove_style_all(content);
    lv_obj_set_size(content, LV_PCT(100), LV_PCT(100));
    lv_obj_remove_flag(content, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(content, LV_OBJ_FLAG_EVENT_BUBBLE);

    now_create();

    mark_create(content, MARK_Y);
    th_label(content, "Seamless Point", TH_FONT_TITLE, TH_TEXT, 0, IDLE_NAME_Y);
    ip_lbl = th_label(content, "", font_body(), TH_TEXT_2, 0, IDLE_IP_Y);
    eth_icon = eth_create(content, IDLE_IP_Y);

    // Both round buttons and their captions stay inside the circle, the touch margins must not overlap
    b = th_pill(content, LV_SYMBOL_AUDIO, IDLE_BTN_D, IDLE_BTN_D, -IDLE_BTN_DX, IDLE_BTN_Y, lv_color_hex(TH_PRIMARY),
                TH_ON_ACCENT, on_devices, NULL);
    dev_btn = b;
    lv_obj_set_style_text_font(b, TH_FONT_ICON, 0);
    lv_obj_set_style_border_color(b, lv_color_hex(TH_AP2), 0);
    lv_obj_set_ext_click_area(b, IDLE_BTN_PAD);
    th_name(b, "devices");
    raise_btn(b, TH_PRIMARY);
    b = th_pill(content, LV_SYMBOL_BLUETOOTH, IDLE_BTN_D, IDLE_BTN_D, IDLE_BTN_DX, IDLE_BTN_Y,
                lv_color_hex(TH_SURFACE_HI), TH_BT, on_bluetooth, NULL);
    bt_btn = b;
    lv_obj_set_style_text_font(b, TH_FONT_ICON, 0);
    lv_obj_set_style_border_color(b, lv_color_hex(TH_BT), 0);
    lv_obj_set_ext_click_area(b, IDLE_BTN_PAD);
    th_name(b, "bluetooth");
    raise_btn(b, TH_SURFACE_HI);
    // Long press anywhere also opens Bluetooth
    lv_obj_add_event_cb(scr, on_hold, LV_EVENT_LONG_PRESSED, NULL);

    ndevs = airplay_devices(devs, AIRPLAY_DEV_MAX);
    last_refresh = lv_tick_get();
    refresh();
    timer = lv_timer_create(poll_cb, HOME_META_MS, NULL);
    splash = lv_obj_create(NULL);
    th_screen_bg(splash);
    lv_obj_remove_flag(splash, LV_OBJ_FLAG_SCROLLABLE);
    mark_create(splash, 0);
    lv_screen_load(splash);
    lv_screen_load_anim(scr, LV_SCR_LOAD_ANIM_FADE_IN, SPLASH_FADE_MS, SPLASH_MS, true);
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
    if (!on)
        cover_bare = false;
    // A device just picked with meta_select() shows its own cover at once
    if (on)
        cover_update();
    view_update();
}

void home_cover_open(void)
{
    cover_bare = true;
    home_cover_show(true);
}
bool home_cover_visible(void)
{
    return now_shown;
}

bool home_has_cover(void)
{
    return cover_px != NULL;
}

bool home_active(void)
{
    return lv_screen_active() == scr;
}
