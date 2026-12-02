#include "ui.h"

#include <ctype.h>
#include <linux/input.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "airplay.h"
#include "bt.h"
#include "bt_ui.h"
#include "dim.h"
#include "font.h"
#include "gesture.h"
#include "grad.h"
#include "home.h"
#include "keys.h"
#include "meta.h"
#include "net.h"
#include "pin.h"
#include "theme.h"
#include "volume.h"

// Volume ramp: 270 degrees with the gap at the bottom
#define SP_VOL_WIDTH 14
// Hearing protection: above this a device's volume waits for a confirmation on the screen,
// which then lasts this long for that device
#define SP_LOUD_PCT 80
#define SP_LOUD_OK_MS (20UL * 60UL * 60UL * 1000UL)
#ifndef SP_LOUD_ON
#define SP_LOUD_ON 0
#endif
// The warning's two buttons, inside the 240 px circle
#define SP_LOUD_BTN_W 84
#define SP_LOUD_BTN_H 36
#define SP_LOUD_BTN_DX 50
#define SP_LOUD_BTN_Y 50
// The transport icon and the AirPlay code chip side by side at the top
#define SP_CHIP_GAP 8
#define SP_BATTERY_MS 60000
// The AirPlay code view closes by itself after this long
#define SP_PIN_VIEW_MS 60000
#define SP_PIN_BTN_W 88
#define SP_PIN_BTN_H 36
#define SP_PIN_BTN_DX 48
#define SP_PIN_BTN_Y 54
// One volume key press moves the volume this many percent
#define SP_KEY_VOL_STEP 5
// Bottom of the knob's gradient and its rim
#define SP_KNOB_SHADE 0xB0B8C8
#define SP_KNOB_RIM 0x707A8C
// Everything below stays inside the ramp's inner circle (r = 100)
#define SP_CHIP_Y (-72)
// Same spinner as the Bluetooth scan, at the top in place of the transport chip while switching
#define SP_SPIN 18
#define SP_NAME_Y (-44)
#define SP_NAME_W 150
#define SP_HERO_Y 0
#define SP_CONN_Y 34
// The sender's name in the streaming chip ends in dots, the chip stays inside r 100
#define SP_CONN_TEXT_W 150
// Touch margin around the 22 px chip
#define SP_CONN_PAD 6
#define SP_AWAKE_D 34
#define SP_AWAKE_X 68
#define SP_INF_A 12
#define SP_INF_W 2
#define SP_INF_PTS 49
// AirPlay version: one button, two segments, any tap toggles
#define SP_SEG_W 128
#define SP_SEG_H 34
#define SP_SEG_Y 70
#define SP_SEG_HALF_W 61
#define SP_SEG_HALF_H 28
#define SP_DOT 6
#define SP_DOT_ACTIVE 16
#define SP_DOT_GAP 4
#define SP_DOTS_Y 98
#define SP_POLL_MS 500
// A device change must persist this many polls, so a switch doesn't flicker its screen
#define SP_DEBOUNCE 3
#define SP_GESTURE_MS 50
// Back to the idle screen from any screen after this long without touch
#define SP_IDLE_MS 15000
// Back to the devices from the Bluetooth screens after this long without touch
#define SP_BT_IDLE_MS 45000
// A client counts once connected this many polls in a row: Apple devices open short
// status connections to every AirPlay receiver they see
#define SP_CLIENT_POLLS 4
// One hold, two reports: LVGL's long press and the controller's gesture key. Both belong
// to one touch, a key that comes in shortly after the release too. Holds of two touches
// in a row still need this gap, the controller may report a hold LVGL never saw.
#define SP_HOLD_DEBOUNCE_MS 1200
#define SP_HOLD_TAIL_MS 500
// While dragging, the hardware gets at most one write per this: a BlueALSA write is a
// D-Bus round trip, one per arc step made the knob lag. The last value always goes out.
#define SP_VOL_WRITE_MS 50
// After a drag the hardware may still report the old volume (AVRCP), don't jump back to it
#define SP_VOL_SETTLE_MS 1500
// The AirPlay control's highlight slides between its halves
#define SP_THUMB_MS 200

struct tile {
    struct airplay_dev dev;
    lv_obj_t *obj;
    lv_obj_t *vol;
    lv_obj_t *vol_lbl;
    lv_obj_t *pct;
    lv_obj_t *btn;
    // The pill's own label, kept empty and hidden: the segments say it all
    lv_obj_t *lbl;
    // Version the control shows, it only moves once a switch is done
    bool shown_v1;
    bool shown_set;
    // Accent highlight under the active segment, 0 left (AirPlay 2), 1 right (classic), -1 unset
    lv_obj_t *thumb;
    int thumb_pos;
    lv_obj_t *seg[2];
    lv_obj_t *chip;
    lv_obj_t *spin;
    int battery;
    lv_obj_t *awake;
    int awake_on;
    int awake_want;
    // The AirPlay code chip, and whether it shows a code is set (-1 not shown yet)
    lv_obj_t *pin;
    int pin_on;
    lv_obj_t *conn;
    // Chip text last set, the label's own text ends in dots when cut
    char conn_text[112];
    // Volume not written yet (-1 none), when it was last written and last moved by a finger
    int vol_pending;
    uint32_t vol_write_at;
    uint32_t vol_moved_at;
    bool vol_moved;
};

static lv_obj_t *pager;
static lv_obj_t *tv;
static lv_obj_t *dots[AIRPLAY_DEV_MAX];
static struct tile tiles[AIRPLAY_DEV_MAX];
static int ntiles;
static int pending;
static lv_timer_t *poll_timer;
static lv_timer_t *gesture_timer;
static lv_timer_t *vol_timer;
// Last time a device did something without touch: a volume change, a key, a sender's
// command, a device or sender coming or going. The idle timeout counts from it as well.
static uint32_t device_at;
static bool device_seen;
static unsigned meta_seen;
static uint32_t battery_at;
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

static bool is_v1(const char *id)
{
    return !strcmp(airplay_get(id), "v1");
}

