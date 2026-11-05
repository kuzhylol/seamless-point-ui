#include "ui.h"

#include <stdio.h>
#include <string.h>

#include "airplay.h"
#include "bt_ui.h"
#include "dim.h"
#include "gesture.h"
#include "home.h"
#include "meta.h"
#include "volume.h"

#if LV_FONT_MONTSERRAT_24
#define SP_FONT_BIG (&lv_font_montserrat_24)
#else
#define SP_FONT_BIG LV_FONT_DEFAULT
#endif

#define SP_RING_SIZE 232
#define SP_RING_WIDTH 6
// Volume ramp: 270 degrees with the gap at the bottom
#define SP_VOL_SIZE 222
#define SP_VOL_WIDTH 10
#define SP_COLOR_TRACK 0x202830
#define SP_COLOR_TEXT_DIM 0xA0A0A0
// Everything below stays inside the ramp's inner circle (r = 101)
#define SP_NAME_W 170
#define SP_BTN_W 140
#define SP_BTN_H 40
#define SP_DOT 6
#define SP_DOT_GAP 6
#define SP_DOTS_Y 86
#define SP_POLL_MS 500
// A device change must persist this many polls, so a switch doesn't flicker its screen
#define SP_DEBOUNCE 3
#define SP_GESTURE_MS 50
// Back to the idle screen from any screen after this long without touch
#define SP_IDLE_MS 15000
#define SP_COLOR_CONN 0x4caf50
// A client counts once connected this many polls in a row: Apple devices open short
// status connections to every AirPlay receiver they see
#define SP_CLIENT_POLLS 4
// One hold, two reports: LVGL's long press and the controller's gesture key
#define SP_HOLD_DEBOUNCE_MS 2000

struct tile {
    struct airplay_dev dev;
    lv_obj_t *vol;
    lv_obj_t *vol_lbl;
    lv_obj_t *btn;
    lv_obj_t *lbl;
    lv_obj_t *conn;
};

static lv_obj_t *pager;
static lv_obj_t *tv;
static lv_obj_t *dots[AIRPLAY_DEV_MAX];
static struct tile tiles[AIRPLAY_DEV_MAX];
static int ntiles;
static int pending;
static lv_timer_t *poll_timer;
static lv_timer_t *gesture_timer;
static uint32_t last_hold;
static bool held;
// AirPlay clients per device at the last poll, to see new connections
static struct {
    char id[sizeof(tiles[0].dev.id)];
    int clients;
    int streak;
} seen[AIRPLAY_DEV_MAX];
static int nseen;
// Device a new client connected to, shown once its tile exists
static char focus_id[sizeof(tiles[0].dev.id)];
// Device that got the latest new client
static char recent_id[sizeof(tiles[0].dev.id)];
// When a new client brought its device up, the timeout counts from then too
static uint32_t focus_at;
static bool focused;
// The timeout fired and nothing was touched since
static bool timed_out;