static bool tile_v1(const struct tile *t)
{
    return t->shown_set ? t->shown_v1 : is_v1(t->dev.id);
}
static uint32_t accent_of(const struct tile *t)
{
    return tile_v1(t) ? TH_AP1 : TH_AP2;
}

// Volume in the centre, "--" without hardware volume. Only on change, a new text redraws.
static void hero_set(struct tile *t, int v)
{
    char text[12];

    if (v < 0)
        snprintf(text, sizeof(text), "--");
    else
        snprintf(text, sizeof(text), "%d", v);
    if (strcmp(lv_label_get_text(t->vol_lbl), text))
        lv_label_set_text(t->vol_lbl, text);
    if (lv_obj_has_flag(t->pct, LV_OBJ_FLAG_HIDDEN) != (v < 0))
        lv_obj_set_flag(t->pct, LV_OBJ_FLAG_HIDDEN, v < 0);
}

// Hardware volume into the ramp. A change from elsewhere (the sender, the speaker's
// buttons) eases the ramp there with anim, the number shows the new value at once.
static void device_activity(void)
{
    device_at = lv_tick_get();
    device_seen = true;
}

// Since the last touch or the last thing a device did, whichever is later
static uint32_t idle_time(void)
{
    uint32_t idle = lv_display_get_inactive_time(NULL);

    if (device_seen && lv_tick_elaps(device_at) < idle)
        idle = lv_tick_elaps(device_at);
    return idle;
}

static bool loud_check(struct tile *t, int from, int want);
static void volume_write(struct tile *t, int v);
static void pager_show(int i);

static bool device_ready(int i)
{
    return i >= 0 && i < ntiles && tiles[i].dev.clients > 0 && net_link(NET_IFNAME);
}

static void device_show(struct tile *t)
{
    dim_wake();
    device_activity();
    if (bt_ui_active() || !device_ready((int)(t - tiles)))
        return;
    home_cover_show(false);
    pager_show((int)(t - tiles));
}

static void volume_refresh(struct tile *t, bool anim)
{
    int v;

    // Don't fight the finger while the ramp is dragged, nor its writes still on the way
    if (lv_obj_has_state(t->vol, LV_STATE_PRESSED) || t->vol_pending >= 0)
        return;
    if (t->vol_moved && lv_tick_elaps(t->vol_moved_at) < SP_VOL_SETTLE_MS)
        return;
    t->vol_moved = false;
    v = volume_get(&t->dev);
    if (v < 0) {
        lv_obj_add_state(t->vol, LV_STATE_DISABLED);
        hero_set(t, v);
        return;
    }
    // A ramp that was greyed out has no position to ease from
    if (lv_obj_has_state(t->vol, LV_STATE_DISABLED))
        anim = false;
    // Raised on the device or by its sender without a confirmation: back to the limit
    if (!loud_check(t, anim ? lv_arc_get_value(t->vol) : v, v)) {
        v = SP_LOUD_PCT;
        volume_write(t, v);
    }
    lv_obj_remove_state(t->vol, LV_STATE_DISABLED);
    // Changed on the device or by its sender: that is activity too
    if (lv_arc_get_value(t->vol) != v) {
        if (anim)
            device_show(t);
        else
            device_activity();
        th_arc_to(t->vol, v, anim);
    }
    hero_set(t, v);
}

// Showing a shown object still redraws it, the poll only changes what changed
static void hidden_sync(lv_obj_t *obj, bool hidden)
{
    if (lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN) != hidden)
        lv_obj_set_flag(obj, LV_OBJ_FLAG_HIDDEN, hidden);
}

static void style_sync(lv_obj_t *obj, lv_style_prop_t prop, lv_style_selector_t sel, lv_color_t c)
{
    lv_style_value_t v = lv_obj_get_style_prop(obj, sel, prop);

    if (!lv_color_eq(v.color, c))
        lv_obj_set_local_style_prop(obj, prop, (lv_style_value_t){ .color = c }, sel);
}


// Who streams: the sender's own name as it announced it, kept across tracks, else Connected
static void conn_text(const struct tile *t, char *text, size_t n)
{
    const struct meta_now *m = meta_device(t->dev.id);
    const char *name = meta_sender(t->dev.id);
    if (*name)
        snprintf(text, n, "%s  %s", m ? th_host_icon(meta_host_kind(m)) : LV_SYMBOL_AUDIO, name);
    else
        snprintf(text, n, LV_SYMBOL_AUDIO "  Connected");
}
static void thumb_x_cb(void *obj, int32_t v)
{
    lv_obj_set_x(obj, v);
}

static int32_t thumb_x(int pos)
{
    return pos ? SP_SEG_W - 3 - SP_SEG_HALF_W : 3;
}

// Slide the highlight to a segment, jump on the first placement
static void thumb_move(struct tile *t, int pos)
{
    lv_anim_t a;

    if (t->thumb_pos == pos)
        return;
    if (!t->thumb)
        return;
    lv_anim_delete(t->thumb, thumb_x_cb);
    if (t->thumb_pos < 0) {
        lv_obj_set_x(t->thumb, thumb_x(pos));
        t->thumb_pos = pos;
        return;
    }
    t->thumb_pos = pos;
    lv_anim_init(&a);
    lv_anim_set_var(&a, t->thumb);
    lv_anim_set_exec_cb(&a, thumb_x_cb);
    lv_anim_set_values(&a, lv_obj_get_x(t->thumb), thumb_x(pos));
    lv_anim_set_duration(&a, SP_THUMB_MS);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_in_out);
    lv_anim_start(&a);
}

static const lv_point_precise_t *inf_points(void)
{
    static lv_point_precise_t pts[SP_INF_PTS];
    static bool made;

    for (int i = 0; i < SP_INF_PTS && !made; i++) {
        double t = 2.0 * M_PI * i / (SP_INF_PTS - 1), s = sin(t), d = 1.0 + s * s;

        pts[i].x = (lv_value_precise_t)(SP_INF_A + SP_INF_W / 2.0 + SP_INF_A * cos(t) / d);
        pts[i].y = (lv_value_precise_t)(SP_INF_A / 2.0 + SP_INF_W / 2.0 + SP_INF_A * s * cos(t) / d);
    }
    made = true;
    return pts;
}

static void awake_sync(struct tile *t)
{
    int on = bt_keep_awake(t->dev.id);

    if (t->awake_want == on)
        t->awake_want = -1;
    if (t->awake_want >= 0)
        on = t->awake_want;
    if (on == t->awake_on)
        return;
    t->awake_on = on;
    lv_obj_set_state(t->awake, LV_STATE_CHECKED, on);
    lv_obj_set_style_bg_color(t->awake, on ? th_tint(TH_SUCCESS, 30) : lv_color_hex(TH_SURFACE), 0);
    lv_obj_set_style_line_color(lv_obj_get_child(t->awake, -1), lv_color_hex(on ? TH_SUCCESS : TH_TEXT_3), 0);
}

static void on_awake(lv_event_t *e)
{
    struct tile *t = lv_event_get_user_data(e);
    bool on = !t->awake_on;

    t->awake_want = on;
    bt_run(on ? "awake" : "sleep", t->dev.id);
    th_toast(LV_SYMBOL_BLUETOOTH, on ? "Stays awake" : "Sleeps as usual",
             on ? TH_SUCCESS : TH_TEXT_2);
    awake_sync(t);
}

static int tile_battery(const struct tile *t)
{
    struct bt_dev d[BT_DEV_MAX];
    int n = bt_paired(d, BT_DEV_MAX);

    for (int i = 0; i < n; i++) {
        char id[sizeof(d[i].mac)];
        int k = 0;

        for (const char *c = d[i].mac; *c; c++)
            if (*c != ':')
                id[k++] = (char)tolower((unsigned char)*c);
        id[k] = '\0';
        if (!strcmp(id, t->dev.id))
            return d[i].connected ? d[i].battery : -1;
    }
    return -1;
}

static void tile_refresh(struct tile *t)
{
    const char *busy = airplay_busy();
    bool mine = busy && !strcmp(busy, t->dev.id);
    bool v1;
    lv_color_t accent;
    char text[sizeof(t->conn_text)];

    // airplay.conf changes at the tap, the control follows only when the switch is done
    if (!mine || !t->shown_set) {
        t->shown_v1 = is_v1(t->dev.id);
        t->shown_set = true;
    }
    v1 = t->shown_v1;
    accent = lv_color_hex(accent_of(t));
    // The ramp is purple for AirPlay 2, the classic accent otherwise
    style_sync(t->vol, LV_STYLE_ARC_COLOR, LV_PART_INDICATOR, lv_color_hex(tile_v1(t) ? TH_AP1 : TH_PRIMARY));
    // Someone streams to this device over AirPlay
    hidden_sync(t->conn, t->dev.clients <= 0);
    conn_text(t, text, sizeof(text));
    if (strcmp(text, t->conn_text)) {
        snprintf(t->conn_text, sizeof(t->conn_text), "%s", text);
        th_chip_set(t->conn, text, TH_SUCCESS);
    }
    // The accent thumb under the active segment, dark text on it. While this device
    // switches there is no highlight, it shows up on the new side once the switch is done.
    if (mine) {
        // Unset, so it jumps in place instead of sliding from the old side
        t->thumb_pos = -1;
    } else {
        thumb_move(t, v1 ? 1 : 0);
        style_sync(t->thumb, LV_STYLE_BG_COLOR, 0, accent);
    }
    hidden_sync(t->thumb, mine);
    // The spinner takes the chip's place while this device switches, in the colour it goes to
    if (mine)
        style_sync(t->spin, LV_STYLE_ARC_COLOR, LV_PART_INDICATOR, lv_color_hex(v1 ? TH_AP2 : TH_AP1));
    hidden_sync(t->spin, !mine);
    {
        char code[16];
        int on = pin_get(t->dev.id, code, sizeof(code));

        if (on != t->pin_on) {
            t->pin_on = on;
            th_chip_set(t->pin, "PIN", on ? TH_WARNING : TH_TEXT_3);
        }
    }
    hidden_sync(t->chip, mine);
    if (t->awake)
        awake_sync(t);
    if (t->dev.bt) {
        int b = tile_battery(t);

        if (b != t->battery) {
            char chip[24];

            t->battery = b;
            snprintf(chip, sizeof(chip), b > 0 ? "%s  %s" : "%s", LV_SYMBOL_BLUETOOTH, th_battery_icon(b));
            th_chip_set(t->chip, chip, TH_BT);
        }
    }
    for (int i = 0; i < 2; i++) {
        bool on = !mine && (i == 1) == v1;

        style_sync(lv_obj_get_child(t->seg[i], 0), LV_STYLE_TEXT_COLOR, 0,
                   lv_color_hex(on ? TH_ON_ACCENT : TH_TEXT_2));
    }
    // One switch at a time
    if (busy)
        lv_obj_add_state(t->btn, LV_STATE_DISABLED);
    else
        lv_obj_remove_state(t->btn, LV_STATE_DISABLED);
}

static void volume_write(struct tile *t, int v)
{
    t->vol_pending = -1;
    t->vol_write_at = lv_tick_get();
    // A failed write shows: the next poll after the drag reads the real volume back
    volume_set(&t->dev, v);
}

// Confirmations of a loud volume, per device id, since when
static struct {
    char id[sizeof(((struct airplay_dev *)0)->id)];
    uint32_t at;
} loud_ok[AIRPLAY_DEV_MAX];
static lv_obj_t *loud_box;
// The device the warning asks for and the volume it was asked to go to
static char loud_id[sizeof(((struct airplay_dev *)0)->id)];
static int loud_want;

static bool loud_allowed(const char *id)
{
    for (int i = 0; i < AIRPLAY_DEV_MAX; i++)
        if (loud_ok[i].id[0] && !strcmp(loud_ok[i].id, id))
            return lv_tick_elaps(loud_ok[i].at) < SP_LOUD_OK_MS;
    return false;
}