static lv_obj_t *label_create(lv_obj_t *parent, const char *text, lv_color_t color,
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

static lv_obj_t *ring_create(lv_obj_t *parent, lv_color_t color)
{
    lv_obj_t *r = lv_obj_create(parent);
    lv_obj_remove_style_all(r);
    lv_obj_set_size(r, SP_RING_SIZE, SP_RING_SIZE);
    lv_obj_center(r);
    lv_obj_set_style_radius(r, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_border_width(r, SP_RING_WIDTH, 0);
    lv_obj_set_style_border_color(r, color, 0);
    lv_obj_remove_flag(r, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    return r;
}

static void volume_refresh(struct tile *t)
{
    int v;

    // Don't fight the finger while the ramp is dragged
    if (lv_obj_has_state(t->vol, LV_STATE_PRESSED))
        return;
    v = volume_get(&t->dev);
    if (v < 0) {
        lv_obj_add_state(t->vol, LV_STATE_DISABLED);
        lv_label_set_text(t->vol_lbl, "");
        return;
    }
    lv_obj_remove_state(t->vol, LV_STATE_DISABLED);
    lv_arc_set_value(t->vol, v);
    lv_label_set_text_fmt(t->vol_lbl, "%d%%", v);
}

static void tile_refresh(struct tile *t)
{
    const char *busy = airplay_busy();
    bool v1 = !strcmp(airplay_get(t->dev.id), "v1");
    lv_palette_t p = v1 ? LV_PALETTE_ORANGE : LV_PALETTE_CYAN;

    lv_obj_set_style_arc_color(t->vol, lv_palette_main(p), LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(t->vol, lv_palette_main(p), LV_PART_KNOB);
    lv_obj_set_style_bg_color(t->btn, lv_palette_darken(p, 2), 0);
    // Someone streams to this device over AirPlay
    lv_obj_set_flag(t->conn, LV_OBJ_FLAG_HIDDEN, t->dev.clients <= 0);
    if (t->dev.clients > 1)
        lv_label_set_text_fmt(t->conn, LV_SYMBOL_AUDIO " %d connected", t->dev.clients);
    else if (t->dev.clients == 1)
        lv_label_set_text(t->conn, LV_SYMBOL_AUDIO " Connected");
    if (busy && !strcmp(busy, t->dev.id))
        lv_label_set_text(t->lbl, "Switching...");
    else
        lv_label_set_text(t->lbl, v1 ? "AirPlay classic" : "AirPlay 2");
    // One switch at a time
    if (busy)
        lv_obj_add_state(t->btn, LV_STATE_DISABLED);
    else
        lv_obj_remove_state(t->btn, LV_STATE_DISABLED);
}

static void on_volume(lv_event_t *e)
{
    struct tile *t = lv_event_get_user_data(e);
    int v = lv_arc_get_value(t->vol);

    if (volume_set(&t->dev, v) == 0)
        lv_label_set_text_fmt(t->vol_lbl, "%d%%", v);
}

static lv_obj_t *volume_create(lv_obj_t *parent, struct tile *t)
{
    lv_obj_t *a = lv_arc_create(parent);

    lv_obj_set_size(a, SP_VOL_SIZE, SP_VOL_SIZE);
    lv_obj_center(a);
    lv_arc_set_rotation(a, 135);
    lv_arc_set_bg_angles(a, 0, 270);
    lv_arc_set_range(a, 0, 100);
    // Only the ring takes presses, swipes elsewhere reach the tileview
    lv_obj_add_flag(a, LV_OBJ_FLAG_ADV_HITTEST);
    // Dragging the volume must not count as a swipe back to idle
    lv_obj_remove_flag(a, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_arc_width(a, SP_VOL_WIDTH, LV_PART_MAIN);
    lv_obj_set_style_arc_width(a, SP_VOL_WIDTH, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(a, lv_color_hex(SP_COLOR_TRACK), LV_PART_MAIN);
    lv_obj_set_style_pad_all(a, 2, LV_PART_KNOB);
    // Greyed out when the device has no hardware volume
    lv_obj_set_style_arc_opa(a, LV_OPA_TRANSP, LV_PART_INDICATOR | LV_STATE_DISABLED);
    lv_obj_set_style_opa(a, LV_OPA_TRANSP, LV_PART_KNOB | LV_STATE_DISABLED);
    lv_obj_add_event_cb(a, on_volume, LV_EVENT_VALUE_CHANGED, t);
    return a;
}

static void on_switch(lv_event_t *e)
{
    struct tile *t = lv_event_get_user_data(e);
    const char *next = strcmp(airplay_get(t->dev.id), "v1") ? "v1" : "v2";

    if (airplay_set(t->dev.id, next) != 0)
        LV_LOG_WARN("couldn't switch %s to %s", t->dev.id, next);
    for (int i = 0; i < ntiles; i++)
        tile_refresh(&tiles[i]);
}

static void on_long_press(lv_event_t *e)
{
    (void)e;
    ui_long_hold();
}

static void device_tile_create(lv_obj_t *tile, struct tile *t)
{
    lv_obj_add_event_cb(tile, on_long_press, LV_EVENT_LONG_PRESSED, NULL);
    t->vol = volume_create(tile, t);
    t->vol_lbl = label_create(tile, "", lv_color_hex(SP_COLOR_TEXT_DIM), LV_FONT_DEFAULT, 70);
    label_create(tile, t->dev.bt ? LV_SYMBOL_BLUETOOTH : LV_SYMBOL_USB,
                 lv_color_hex(SP_COLOR_TEXT_DIM), SP_FONT_BIG, -58);

    lv_obj_t *name = label_create(tile, t->dev.name, lv_color_white(), SP_FONT_BIG, -20);
    lv_obj_set_width(name, SP_NAME_W);
    lv_label_set_long_mode(name, LV_LABEL_LONG_MODE_SCROLL_CIRCULAR);
    // Between the name and the AirPlay button
    t->conn = label_create(tile, "", lv_color_hex(SP_COLOR_CONN), LV_FONT_DEFAULT, 4);

    t->btn = lv_button_create(tile);
    lv_obj_set_size(t->btn, SP_BTN_W, SP_BTN_H);
    lv_obj_align(t->btn, LV_ALIGN_CENTER, 0, 35);
    lv_obj_set_style_radius(t->btn, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(t->btn, lv_color_hex(SP_COLOR_TRACK), LV_STATE_DISABLED);
    lv_obj_add_event_cb(t->btn, on_switch, LV_EVENT_CLICKED, t);

    t->lbl = lv_label_create(t->btn);
    lv_obj_set_style_text_color(t->lbl, lv_color_white(), 0);
    lv_obj_center(t->lbl);
    tile_refresh(t);
    volume_refresh(t);
}

static void empty_tile_create(lv_obj_t *tile)
{
    lv_obj_add_event_cb(tile, on_long_press, LV_EVENT_LONG_PRESSED, NULL);
    ring_create(tile, lv_color_hex(SP_COLOR_TRACK));
    label_create(tile, "Seamless Point", lv_color_white(), SP_FONT_BIG, -12);
    label_create(tile, "No devices", lv_color_hex(SP_COLOR_TEXT_DIM), LV_FONT_DEFAULT, 20);
    label_create(tile, "Hold to go back", lv_color_hex(0x5a6470), LV_FONT_DEFAULT, 48);
}

static int active_index(void)
{
    lv_obj_t *act = lv_tileview_get_tile_active(tv);
    return act ? (int)lv_obj_get_index(act) : 0;
}

static void dots_update(void)
{
    int n = ntiles > 1 ? ntiles : 0;
    int act = active_index();
    int32_t x0 = -((n - 1) * (SP_DOT + SP_DOT_GAP)) / 2;

    for (int i = 0; i < AIRPLAY_DEV_MAX; i++) {
        if (i >= n) {
            lv_obj_add_flag(dots[i], LV_OBJ_FLAG_HIDDEN);
            continue;
        }
        lv_obj_remove_flag(dots[i], LV_OBJ_FLAG_HIDDEN);
        lv_obj_align(dots[i], LV_ALIGN_CENTER, x0 + i * (SP_DOT + SP_DOT_GAP), SP_DOTS_Y);
        lv_obj_set_style_bg_color(dots[i], i == act ? lv_color_white() : lv_color_hex(SP_COLOR_TRACK), 0);
    }
}

static void on_tile_changed(lv_event_t *e)
{
    (void)e;
    dots_update();
}

// A swipe off either end of the pager goes to idle, LVGL only reports it when nothing scrolled
static void on_gesture(lv_event_t *e)
{
    lv_dir_t dir = lv_indev_get_gesture_dir(lv_indev_active());
    int last = ntiles > 1 ? ntiles - 1 : 0;

    (void)e;
    if ((dir == LV_DIR_RIGHT && active_index() == 0) || (dir == LV_DIR_LEFT && active_index() == last))
        home_back(dir);
}

static void tiles_build(const struct airplay_dev *devs, int n)
{
    char keep[sizeof(tiles[0].dev.id)] = "";
    int act = active_index();
    int sel = 0;

    if (act >= 0 && act < ntiles)
        memcpy(keep, tiles[act].dev.id, sizeof(keep));

    lv_obj_clean(tv);
    volume_close_all();
    ntiles = n;
    if (n == 0) {
        empty_tile_create(lv_tileview_add_tile(tv, 0, 0, LV_DIR_NONE));
    }
    for (int i = 0; i < n; i++) {
        lv_dir_t dir = (i > 0 ? LV_DIR_LEFT : LV_DIR_NONE) | (i < n - 1 ? LV_DIR_RIGHT : LV_DIR_NONE);

        tiles[i].dev = devs[i];
        device_tile_create(lv_tileview_add_tile(tv, (uint8_t)i, 0, dir), &tiles[i]);
        if (!strcmp(devs[i].id, keep))
            sel = i;
    }
    // Stay on the same device after a rebuild
    lv_tileview_set_tile_by_index(tv, (uint32_t)sel, 0, LV_ANIM_OFF);
    dots_update();
}

static bool devices_changed(const struct airplay_dev *devs, int n)
{
    if (n != ntiles)
        return true;
    for (int i = 0; i < n; i++)
        if (strcmp(devs[i].id, tiles[i].dev.id) || strcmp(devs[i].name, tiles[i].dev.name))
            return true;
    return false;
}

static int tile_of(const char *id)
{
    for (int i = 0; i < ntiles; i++)
        if (!strcmp(tiles[i].dev.id, id))
            return i;
    return -1;
}

// The pager on one device, the timeout counts from now
static void pager_show(int i)
{
    if (active_index() != i) {
        lv_tileview_set_tile_by_index(tv, (uint32_t)i, 0, LV_ANIM_OFF);
        dots_update();
    }
    if (lv_screen_active() != pager)
        lv_screen_load_anim(pager, LV_SCR_LOAD_ANIM_FADE_IN, 250, 0, false);
}

// Device ids share one size, always NUL terminated
static void id_copy(char *dst, const char *src)
{
    memcpy(dst, src, sizeof(tiles[0].dev.id));
    dst[sizeof(tiles[0].dev.id) - 1] = '\0';
}

// Debounce the client counts in place and remember which device just got a new client
static void clients_track(struct airplay_dev *devs, int n)
{
    int streak[AIRPLAY_DEV_MAX] = { 0 };

    for (int j = 0; j < n; j++) {
        int prev = 0, prev_streak = 0;

        for (int k = 0; k < nseen; k++)
            if (!strcmp(seen[k].id, devs[j].id)) {
                prev = seen[k].clients;
                prev_streak = seen[k].streak;
            }
        streak[j] = devs[j].clients > 0 ? prev_streak + 1 : 0;
        // Short status connections never count
        if (streak[j] < SP_CLIENT_POLLS)
            devs[j].clients = 0;
        if (devs[j].clients > prev) {
            id_copy(focus_id, devs[j].id);
            id_copy(recent_id, devs[j].id);
            fprintf(stderr, "seamless-point-ui: new AirPlay client on %s\n", devs[j].id);
        }
    }
    nseen = 0;
    for (int j = 0; j < n; j++) {
        id_copy(seen[nseen].id, devs[j].id);
        seen[nseen].streak = streak[j];
        seen[nseen++].clients = devs[j].clients;
    }
}

// The device in use: the latest connected client, any client, the one that played last,
// else the page already shown. -1 only when there are no devices.
static int active_tile(void)
{
    int i = recent_id[0] ? tile_of(recent_id) : -1;

    if (!ntiles)
        return -1;
    if (i >= 0 && tiles[i].dev.clients > 0)
        return i;
    for (i = 0; i < ntiles; i++)
        if (tiles[i].dev.clients > 0)
            return i;
    // Senders often drop the connection soon after they stop
    if ((i = tile_of(meta_last_device())) >= 0)
        return i;
    if (recent_id[0] && (i = tile_of(recent_id)) >= 0)
        return i;
    return active_index();
}

// After the timeout: the active device's screen, with now playing on top of it.
// The idle screen only without devices.
static void timeout_show(void)
{
    int a = active_tile();

    if (a < 0) {
        home_show();
        return;
    }
    if (lv_screen_active() != pager || active_index() != a)
        pager_show(a);
    if (home_has_cover() && !home_cover_visible())
        home_cover_show(true);
}

static void poll_cb(lv_timer_t *timer)
{
    struct airplay_dev devs[AIRPLAY_DEV_MAX];
    int n = airplay_devices(devs, AIRPLAY_DEV_MAX);

    (void)timer;
    clients_track(devs, n);
    if (devices_changed(devs, n) && !airplay_busy()) {
        if (++pending >= SP_DEBOUNCE) {
            pending = 0;
            tiles_build(devs, n);
        }
    } else {
        pending = 0;
    }
    for (int i = 0; i < ntiles; i++)
        for (int j = 0; j < n; j++)
            if (!strcmp(tiles[i].dev.id, devs[j].id))
                tiles[i].dev.clients = devs[j].clients;
    // A new client brings its device to the front, except over the Bluetooth screens
    if (focus_id[0] && bt_ui_active()) {
        focus_id[0] = '\0';
    } else if (focus_id[0] && tile_of(focus_id) >= 0) {
        // The device itself, the cover comes back on the timeout
        home_cover_show(false);
        pager_show(tile_of(focus_id));
        focus_at = lv_tick_get();
        focused = true;
        focus_id[0] = '\0';
    } else if (focus_id[0] && !devices_changed(devs, n)) {
        // The device left before its tile was built
        focus_id[0] = '\0';
    }
    // Not lv_display_trigger_activity(): that would also hold the screen off for touch
    if (focused && lv_tick_elaps(focus_at) > SP_IDLE_MS)
        focused = false;
    if (lv_display_get_inactive_time(NULL) > SP_IDLE_MS && !focused) {
        // A running scan, pairing or connect is waited on without touching: not idle
        if (bt_ui_active() && bt_ui_working()) {
            lv_display_trigger_activity(NULL);
        } else {
            if (!timed_out)
                fprintf(stderr, "seamless-point-ui: idle timeout, cover %d, device %d\n", home_has_cover(),
                        active_tile());
            timed_out = true;
            timeout_show();
        }
    } else {
        timed_out = false;
    }
    // Also picks up AirPlay switches from the CLI and volume changes from clients
    for (int i = 0; i < ntiles; i++) {
        tile_refresh(&tiles[i]);
        volume_refresh(&tiles[i]);
    }
}

void ui_long_hold(void)
{
    if (held && lv_tick_elaps(last_hold) < SP_HOLD_DEBOUNCE_MS)
        return;
    held = true;
    last_hold = lv_tick_get();
    if (home_cover_visible()) {
        // The cover sits on a device screen: same as holding there
        home_show();
    } else if (bt_ui_active()) {
        // Not while "Hold to forget" is pressed
        if (!bt_ui_holding())
            bt_ui_close();
    } else if (home_active()) {
        bt_ui_open();
    } else {
        home_show();
    }
}

// The CST816S long press gesture key does the same as LVGL's long press
static void gesture_cb(lv_timer_t *timer)
{
    (void)timer;
    // Always drained, the key of the touch that woke the display does nothing
    if (gesture_long_press() && !dim_swallowing())
        ui_long_hold();
}

void ui_create(lv_obj_t *scr)
{
    struct airplay_dev devs[AIRPLAY_DEV_MAX];

    lv_obj_set_style_bg_color(scr, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_remove_flag(scr, LV_OBJ_FLAG_SCROLLABLE);

    tv = lv_tileview_create(scr);
    lv_obj_set_style_bg_opa(tv, LV_OPA_TRANSP, 0);
    lv_obj_set_scrollbar_mode(tv, LV_SCROLLBAR_MODE_OFF);
    lv_obj_add_event_cb(tv, on_tile_changed, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_add_event_cb(tv, on_gesture, LV_EVENT_GESTURE, NULL);

    // Page dots sit on the screen, above the tiles
    for (int i = 0; i < AIRPLAY_DEV_MAX; i++) {
        dots[i] = lv_obj_create(scr);
        lv_obj_remove_style_all(dots[i]);
        lv_obj_set_size(dots[i], SP_DOT, SP_DOT);
        lv_obj_set_style_radius(dots[i], LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_opa(dots[i], LV_OPA_COVER, 0);
        lv_obj_remove_flag(dots[i], LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_flag(dots[i], LV_OBJ_FLAG_HIDDEN);
    }

    tiles_build(devs, airplay_devices(devs, AIRPLAY_DEV_MAX));
    // Clients already connected at start are not new: seed them as settled
    for (nseen = 0; nseen < ntiles; nseen++) {
        id_copy(seen[nseen].id, devs[nseen].id);
        seen[nseen].clients = devs[nseen].clients;
        seen[nseen].streak = devs[nseen].clients > 0 ? SP_CLIENT_POLLS : 0;
    }
    poll_timer = lv_timer_create(poll_cb, SP_POLL_MS, NULL);
    bt_ui_init(scr);
    gesture_timer = lv_timer_create(gesture_cb, SP_GESTURE_MS, NULL);
    pager = scr;
    // Start on the idle screen, its button leads here
    home_init(scr);
    dim_init();
}

void ui_destroy(void)
{
    if (poll_timer) {
        lv_timer_delete(poll_timer);
        poll_timer = NULL;
    }
    if (gesture_timer) {
        lv_timer_delete(gesture_timer);
        gesture_timer = NULL;
    }
    dim_deinit();
    volume_close_all();
}