// Its own entry, else a free one, else the oldest
static void loud_confirm(const char *id)
{
    int slot = 0;

    for (int i = 0; i < AIRPLAY_DEV_MAX; i++) {
        if (!strcmp(loud_ok[i].id, id)) {
            slot = i;
            break;
        }
        if (!loud_ok[i].id[0] || (loud_ok[slot].id[0] && lv_tick_elaps(loud_ok[i].at) > lv_tick_elaps(loud_ok[slot].at)))
            slot = i;
    }
    snprintf(loud_ok[slot].id, sizeof(loud_ok[slot].id), "%s", id);
    loud_ok[slot].at = lv_tick_get();
}

static struct tile *tile_by_id(const char *id)
{
    for (int i = 0; i < ntiles; i++)
        if (!strcmp(tiles[i].dev.id, id))
            return &tiles[i];
    return NULL;
}

static void on_loud_raise(lv_event_t *e)
{
    struct tile *t = tile_by_id(loud_id);

    (void)e;
    lv_obj_add_flag(loud_box, LV_OBJ_FLAG_HIDDEN);
    loud_confirm(loud_id);
    fprintf(stderr, "seamless-point-ui: %s: loud volume confirmed, %d%%\n", loud_id, loud_want);
    if (t) {
        volume_write(t, loud_want);
        th_arc_to(t->vol, loud_want, true);
        hero_set(t, loud_want);
    }
}

static void on_loud_cancel(lv_event_t *e)
{
    (void)e;
    lv_obj_add_flag(loud_box, LV_OBJ_FLAG_HIDDEN);
}

// Over every screen and the cover, takes every press while it shows
static void loud_create(void)
{
    lv_obj_t *l;

    loud_box = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(loud_box);
    lv_obj_set_size(loud_box, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_bg_color(loud_box, lv_color_hex(TH_BG), 0);
    lv_obj_set_style_bg_opa(loud_box, LV_OPA_90, 0);
    lv_obj_remove_flag(loud_box, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(loud_box, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_HIDDEN);
    th_name(loud_box, "loud-warning");
    th_label(loud_box, LV_SYMBOL_WARNING, TH_FONT_ICON, TH_WARNING, 0, -64);
    l = th_label(loud_box, "High volume can damage your hearing", font_body(), TH_TEXT, 0, -22);
    lv_obj_set_width(l, 176);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    th_label(loud_box, "Raise it above 80%?", font_small(), TH_TEXT_2, 0, 14);
    th_pill(loud_box, "Cancel", SP_LOUD_BTN_W, SP_LOUD_BTN_H, -SP_LOUD_BTN_DX, SP_LOUD_BTN_Y,
            lv_color_hex(TH_SURFACE_HI), TH_TEXT, on_loud_cancel, NULL);
    th_pill(loud_box, "Raise", SP_LOUD_BTN_W, SP_LOUD_BTN_H, SP_LOUD_BTN_DX, SP_LOUD_BTN_Y,
            lv_color_hex(TH_DANGER), TH_ON_ACCENT, on_loud_raise, NULL);
}

// True when the device may go from from to want: up to SP_LOUD_PCT, or already above it. Else the
// warning asks for it, and the caller keeps the volume at SP_LOUD_PCT until it is confirmed. One
// device is asked for at a time.
static bool loud_check(struct tile *t, int from, int want)
{
    if (!SP_LOUD_ON || want <= SP_LOUD_PCT || from > SP_LOUD_PCT || loud_allowed(t->dev.id))
        return true;
    if (!loud_box)
        loud_create();
    if (lv_obj_has_flag(loud_box, LV_OBJ_FLAG_HIDDEN)) {
        snprintf(loud_id, sizeof(loud_id), "%s", t->dev.id);
        loud_want = want;
        lv_obj_remove_flag(loud_box, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(loud_box);
        fprintf(stderr, "seamless-point-ui: %s: %d%% waits for the loud volume warning\n", t->dev.id, want);
        dim_wake();
        device_activity();
    } else if (!strcmp(loud_id, t->dev.id)) {
        loud_want = want;
    }
    return false;
}

bool ui_loud_asking(void)
{
    return loud_box && !lv_obj_has_flag(loud_box, LV_OBJ_FLAG_HIDDEN);
}

// The AirPlay code of one device: the code a sender types, or Off. It shows when a sender asks
// for it (meta_pin_asked) and when the device's PIN chip is tapped.
static lv_obj_t *pin_box;
static lv_obj_t *pin_code_lbl;
static lv_obj_t *pin_dev_lbl;
static lv_obj_t *pin_new_btn;
static lv_obj_t *pin_off_btn;
static lv_obj_t *pin_on_btn;
static lv_timer_t *pin_timer;
static char pin_view_id[sizeof(((struct airplay_dev *)0)->id)];
static char pin_code[16];
static unsigned pin_seen;
static const char *pin_asked_id;

static void pin_view_update(void)
{
    struct tile *t = tile_by_id(pin_view_id);
    bool on = pin_code[0] != '\0';

    lv_label_set_text(pin_code_lbl, on ? pin_code : "Off");
    lv_obj_set_style_text_letter_space(pin_code_lbl, on ? 8 : 0, 0);
    lv_obj_set_style_text_color(pin_code_lbl, lv_color_hex(on ? TH_TEXT : TH_TEXT_3), 0);
    lv_label_set_text(pin_dev_lbl, t ? t->dev.name : pin_view_id);
    lv_obj_set_flag(pin_new_btn, LV_OBJ_FLAG_HIDDEN, !on);
    lv_obj_set_flag(pin_off_btn, LV_OBJ_FLAG_HIDDEN, !on);
    lv_obj_set_flag(pin_on_btn, LV_OBJ_FLAG_HIDDEN, on);
}

static void pin_view_hide(void)
{
    lv_obj_add_flag(pin_box, LV_OBJ_FLAG_HIDDEN);
    lv_timer_pause(pin_timer);
}

static void on_pin_timeout(lv_timer_t *timer)
{
    (void)timer;
    pin_view_hide();
}

// A tap beside the buttons closes it
static void on_pin_close(lv_event_t *e)
{
    if (lv_event_get_target(e) == pin_box)
        pin_view_hide();
}

// A new code restarts the device's receivers: a sender playing now has to type it as well
static void on_pin_new(lv_event_t *e)
{
    (void)e;
    if (pin_new(pin_view_id, pin_code) == 0) {
        fprintf(stderr, "seamless-point-ui: %s: new AirPlay code\n", pin_view_id);
        pin_view_update();
        lv_timer_reset(pin_timer);
    }
}

static void on_pin_off(lv_event_t *e)
{
    (void)e;
    if (pin_clear(pin_view_id) == 0) {
        fprintf(stderr, "seamless-point-ui: %s: AirPlay code off\n", pin_view_id);
        pin_code[0] = '\0';
        pin_view_update();
        lv_timer_reset(pin_timer);
    }
}

// Over every screen and the cover, takes every press while it shows
static void pin_view_create(void)
{
    pin_box = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(pin_box);
    lv_obj_set_size(pin_box, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_bg_color(pin_box, lv_color_hex(TH_BG), 0);
    lv_obj_set_style_bg_opa(pin_box, LV_OPA_90, 0);
    lv_obj_remove_flag(pin_box, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(pin_box, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_event_cb(pin_box, on_pin_close, LV_EVENT_CLICKED, NULL);
    th_name(pin_box, "airplay-code-view");
    th_label(pin_box, "AirPlay code", font_small(), TH_TEXT_2, 0, -70);
    pin_code_lbl = th_label(pin_box, "", TH_FONT_HERO, TH_TEXT, 0, -26);
    pin_dev_lbl = th_label(pin_box, "", font_small(), TH_TEXT_3, 0, 16);
    lv_obj_set_width(pin_dev_lbl, 160);
    lv_label_set_long_mode(pin_dev_lbl, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_align(pin_dev_lbl, LV_TEXT_ALIGN_CENTER, 0);
    pin_new_btn = th_pill(pin_box, "New code", SP_PIN_BTN_W, SP_PIN_BTN_H, -SP_PIN_BTN_DX, SP_PIN_BTN_Y,
                          lv_color_hex(TH_SURFACE_HI), TH_TEXT, on_pin_new, NULL);
    pin_off_btn = th_pill(pin_box, "Turn off", SP_PIN_BTN_W, SP_PIN_BTN_H, SP_PIN_BTN_DX, SP_PIN_BTN_Y,
                          lv_color_hex(TH_SURFACE_HI), TH_TEXT, on_pin_off, NULL);
    pin_on_btn = th_pill(pin_box, "Turn on", SP_PIN_BTN_W + 32, SP_PIN_BTN_H, 0, SP_PIN_BTN_Y,
                         lv_color_hex(TH_PRIMARY), TH_ON_ACCENT, on_pin_new, NULL);
    pin_timer = lv_timer_create(on_pin_timeout, SP_PIN_VIEW_MS, NULL);
    lv_timer_pause(pin_timer);
}

static void pin_view_show(const char *id)
{
    if (!pin_box)
        pin_view_create();
    snprintf(pin_view_id, sizeof(pin_view_id), "%s", id);
    pin_get(pin_view_id, pin_code, sizeof(pin_code));
    pin_view_update();
    lv_obj_remove_flag(pin_box, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(pin_box);
    lv_timer_reset(pin_timer);
    lv_timer_resume(pin_timer);
    dim_wake();
    device_activity();
}

static void on_pin_chip(lv_event_t *e)
{
    struct tile *t = lv_event_get_user_data(e);

    pin_view_show(t->dev.id);
}

bool ui_pin_showing(const char **code)
{
    *code = pin_code;
    return pin_box && !lv_obj_has_flag(pin_box, LV_OBJ_FLAG_HIDDEN);
}


// The tile a key belongs to: "usb" for the USB headset, else the Bluetooth speaker of that
// name, the one with a sender first when two share it
static struct tile *key_tile(const char *name, bool bt)
{
    struct tile *found = NULL;

    for (int i = 0; i < ntiles && !bt; i++)
        if (!strcmp(tiles[i].dev.id, "usb"))
            return &tiles[i];
    for (int i = 0; i < ntiles && bt; i++) {
        const char *n = tiles[i].dev.name;
        size_t len = strlen(n), want = strlen(name);

        if (!tiles[i].dev.bt || !want)
            continue;
        // The tile shows "<symbol> <name>"
        if (strcmp(n, name) && (len <= want || strcmp(n + len - want, name) || n[len - want - 1] != ' '))
            continue;
        if (!found || (!meta_device(found->dev.id) && meta_device(tiles[i].dev.id)))
            found = &tiles[i];
    }
    return found;
}

static void volume_step(struct tile *t, int delta)
{
    int from = volume_get(&t->dev);
    int v;

    if (from < 0)
        return;
    v = LV_CLAMP(0, from + delta, 100);
    if (!loud_check(t, from, v))
        v = SP_LOUD_PCT;
    volume_write(t, v);
    th_arc_to(t->vol, v, true);
    hero_set(t, v);
}

void ui_media_key(const char *name, bool bt, int code, int value)
{
    struct tile *t = key_tile(name, bt);
    const char *cmd = NULL;

    if (t)
        device_show(t);
    else
        device_activity();
    switch (code) {
    case KEY_VOLUMEUP:
    case KEY_VOLUMEDOWN:
        if (t)
            volume_step(t, code == KEY_VOLUMEUP ? SP_KEY_VOL_STEP : -SP_KEY_VOL_STEP);
        return;
    // A speaker's play button sends play or pause by what it thinks plays: always a toggle
    case KEY_PLAYPAUSE:
    case KEY_PLAYCD:
    case KEY_PAUSECD:
    case KEY_PLAY:
        cmd = "playpause";
        break;
    case KEY_NEXTSONG:
        cmd = "nextitem";
        break;
    case KEY_PREVIOUSSONG:
        cmd = "previtem";
        break;
    default:
        return;
    }
    if (value != 1)
        return;
    if (!t || !meta_remote_device(t->dev.id, cmd))
        fprintf(stderr, "seamless-point-ui: %s key of %s: no sender to send %s to\n", bt ? "Bluetooth" : "USB",
                bt ? name : "usb", cmd);
}

static void volume_flush(struct tile *t)
{
    if (t->vol_pending >= 0)
        volume_write(t, t->vol_pending);
}

// The trailing value of a drag that paused or ended between two writes
static void vol_timer_cb(lv_timer_t *timer)
{
    bool left = false;

    for (int i = 0; i < ntiles; i++) {
        if (tiles[i].vol_pending < 0)
            continue;
        if (lv_tick_elaps(tiles[i].vol_write_at) >= SP_VOL_WRITE_MS)
            volume_flush(&tiles[i]);
        else
            left = true;
    }
    if (!left)
        lv_timer_pause(timer);
}

// The number follows the finger at once, the hardware at most every SP_VOL_WRITE_MS
static void on_volume(lv_event_t *e)
{
    struct tile *t = lv_event_get_user_data(e);
    int v = lv_arc_get_value(t->vol);

    if (!loud_check(t, volume_get(&t->dev), v)) {
        v = SP_LOUD_PCT;
        lv_arc_set_value(t->vol, v);
    }
    t->vol_moved = true;
    t->vol_moved_at = lv_tick_get();
    hero_set(t, v);
    if (lv_tick_elaps(t->vol_write_at) >= SP_VOL_WRITE_MS) {
        volume_write(t, v);
        return;
    }
    t->vol_pending = v;
    lv_timer_resume(vol_timer);
}

static void on_volume_press(lv_event_t *e)
{
    struct tile *t = lv_event_get_user_data(e);

    if (lv_event_get_code(e) == LV_EVENT_PRESSED) {
        // Stop an easing from a remote change where the finger is
        th_arc_to(t->vol, lv_arc_get_value(t->vol), false);
        return;
    }
    // Released or lost: the value the finger left goes out now
    volume_flush(t);
    if (t->vol_moved)
        t->vol_moved_at = lv_tick_get();
}


static lv_obj_t *volume_create(lv_obj_t *parent, struct tile *t)
{
    lv_obj_t *a = lv_arc_create(parent);

    lv_obj_set_size(a, TH_RING_D, TH_RING_D);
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
    lv_obj_set_style_arc_color(a, lv_color_hex(TH_SURFACE_HI), LV_PART_MAIN);
    // White knob, visible on every accent, lit from above: lighter on top, a rim and a drop shadow
    lv_obj_set_style_bg_color(a, lv_color_hex(TH_TEXT), LV_PART_KNOB);
    lv_obj_set_style_bg_grad_color(a, lv_color_hex(SP_KNOB_SHADE), LV_PART_KNOB);
    lv_obj_set_style_bg_grad_dir(a, LV_GRAD_DIR_VER, LV_PART_KNOB);
    lv_obj_set_style_bg_main_stop(a, 110, LV_PART_KNOB);
    lv_obj_set_style_border_width(a, 1, LV_PART_KNOB);
    lv_obj_set_style_border_color(a, lv_color_hex(SP_KNOB_RIM), LV_PART_KNOB);
    lv_obj_set_style_pad_all(a, 1, LV_PART_KNOB);
    // The knob grows under the finger: it is the only sign the drag was taken
    lv_obj_set_style_pad_all(a, 5, LV_PART_KNOB | LV_STATE_PRESSED);
    lv_obj_set_style_shadow_width(a, 8, LV_PART_KNOB);
    lv_obj_set_style_shadow_offset_y(a, 3, LV_PART_KNOB);
    lv_obj_set_style_shadow_color(a, lv_color_black(), LV_PART_KNOB);
    lv_obj_set_style_shadow_opa(a, LV_OPA_60, LV_PART_KNOB);
    // Greyed out when the device has no hardware volume
    lv_obj_set_style_arc_opa(a, LV_OPA_TRANSP, LV_PART_INDICATOR | LV_STATE_DISABLED);
    lv_obj_set_style_opa(a, LV_OPA_TRANSP, LV_PART_KNOB | LV_STATE_DISABLED);
    lv_obj_add_event_cb(a, on_volume, LV_EVENT_VALUE_CHANGED, t);
    lv_obj_add_event_cb(a, on_volume_press, LV_EVENT_PRESSED, t);
    lv_obj_add_event_cb(a, on_volume_press, LV_EVENT_RELEASED, t);
    lv_obj_add_event_cb(a, on_volume_press, LV_EVENT_PRESS_LOST, t);
    return a;
}

static void on_switch(lv_event_t *e)
{
    struct tile *t = lv_event_get_user_data(e);
    const char *next = strcmp(airplay_get(t->dev.id), "v1") ? "v1" : "v2";

    if (airplay_set(t->dev.id, next) != 0) {
        LV_LOG_WARN("couldn't switch %s to %s", t->dev.id, next);
        th_toast(LV_SYMBOL_CLOSE, "Couldn't switch", TH_DANGER);
    }
    for (int i = 0; i < ntiles; i++)
        tile_refresh(&tiles[i]);
}

static void on_long_press(lv_event_t *e)
{
    (void)e;
    ui_long_hold();
}

// A single tap on the streaming chip opens the cover overlay of that device, with or without art yet.
// It is the only way there by touch: the tile's background takes no tap.
static void on_chip_tap(void *user)
{
    struct tile *t = user;

    if (meta_pick(t->dev.id))
        home_cover_open();
}
// The highlight sits under the segments, so it is created first
static lv_obj_t *thumb_create(lv_obj_t *btn)
{
    lv_obj_t *h = lv_obj_create(btn);
    lv_obj_remove_style_all(h);
    lv_obj_set_size(h, SP_SEG_HALF_W, SP_SEG_HALF_H);
    lv_obj_align(h, LV_ALIGN_LEFT_MID, thumb_x(0), 0);
    lv_obj_set_style_radius(h, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(h, LV_OPA_COVER, 0);
    lv_obj_remove_flag(h, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    return h;
}
static lv_obj_t *segment_create(lv_obj_t *btn, int i)
{
    lv_obj_t *h = lv_obj_create(btn);

    lv_obj_remove_style_all(h);
    lv_obj_set_size(h, SP_SEG_HALF_W, SP_SEG_HALF_H);
    lv_obj_align(h, i ? LV_ALIGN_RIGHT_MID : LV_ALIGN_LEFT_MID, i ? -3 : 3, 0);
    lv_obj_set_style_radius(h, LV_RADIUS_CIRCLE, 0);
    lv_obj_remove_flag(h, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    th_label(h, i ? "Classic" : "AirPlay 2", font_small(), TH_TEXT_2, 0, 0);
    return h;
}

static void device_tile_create(lv_obj_t *tile, struct tile *t)
{
    lv_obj_t *hero, *name, *conn_lbl, *top;

    t->obj = tile;
    t->conn_text[0] = '\0';
    // No write waiting, so the first poll reads the hardware and the first drag writes at once
    t->vol_pending = -1;
    t->vol_moved = false;
    t->vol_write_at = lv_tick_get() - SP_VOL_WRITE_MS;
    lv_obj_add_event_cb(tile, on_long_press, LV_EVENT_LONG_PRESSED, NULL);
    t->vol = volume_create(tile, t);
    th_name(t->vol, "volume");
    // Where the sound goes
    top = lv_obj_create(tile);
    lv_obj_remove_style_all(top);
    lv_obj_set_size(top, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(top, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(top, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(top, SP_CHIP_GAP, 0);
    lv_obj_align(top, LV_ALIGN_CENTER, 0, SP_CHIP_Y);
    lv_obj_remove_flag(top, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(top, LV_OBJ_FLAG_EVENT_BUBBLE);
    t->chip = th_chip(top, t->dev.bt ? LV_SYMBOL_BLUETOOTH : LV_SYMBOL_USB,
                      t->dev.bt ? TH_BT : TH_USB, false, 0, 0);
    th_name(t->chip, "transport");
    t->battery = -2;
    t->spin = lv_spinner_create(top);
    // The AirPlay code beside it: grey while there is none, a tap shows the code view
    t->pin = th_chip(top, "PIN", TH_TEXT_3, false, 0, 0);
    lv_obj_add_flag(t->pin, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_ext_click_area(t->pin, SP_CONN_PAD);
    lv_obj_add_event_cb(t->pin, on_pin_chip, LV_EVENT_CLICKED, t);
    th_name(t->pin, "airplay-code");
    t->pin_on = -1;
    lv_obj_set_size(t->spin, SP_SPIN, SP_SPIN);
    lv_obj_remove_flag(t->spin, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_arc_width(t->spin, 3, LV_PART_MAIN);
    lv_obj_set_style_arc_width(t->spin, 3, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(t->spin, lv_color_hex(TH_SURFACE_HI), LV_PART_MAIN);
    lv_obj_add_flag(t->spin, LV_OBJ_FLAG_HIDDEN);
    th_name(t->spin, "switch-spinner");

    name = th_label(tile, t->dev.name, TH_FONT_TITLE, TH_TEXT, 0, SP_NAME_Y);
    lv_obj_set_width(name, SP_NAME_W);
    lv_label_set_long_mode(name, LV_LABEL_LONG_MODE_SCROLL_CIRCULAR);

    // Volume value with a smaller "%" on its baseline, centred together
    hero = lv_obj_create(tile);
    lv_obj_remove_style_all(hero);
    lv_obj_set_size(hero, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(hero, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(hero, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
    lv_obj_set_style_pad_column(hero, 2, 0);
    lv_obj_remove_flag(hero, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_align(hero, LV_ALIGN_CENTER, 0, SP_HERO_Y);
    if (t->dev.bt) {
        lv_obj_t *inf;

        t->awake = th_pill(tile, "", SP_AWAKE_D, SP_AWAKE_D, SP_AWAKE_X, SP_HERO_Y, lv_color_hex(TH_SURFACE),
                           TH_TEXT_3, on_awake, t);
        inf = lv_line_create(t->awake);
        lv_line_set_points(inf, inf_points(), SP_INF_PTS);
        lv_obj_set_style_line_width(inf, SP_INF_W, 0);
        lv_obj_set_style_line_rounded(inf, true, 0);
        lv_obj_set_style_line_color(inf, lv_color_hex(TH_TEXT_3), 0);
        lv_obj_center(inf);
        lv_obj_set_ext_click_area(t->awake, SP_CONN_PAD);
        th_name(t->awake, "keep-awake");
        t->awake_on = -1;
        t->awake_want = -1;
    }
    t->vol_lbl = th_label(hero, "", TH_FONT_HERO, TH_TEXT, 0, 0);
    th_name(t->vol_lbl, "volume-value");
    t->pct = th_label(hero, "%", TH_FONT_LABEL, TH_TEXT_3, 0, 0);
    lv_obj_set_style_translate_y(t->pct, -6, 0);

    t->conn = th_chip(tile, "", TH_SUCCESS, false, 0, SP_CONN_Y);
    th_name(t->conn, "streaming");
    lv_obj_add_flag(t->conn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_ext_click_area(t->conn, SP_CONN_PAD);
    th_on_tap(t->conn, on_chip_tap, t);
    // Sender names are UTF-8 ("Oleh’s iPhone"), one line
    conn_lbl = lv_obj_get_child(t->conn, -1);
    lv_obj_set_style_text_font(conn_lbl, font_small(), 0);
    lv_obj_set_style_max_width(conn_lbl, SP_CONN_TEXT_W, 0);
    lv_label_set_long_mode(conn_lbl, LV_LABEL_LONG_MODE_DOTS);

    t->btn = th_pill(tile, "", SP_SEG_W, SP_SEG_H, 0, SP_SEG_Y, lv_color_hex(TH_SURFACE), TH_TEXT,
                     on_switch, t);
    th_name(t->btn, "airplay-switch");
    t->lbl = lv_obj_get_child(t->btn, 0);
    lv_obj_add_flag(t->lbl, LV_OBJ_FLAG_HIDDEN);
    t->thumb = thumb_create(t->btn);
    t->thumb_pos = -1;
    t->seg[0] = segment_create(t->btn, 0);
    t->seg[1] = segment_create(t->btn, 1);
    tile_refresh(t);
    volume_refresh(t, false);
}

static void empty_tile_create(lv_obj_t *tile)
{
    lv_obj_t *r;

    lv_obj_add_event_cb(tile, on_long_press, LV_EVENT_LONG_PRESSED, NULL);
    r = th_ring(tile, SP_VOL_WIDTH, TH_SURFACE, TH_SURFACE);
    lv_arc_set_rotation(r, 135);
    lv_arc_set_bg_angles(r, 0, 270);
    lv_obj_set_style_arc_opa(r, LV_OPA_TRANSP, LV_PART_INDICATOR);
    th_label(tile, "Seamless Point", TH_FONT_TITLE, TH_TEXT, 0, -12);
    th_label(tile, "No devices", TH_FONT_BODY, TH_TEXT_2, 0, 16);
    th_label(tile, "Hold to go back", TH_FONT_CAPTION, TH_TEXT_3, 0, 42);
}

static int active_index(void)
{
    lv_obj_t *act = lv_tileview_get_tile_active(tv);
    return act ? (int)lv_obj_get_index(act) : 0;
}

static void dots_update(void)
{
    static int last_n = -1, last_act = -1;
    static uint32_t last_accent;
    int n = ntiles > 1 ? ntiles : 0;
    int act = active_index();
    uint32_t accent = act < ntiles ? accent_of(&tiles[act]) : TH_AP2;
    // The active dot is a wider pill in its device's accent
    int32_t x = -((n - 1) * (SP_DOT + SP_DOT_GAP) + SP_DOT_ACTIVE) / 2;

    // Called on every poll, the accent follows a finished switch
    if (n == last_n && act == last_act && accent == last_accent)
        return;
    last_n = n;
    last_act = act;
    last_accent = accent;
    for (int i = 0; i < AIRPLAY_DEV_MAX; i++) {
        int32_t w = i == act ? SP_DOT_ACTIVE : SP_DOT;

        if (i >= n) {
            lv_obj_add_flag(dots[i], LV_OBJ_FLAG_HIDDEN);
            continue;
        }
        lv_obj_remove_flag(dots[i], LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_width(dots[i], w);
        lv_obj_align(dots[i], LV_ALIGN_CENTER, x + w / 2, SP_DOTS_Y);
        lv_obj_set_style_bg_color(dots[i], lv_color_hex(i == act ? accent : TH_OUTLINE), 0);
        x += w + SP_DOT_GAP;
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

    // A drag's last value still goes out, its tile is about to go
    for (int i = 0; i < ntiles; i++)
        volume_flush(&tiles[i]);
    // Objects go with the clean, a stale pointer in tiles[] must not survive it
    lv_obj_clean(tv);
    memset(tiles, 0, sizeof(tiles));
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
        if (devs[j].clients != prev)
            device_activity();
        if (devs[j].clients > prev) {
            id_copy(focus_id, devs[j].id);
            id_copy(recent_id, devs[j].id);
            fprintf(stderr, "seamless-point-ui: new AirPlay client on %s\n", devs[j].id);
            dim_wake();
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

    if (!device_ready(a)) {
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
            // A device plugged in or a speaker connected wakes the display
            for (int j = 0; j < n; j++)
                if (tile_of(devs[j].id) < 0) {
                    dim_wake();
                    break;
                }
            tiles_build(devs, n);
            device_activity();
        }
    } else {
        pending = 0;
    }
    for (int i = 0; i < ntiles; i++)
        for (int j = 0; j < n; j++)
            if (!strcmp(tiles[i].dev.id, devs[j].id))
                tiles[i].dev.clients = devs[j].clients;
    // A new client brings its device to the front, except over the Bluetooth screens or offline
    if (focus_id[0] && (bt_ui_active() || !net_link(NET_IFNAME))) {
        focus_id[0] = '\0';
    } else if (focus_id[0] && home_cover_visible() && !strcmp(focus_id, meta_last_device())) {
        // The next track of the device whose cover is showing: it stays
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
    if (meta_activity() != meta_seen) {
        meta_seen = meta_activity();
        device_activity();
    }
    // A sender has to type a device's code: show it
    if (meta_pin_asked(&pin_asked_id) != pin_seen) {
        char code[16];

        pin_seen = meta_pin_asked(&pin_asked_id);
        if (pin_get(pin_asked_id, code, sizeof(code)))
            pin_view_show(pin_asked_id);
    }
    if (idle_time() > (bt_ui_active() ? SP_BT_IDLE_MS : SP_IDLE_MS) && !focused) {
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
    for (int i = 0; i < ntiles; i++)
        if (tiles[i].dev.bt && lv_tick_elaps(battery_at) >= SP_BATTERY_MS) {
            battery_at = lv_tick_get();
            bt_run("list", NULL);
        }
    // Also picks up AirPlay switches from the CLI and volume changes from clients
    for (int i = 0; i < ntiles; i++) {
        tile_refresh(&tiles[i]);
        volume_refresh(&tiles[i], true);
    }
    dots_update();
}

void ui_long_hold(void)
{
    // The panel's long press key can come with the lift of a press that LVGL took for a tap
    th_tap_cancel();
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
    keys_poll(ui_media_key);
}

void ui_create(lv_obj_t *scr)
{
    struct airplay_dev devs[AIRPLAY_DEV_MAX];

    th_init();
    th_screen_bg(scr);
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

    // Sends the trailing value of a volume drag, resumed by on_volume
    vol_timer = lv_timer_create(vol_timer_cb, SP_VOL_WRITE_MS, NULL);
    lv_timer_pause(vol_timer);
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
    if (vol_timer) {
        lv_timer_delete(vol_timer);
        vol_timer = NULL;
    }
    dim_deinit();
    volume_close_all();
}
