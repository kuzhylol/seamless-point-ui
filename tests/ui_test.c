// Headless test of the dimming: the real ui.c, home.c and dim.c on a dummy 240x240 display
// with a fake tick and a scripted pointer. Usage: sp-ui-test overlay|backlight|tap|btconnect [v1|v2 [empty]]
// or, in sp-ui-bt-test with the real bt_ui.c: btscroll|btback
#include <linux/input.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "lvgl.h"
#include "grad.h"
#include "theme.h"

#include "bt_ui.h"
#include "home.h"
#include "stubs.h"
#include "ui.h"

#define CHECK(c)                                                                  \
    do {                                                                          \
        if (!(c)) {                                                               \
            fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #c); \
            return 1;                                                             \
        }                                                                         \
    } while (0)
// The pager's AirPlay version control, centre +64
#define SWITCH_X 120
#define SWITCH_Y 190
// The tile's background, left of the volume value and inside the ring
#define BG_X 70
#define BG_Y 120
// The streaming chip opens the cover overlay of its device, with or without art
#define CHIP_X 120
#define CHIP_Y 154

static uint32_t now = 1000;
static bool down;
static int32_t px, py;
static lv_obj_t *overlay;
static lv_obj_t *pager;
static lv_obj_t *tv;
static bool backlight;
static bool btconnect;
static bool from_empty;
static char bl_dir[64];
static int dims;
static bool was_visible;
static uint8_t buf[240 * 24 * 2];

static uint32_t tick(void)
{
    return now;
}

// The last frame, RGB565
static uint16_t frame[240 * 240];
static void flush(lv_display_t *d, const lv_area_t *a, uint8_t *p)
{
    int32_t w = lv_area_get_width(a);
    for (int32_t y = a->y1; y <= a->y2; y++)
        memcpy(&frame[y * 240 + a->x1], p + (size_t)(y - a->y1) * (size_t)w * 2, (size_t)w * 2);
    lv_display_flush_ready(d);
}

static void read_cb(lv_indev_t *in, lv_indev_data_t *data)
{
    (void)in;
    data->point.x = px;
    data->point.y = py;
    data->state = down ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
}

static bool overlay_visible(void)
{
    return !lv_obj_has_flag(overlay, LV_OBJ_FLAG_HIDDEN);
}

// Step the fake clock 10 ms at a time, count every dim (the overlay showing up)
static void run(uint32_t ms)
{
    for (uint32_t t = 0; t < ms; t += 10) {
        bool v;

        now += 10;
        lv_timer_handler();
        v = overlay_visible();
        if (v && !was_visible)
            dims++;
        was_visible = v;
    }
}

// A fake sysfs file of the backlight, at full brightness
static bool bl_write(const char *name)
{
    char path[96];
    FILE *f;

    snprintf(path, sizeof(path), "%s/%s", bl_dir, name);
    f = fopen(path, "w");
    if (!f)
        return false;
    fprintf(f, "255\n");
    return fclose(f) == 0;
}

static int brightness(void)
{
    char path[96];
    int v = -1;
    FILE *f;

    snprintf(path, sizeof(path), "%s/brightness", bl_dir);
    f = fopen(path, "r");
    if (!f)
        return -1;
    if (fscanf(f, "%d", &v) != 1)
        v = -1;
    fclose(f);
    return v;
}

// 20%: overlay at 80% opacity, or a clear click catcher over brightness 51 of 255
static bool is_dimmed(void)
{
    int opa = lv_obj_get_style_bg_opa(overlay, 0);

    if (!overlay_visible())
        return false;
    if (backlight)
        return brightness() == 51 && opa == 0;
    return opa == 204;
}

static bool is_bright(void)
{
    if (overlay_visible() || lv_obj_get_style_bg_opa(overlay, 0) != 0)
        return false;
    return !backlight || brightness() == 255;
}

static void press(int32_t x, int32_t y)
{
    px = x;
    py = y;
    down = true;
}

// A tap, then the wait until it counts as a single tap (th_on_tap)
static void chip_open(void);
static void tap(int32_t x, int32_t y)
{
    press(x, y);
    run(100);
    down = false;
    run(100 + TH_TAP_MS);
}

static void swipe_left(void)
{
    press(200, 120);
    run(30);
    for (px = 200; px > 40; px -= 20)
        run(20);
    down = false;
    run(100);
}

static void swipe_right(void)
{
    press(40, 120);
    run(30);
    for (px = 40; px < 200; px += 20)
        run(20);
    down = false;
    run(100);
}

static void cover(bool on)
{
    stub_cover_on = on;
    stub_cover_serial++;
}

// SP_DIM_MS of dim.c
#define DIM_MS (5 * 60 * 1000)
static int test(void)
{
    int n;

    // 1. Without a cover: the 15 s timeout goes to the pager of the device with a sender, dimmed at 5 min
    run(DIM_MS - 500);
    CHECK(is_bright());
    CHECK(lv_screen_active() == pager);
    run(1500);
    CHECK(is_dimmed());
    CHECK(dims == 1);
    // 2. The waking tap doesn't press the button under it, the next tap does
    tap(SWITCH_X, SWITCH_Y);
    run(100);
    CHECK(is_bright());
    CHECK(stub_switches == 0);
    CHECK(lv_screen_active() == pager);
    tap(SWITCH_X, SWITCH_Y);
    CHECK(stub_switches == 1);
    // 3. A swipe and a long hold on the dimmed display do nothing
    run(DIM_MS + 1000);
    CHECK(is_dimmed());
    swipe_left();
    CHECK(lv_obj_get_index(lv_tileview_get_tile_active(tv)) == 0);
    CHECK(lv_screen_active() == pager);
    run(DIM_MS + 1000);
    CHECK(is_dimmed());
    press(120, 120);
    run(500);
    stub_gesture = true;
    run(500);
    CHECK(!stub_gesture);
    down = false;
    run(500);
    CHECK(is_bright());
    CHECK(lv_screen_active() == pager);
    // Long hold works again once awake: back to the idle screen
    press(120, 120);
    run(1000);
    down = false;
    run(500);
    CHECK(home_active());
    // 4. A cover keeps the display on for minutes
    cover(true);
    run(16000);
    CHECK(home_cover_visible());
    n = dims;
    run(2 * DIM_MS);
    CHECK(dims == n);
    CHECK(is_bright());
    CHECK(home_cover_visible());
    // 5. Playback ends: 5 min at full brightness first, then one dim and no flapping
    cover(false);
    run(3300);
    CHECK(!home_cover_visible());
    run(DIM_MS - 700);
    CHECK(is_bright());
    run(1500);
    CHECK(is_dimmed());
    run(2 * 60 * 1000);
    CHECK(dims == n + 1);
    CHECK(is_dimmed());
    // 6. A cover that shows up while dimmed wakes the display at once
    cover(true);
    run(300);
    CHECK(home_cover_visible());
    CHECK(is_bright());
    // 7. A Bluetooth scan holds the dim off but never wakes the display
    cover(false);
    run(DIM_MS + 4000);
    CHECK(is_dimmed());
    n = dims;
    stub_bt_working = true;
    run(20000);
    CHECK(is_dimmed());
    tap(120, 120);
    run(100);
    CHECK(is_bright());
    run(2 * DIM_MS);
    CHECK(dims == n);
    CHECK(is_bright());
    stub_bt_working = false;
    run(DIM_MS + 1000);
    CHECK(is_dimmed());
    CHECK(dims == n + 1);
    return 0;
}

static int tile_clicks;

// Two taps 80 ms apart
static void double_tap(int32_t x, int32_t y)
{
    press(x, y);
    run(50);
    down = false;
    run(80);
    press(x, y);
    run(50);
    down = false;
    run(500);
}
// 30 px in 300 ms: too slow for a swipe, too far for a tap, too short for a long press
static void slow_drag(void)
{
    press(150, 120);
    run(20);
    for (px = 150; px > 120; px -= 2)
        run(20);
    down = false;
    run(500);
}
static void count_click(lv_event_t *e)
{
    (void)e;
    tile_clicks++;
}

static uint32_t tile_index(void)
{
    return lv_obj_get_index(lv_tileview_get_tile_active(tv));
}

// A single tap on a device tile's background shows that device's cover, nothing else does
// The three cover buttons are visible, disabled unless on, and only an enabled one sends
static bool remote_check(bool on)
{
    static const char *const cmd[3] = { "previtem", "playpause", "nextitem" };
    static const int32_t bx[3] = { 32, 120, 208 };
    static const int32_t by[3] = { 100, 216, 100 };
    int calls = stub_remotes;
    for (int i = 0; i < 3; i++) {
        lv_point_t pt = { bx[i], by[i] };
        lv_obj_t *b = lv_indev_search_obj(lv_layer_top(), &pt);
        if (b && !lv_obj_has_flag(b, LV_OBJ_FLAG_CLICKABLE))
            b = lv_obj_get_parent(b);
        if (!b || lv_obj_has_flag(b, LV_OBJ_FLAG_HIDDEN) || lv_obj_has_state(b, LV_STATE_DISABLED) == on)
            return false;
        tap(bx[i], by[i]);
        if (!home_cover_visible())
            return false;
        if (on) {
            calls++;
            if (stub_remotes != calls || strcmp(stub_remote_cmd, cmd[i]))
                return false;
        } else if (stub_remotes != calls) {
            return false;
        }
    }
    return true;
}
// A label under obj shows this text
static bool has_text(lv_obj_t *obj, const char *text)
{
    if (lv_obj_check_type(obj, &lv_label_class) && strstr(lv_label_get_text(obj), text))
        return true;
    for (uint32_t i = 0; i < lv_obj_get_child_count(obj); i++)
        if (has_text(lv_obj_get_child(obj, (int32_t)i), text))
            return true;
    return false;
}
// Like has_text(), but only what is on the screen: hidden objects and their children don't count
static bool shown_text(lv_obj_t *obj, const char *text)
{
    if (lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN))
        return false;
    if (lv_obj_check_type(obj, &lv_label_class) && strstr(lv_label_get_text(obj), text))
        return true;
    for (uint32_t i = 0; i < lv_obj_get_child_count(obj); i++)
        if (shown_text(lv_obj_get_child(obj, (int32_t)i), text))
            return true;
    return false;
}
static bool shown_danger(lv_obj_t *obj)
{
    if (lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN))
        return false;
    if (lv_obj_get_style_border_width(obj, 0) &&
        lv_color_to_u32(lv_obj_get_style_border_color(obj, 0)) == lv_color_to_u32(lv_color_hex(TH_DANGER)))
        return true;
    for (uint32_t i = 0; i < lv_obj_get_child_count(obj); i++)
        if (shown_danger(lv_obj_get_child(obj, (int32_t)i)))
            return true;
    return false;
}
static lv_obj_t *find_class(lv_obj_t *obj, const lv_obj_class_t *c)
{
    if (lv_obj_check_type(obj, c))
        return obj;
    for (uint32_t i = 0; i < lv_obj_get_child_count(obj); i++) {
        lv_obj_t *f = find_class(lv_obj_get_child(obj, (int32_t)i), c);
        if (f)
            return f;
    }
    return NULL;
}
// The play button clears the progress bar, and the bar is one object that only changes its value
static int test_progress(void)
{
    lv_obj_t *bar, *play, *cover_view;
    lv_area_t ba, pa;
    int32_t before, after;
    lv_screen_load(pager);
    run(400);
    snprintf(stub_last_dev, sizeof(stub_last_dev), "usb");
    stub_timed = true;
    stub_pos = 20;
    cover(true);
    run(300);
    chip_open();
    CHECK(home_cover_visible());
    run(300);
    cover_view = lv_layer_top();
    bar = find_class(cover_view, &lv_bar_class);
    CHECK(bar);
    {
        lv_point_t pt = { 120, 216 };
        play = lv_indev_search_obj(cover_view, &pt);
        if (play && !lv_obj_has_flag(play, LV_OBJ_FLAG_CLICKABLE))
            play = lv_obj_get_parent(play);
    }
    CHECK(play);
    CHECK(!lv_obj_has_flag(bar, LV_OBJ_FLAG_HIDDEN));
    lv_obj_get_coords(bar, &ba);
    lv_obj_get_coords(play, &pa);
    // Visible area and the touch margin both clear the bar
    CHECK(pa.y1 - 6 > ba.y2);
    CHECK(pa.y2 <= 240 - 4);
    before = lv_bar_get_value(bar);
    CHECK(before == 100);
    // The position moves: same bar object, new value, and no hide in between
    stub_pos = 100;
    for (int i = 0; i < 10; i++) {
        run(100);
        CHECK(find_class(cover_view, &lv_bar_class) == bar);
        CHECK(!lv_obj_has_flag(bar, LV_OBJ_FLAG_HIDDEN));
    }
    after = lv_bar_get_value(bar);
    CHECK(after == 500 && after != before);
    // A new track has no position for a moment: the bar stays shown and rewinds, then comes back
    stub_timed = false;
    for (int i = 0; i < 15; i++) {
        run(100);
        CHECK(find_class(cover_view, &lv_bar_class) == bar);
        CHECK(!lv_obj_has_flag(bar, LV_OBJ_FLAG_HIDDEN));
    }
    CHECK(lv_bar_get_value(bar) == 0);
    stub_timed = true;
    stub_pos = 40;
    run(300);
    CHECK(find_class(cover_view, &lv_bar_class) == bar);
    CHECK(!lv_obj_has_flag(bar, LV_OBJ_FLAG_HIDDEN));
    CHECK(lv_bar_get_value(bar) == 200);
    // The cover changes (new serial): still the same bar
    cover(true);
    run(500);
    CHECK(find_class(cover_view, &lv_bar_class) == bar);
    CHECK(!lv_obj_has_flag(bar, LV_OBJ_FLAG_HIDDEN));
    stub_timed = false;
    stub_pos = 0;
    stub_last_dev[0] = '\0';
    return 0;
}
// Next track: the cover is gone for a moment and the new client joins the same device
static int test_track_change(void)
{
    const char *name = "Oleh\xe2\x80\x99s iPhone";
    int selects;
    lv_screen_load(pager);
    stub_clients = 0;
    run(400);
    // Chip: the sender's own name, else Connected, never AirPlay
    stub_clients = 1;
    run(3000);
    CHECK(has_text(pager, "Connected"));
    CHECK(!has_text(pager, "AirPlay  "));
    snprintf(stub_sender, sizeof(stub_sender), "%s", name);
    run(1500);
    CHECK(has_text(pager, name));
    CHECK(!has_text(pager, "Connected"));
    // The cover shows, a new track drops it for less than the grace: the overlay stays
    snprintf(stub_last_dev, sizeof(stub_last_dev), "usb");
    cover(true);
    run(300);
    tap(CHIP_X, CHIP_Y);
    CHECK(home_cover_visible());
    cover(false);
    for (int i = 0; i < 20; i++) {
        run(100);
        CHECK(home_cover_visible());
    }
    cover(true);
    run(4000);
    CHECK(home_cover_visible());
    // A new client on the device whose cover shows: no switch to the device screen
    selects = stub_selects;
    stub_clients = 0;
    run(1500);
    stub_clients = 1;
    for (int i = 0; i < 40; i++) {
        run(100);
        CHECK(home_cover_visible());
    }
    CHECK(stub_selects == selects);
    // The cover really ends: the overlay hides after the grace
    cover(false);
    run(500);
    CHECK(home_cover_visible());
    run(3000);
    CHECK(!home_cover_visible());
    stub_clients = 0;
    stub_sender[0] = '\0';
    stub_last_dev[0] = '\0';
    return 0;
}
// A sender connects to the USB device, its streaming chip opens the cover, the sender leaves
static void chip_open(void)
{
    lv_screen_load(pager);
    lv_tileview_set_tile_by_index(tv, 0, 0, LV_ANIM_OFF);
    stub_clients = 1;
    run(3000);
    tap(CHIP_X, CHIP_Y);
    stub_clients = 0;
    run(100);
}
static int test_chip_cover(void)
{
    int selects;
    lv_screen_load(pager);
    cover(false);
    stub_session = false;
    stub_clients = 1;
    snprintf(stub_sender, sizeof(stub_sender), "Oleh's iPhone");
    run(3000);
    CHECK(!home_cover_visible());
    // No session: the chip tap does nothing
    selects = stub_selects;
    tap(CHIP_X, CHIP_Y);
    CHECK(stub_selects == selects + 1);
    CHECK(!home_cover_visible());
    CHECK(!home_has_cover());
    // A live session without art: the overlay opens, empty art area, no placeholder text
    // A session alone never opens it, the overlay is still wanted from the earlier covers
    stub_session = true;
    run(300);
    CHECK(!home_cover_visible());
    selects = stub_selects;
    tap(CHIP_X, CHIP_Y);
    CHECK(stub_selects == selects + 1);
    CHECK(!strcmp(stub_selected, "usb"));
    CHECK(home_cover_visible());
    CHECK(!home_has_cover());
    CHECK(!has_text(lv_layer_top(), "No cover"));
    CHECK(!has_text(lv_layer_top(), "Nothing playing"));
    // No art: the logo and the sender's name, no controls
    snprintf(stub_host, sizeof(stub_host), "%s", "Oleh's iPhone");
    run(300);
    CHECK(shown_text(lv_layer_top(), "Oleh's iPhone"));
    CHECK(!shown_text(lv_layer_top(), LV_SYMBOL_PAUSE) && !shown_text(lv_layer_top(), LV_SYMBOL_PLAY));
    // It stays up for a long while without art
    for (int i = 0; i < 50; i++) {
        run(100);
        CHECK(home_cover_visible());
    }
    // The art arrives: it fills in, the overlay never closes, the controls are back
    cover(true);
    for (int i = 0; i < 30; i++) {
        run(100);
        CHECK(home_cover_visible());
    }
    CHECK(home_has_cover());
    CHECK(!shown_text(lv_layer_top(), "Oleh's iPhone"));
    CHECK(shown_text(lv_layer_top(), LV_SYMBOL_PAUSE) || shown_text(lv_layer_top(), LV_SYMBOL_PLAY));
    // A tap closes it as always
    tap(120, 120);
    CHECK(!home_cover_visible());
    CHECK(lv_screen_active() == pager);
    cover(false);
    run(3500);
    // Opened without art, the session ends: it closes as with a cover
    tap(CHIP_X, CHIP_Y);
    CHECK(home_cover_visible());
    stub_session = false;
    run(300);
    CHECK(!home_cover_visible());
    stub_clients = 0;
    stub_sender[0] = '\0';
    stub_host[0] = '\0';
    run(1500);
    return 0;
}
// SP_IDLE_MS of ui.c: back to the active device and its cover without touch
#define IDLE_MS 15000
// From a device screen with a cover, a long hold goes to idle and stays there: the cover
// comes back only on the idle timeout. The panel's own long press key may come with the lift
// of a press that LVGL took for a tap, or in the middle of LVGL's long press.
static int hold_from_device(bool lvgl_hold)
{
    int selects;

    // A sender that has been there a while, then as after a touch: no idle timeout pending
    stub_clients = 1;
    run(2000);
    lv_display_trigger_activity(NULL);
    cover(true);
    lv_screen_load(pager);
    run(400);
    home_cover_show(false);
    run(500);
    CHECK(lv_screen_active() == pager && !home_cover_visible());
    selects = stub_selects;
    press(BG_X, BG_Y);
    if (lvgl_hold) {
        run(700);
        stub_gesture = true;
        run(300);
        down = false;
    } else {
        run(250);
        down = false;
        stub_gesture = true;
    }
    run(1500);
    CHECK(home_active());
    CHECK(!home_cover_visible());
    CHECK(stub_selects == selects);
    run(IDLE_MS + 1000);
    CHECK(home_cover_visible());
    home_cover_show(false);
    cover(false);
    stub_clients = 0;
    run(500);
    return 0;
}
static int test_hold_idle(void)
{
    return hold_from_device(true) || hold_from_device(false);
}
// The timeout to the cover counts from the last touch or the last thing a device did
static int test_device_activity(void)
{
    stub_clients = 1;
    run(2000);
    lv_display_trigger_activity(NULL);
    stub_vol = 50;
    cover(true);
    lv_screen_load(pager);
    run(400);
    home_cover_show(false);
    run(500);
    // The volume changes on the device 10 s after the touch: no cover 15 s after the touch
    run(10000);
    stub_vol = 40;
    run(6000);
    CHECK(!home_cover_visible());
    // A sender's command (volume, pause) holds it off the same way
    stub_meta_activity++;
    run(12000);
    CHECK(!home_cover_visible());
    run(4000);
    CHECK(home_cover_visible());
    // A volume change on the device closes the cover and shows its page
    stub_vol = 45;
    run(1000);
    CHECK(!home_cover_visible() && lv_screen_active() == pager);
    run(IDLE_MS + 1000);
    CHECK(home_cover_visible());
    // So does a key of the device
    ui_media_key(NULL, false, KEY_NEXTSONG, 1);
    run(1000);
    CHECK(!home_cover_visible() && lv_screen_active() == pager);
    // Without Ethernet the timeout and a volume change stay on the idle screen
    stub_net_link = false;
    run(IDLE_MS + 1000);
    CHECK(home_active() && !home_cover_visible());
    stub_vol = 50;
    run(1000);
    CHECK(home_active());
    stub_net_link = true;
    // Nor without a sender
    stub_clients = 0;
    cover(false);
    run(2000);
    stub_vol = 40;
    run(1000);
    CHECK(home_active());
    run(IDLE_MS + 1000);
    CHECK(home_active());
    stub_vol = -1;
    run(500);
    return 0;
}
// The hearing warning's buttons
#define LOUD_CANCEL_X (120 - 50)
#define LOUD_RAISE_X (120 + 50)
#define LOUD_BTN_Y (120 + 50)
// Above 80% a device waits for a confirmation, which lasts 20 hours for that device
static int test_loud(void)
{
    lv_display_trigger_activity(NULL);
    stub_ndevs = 1;
    stub_vol = 80;
    run(3000);
    CHECK(!ui_loud_asking());
    // A volume key at 80%: it stays there and the warning asks
    ui_media_key(NULL, false, KEY_VOLUMEUP, 1);
    CHECK(ui_loud_asking() && stub_vol_set == 80);
    // As a finger would: the warning is drawn before it can be tapped
    run(100);
    tap(LOUD_CANCEL_X, LOUD_BTN_Y);
    CHECK(!ui_loud_asking() && stub_vol_set == 80);
    // The sender raises it to 95%: back to 80% and asked again
    stub_vol = 95;
    run(1000);
    CHECK(ui_loud_asking() && stub_vol_set == 80);
    stub_vol = 80;
    run(1000);
    // Raise goes to what was asked for, from then on it goes up freely
    tap(LOUD_RAISE_X, LOUD_BTN_Y);
    CHECK(!ui_loud_asking() && stub_vol_set == 95);
    stub_vol = 95;
    run(1000);
    ui_media_key(NULL, false, KEY_VOLUMEUP, 1);
    CHECK(!ui_loud_asking() && stub_vol_set == 100);
    stub_vol = 100;
    run(1000);
    CHECK(!ui_loud_asking());
    // 20 hours later a volume already above 80% stays, going down stays free too
    now += 20UL * 60UL * 60UL * 1000UL;
    run(1000);
    CHECK(!ui_loud_asking() && stub_vol_set == 100);
    ui_media_key(NULL, false, KEY_VOLUMEDOWN, 1);
    CHECK(!ui_loud_asking() && stub_vol_set == 95);
    // From 80% up it asks again
    stub_vol = 80;
    run(1000);
    ui_media_key(NULL, false, KEY_VOLUMEUP, 1);
    CHECK(ui_loud_asking() && stub_vol_set == 80);
    run(100);
    tap(LOUD_CANCEL_X, LOUD_BTN_Y);
    // Each device on its own: a speaker never confirmed asks for itself
    stub_vol = 80;
    stub_bt_only = true;
    run(3000);
    CHECK(!ui_loud_asking());
    ui_media_key("bt1", true, KEY_VOLUMEUP, 1);
    CHECK(ui_loud_asking() && stub_vol_set == 80 && !strcmp(stub_vol_dev, "bt1"));
    run(100);
    tap(LOUD_CANCEL_X, LOUD_BTN_Y);
    CHECK(!ui_loud_asking());
    stub_bt_only = false;
    stub_ndevs = 2;
    run(3000);
    // A device that shows up already at 100% stays there
    stub_vol = -1;
    run(1000);
    stub_vol = 100;
    stub_vol_set = -1;
    run(1000);
    CHECK(!ui_loud_asking() && stub_vol_set == -1);
    stub_vol = -1;
    run(3000);
    return 0;
}
// The AirPlay code view: its chip at the top of the device screen, the buttons at the bottom
#define PIN_CHIP_X (120 + 22)
#define PIN_CHIP_Y (120 - 72)
#define PIN_ON_X 120
#define PIN_NEW_X (120 - 48)
#define PIN_OFF_X (120 + 48)
#define PIN_BTN_Y (120 + 54)
static int test_pin(void)
{
    const char *code;

    lv_display_trigger_activity(NULL);
    stub_pins[0][0] = stub_pins[1][0] = '\0';
    lv_screen_load(pager);
    lv_tileview_set_tile_by_index(tv, 0, 0, LV_ANIM_OFF);
    run(1000);
    CHECK(!ui_pin_showing(&code));
    // The chip opens it: no code yet, Turn on sets one
    tap(PIN_CHIP_X, PIN_CHIP_Y);
    CHECK(ui_pin_showing(&code) && !code[0]);
    tap(PIN_ON_X, PIN_BTN_Y);
    CHECK(ui_pin_showing(&code) && strlen(code) == 4 && !strcmp(code, stub_pins[0]));
    // New code replaces it, Turn off clears it
    {
        char old[8];

        snprintf(old, sizeof(old), "%s", code);
        tap(PIN_NEW_X, PIN_BTN_Y);
        CHECK(ui_pin_showing(&code) && strlen(code) == 4 && strcmp(code, old) && !strcmp(code, stub_pins[0]));
    }
    tap(PIN_OFF_X, PIN_BTN_Y);
    CHECK(ui_pin_showing(&code) && !code[0] && !stub_pins[0][0]);
    // A tap beside the buttons closes it
    tap(120, 120 - 100);
    CHECK(!ui_pin_showing(&code));
    // A sender asks for the code of a device that has one: it shows by itself, then times out
    snprintf(stub_pins[1], sizeof(stub_pins[1]), "%s", "4821");
    snprintf(stub_pin_asked_dev, sizeof(stub_pin_asked_dev), "%s", "bt1");
    stub_pin_asked++;
    run(1000);
    CHECK(ui_pin_showing(&code) && !strcmp(code, "4821"));
    lv_display_trigger_activity(NULL);
    run(61000);
    CHECK(!ui_pin_showing(&code));
    // No code on the device: nothing to show
    snprintf(stub_pin_asked_dev, sizeof(stub_pin_asked_dev), "%s", "usb");
    stub_pin_asked++;
    run(1000);
    CHECK(!ui_pin_showing(&code));
    stub_pins[1][0] = '\0';
    run(1000);
    return 0;
}
// Keys of the USB headset and the Bluetooth speakers
static int test_keys(void)
{
    int n;

    lv_display_trigger_activity(NULL);
    stub_vol = 50;
    run(1000);
    n = stub_dev_remotes;
    ui_media_key(NULL, false, KEY_NEXTSONG, 1);
    CHECK(stub_dev_remotes == n + 1 && !strcmp(stub_remote_dev, "usb") && !strcmp(stub_remote_cmd, "nextitem"));
    ui_media_key(NULL, false, KEY_PREVIOUSSONG, 1);
    CHECK(!strcmp(stub_remote_cmd, "previtem"));
    // A speaker's play or pause button toggles its own sender
    ui_media_key("bt1", true, KEY_PLAYCD, 1);
    CHECK(stub_dev_remotes == n + 3 && !strcmp(stub_remote_dev, "bt1") && !strcmp(stub_remote_cmd, "playpause"));
    ui_media_key("bt1", true, KEY_PAUSECD, 1);
    CHECK(!strcmp(stub_remote_cmd, "playpause"));
    // An autorepeat sends nothing more, an unknown speaker nothing at all
    ui_media_key(NULL, false, KEY_NEXTSONG, 2);
    ui_media_key("Other speaker", true, KEY_NEXTSONG, 1);
    CHECK(stub_dev_remotes == n + 4);
    // Volume keys step the device's own volume, repeats too
    ui_media_key(NULL, false, KEY_VOLUMEUP, 1);
    CHECK(stub_vol_set == 55 && !strcmp(stub_vol_dev, "usb"));
    stub_vol = 55;
    ui_media_key(NULL, false, KEY_VOLUMEDOWN, 2);
    CHECK(stub_vol_set == 50);
    ui_media_key("bt1", true, KEY_VOLUMEUP, 1);
    CHECK(!strcmp(stub_vol_dev, "bt1"));
    stub_vol = -1;
    run(1000);
    return 0;
}
// A connected speaker's battery in its transport chip, read again every minute
static int test_battery(void)
{
    int lists = stub_bt_lists;

    run(1000);
    CHECK(!has_text(pager, LV_SYMBOL_BATTERY_3));
    stub_bt_battery = 60;
    run(1000);
    CHECK(has_text(pager, LV_SYMBOL_BATTERY_3));
    stub_bt_battery = -1;
    run(1000);
    CHECK(!has_text(pager, LV_SYMBOL_BATTERY_3) && !has_text(pager, LV_SYMBOL_BATTERY_EMPTY));
    // Speakers without a level of their own report 0: nothing either
    stub_bt_battery = 0;
    run(1000);
    CHECK(!has_text(pager, LV_SYMBOL_BATTERY_EMPTY));
    stub_bt_battery = -1;
    run(61000);
    CHECK(stub_bt_lists > lists);
    return 0;
}
// A speaker's device screen has the endless button right of the volume, the USB one none
#define AWAKE_X (120 + 68)
static bool awake_shown(bool on)
{
    lv_obj_t *l = find_class(lv_tileview_get_tile_active(tv), &lv_line_class);

    return l && lv_obj_has_state(lv_obj_get_parent(l), LV_STATE_CHECKED) == on;
}
static int test_awake(void)
{
    lv_display_trigger_activity(NULL);
    lv_screen_load(pager);
    lv_tileview_set_tile_by_index(tv, 0, 0, LV_ANIM_OFF);
    run(600);
    CHECK(!find_class(lv_tileview_get_tile_active(tv), &lv_line_class));
    lv_tileview_set_tile_by_index(tv, 1, 0, LV_ANIM_OFF);
    run(600);
    CHECK(awake_shown(false) && !stub_bt_awake);
    tap(AWAKE_X, 120);
    run(600);
    CHECK(stub_bt_awake && awake_shown(true));
    tap(AWAKE_X, 120);
    run(600);
    CHECK(!stub_bt_awake && awake_shown(false));
    lv_tileview_set_tile_by_index(tv, 0, 0, LV_ANIM_OFF);
    run(600);
    return 0;
}
static int test_tap(void)
{
    int selects, toasts;

    lv_screen_load(pager);
    run(400);
    CHECK(tile_index() == 0);
    // a. A tap on the background does nothing, the streaming chip opens the cover
    cover(true);
    run(200);
    CHECK(!home_cover_visible());
    tap(BG_X, BG_Y);
    CHECK(!home_cover_visible());
    CHECK(stub_selects == 0);
    chip_open();
    CHECK(home_cover_visible());
    CHECK(stub_selects == 1);
    CHECK(!strcmp(stub_selected, "usb"));
    // Only a single tap closes the cover: a swipe, a slow drag or a double tap keep it
    swipe_left();
    run(500);
    CHECK(home_cover_visible() && stub_selects == 1);
    swipe_right();
    run(500);
    CHECK(home_cover_visible() && stub_selects == 1);
    double_tap(120, 120);
    CHECK(home_cover_visible() && stub_selects == 1);
    slow_drag();
    CHECK(home_cover_visible() && stub_selects == 1);
    // b. Remote control buttons: greyed without DACP, a tap on them keeps the cover
    CHECK(remote_check(false));
    stub_remote = true;
    run(600);
    CHECK(remote_check(true));
    stub_remote = false;
    stub_remotes = 0;
    // A tap on the cover closes it, the tile is under it again
    tap(120, 120);
    CHECK(!home_cover_visible());
    CHECK(lv_screen_active() == pager);
    CHECK(stub_selects == 1);
    // A double tap on the background opens nothing
    double_tap(BG_X, BG_Y);
    CHECK(!home_cover_visible());
    CHECK(stub_selects == 1);
    // c. The AirPlay control only switches
    tap(SWITCH_X, SWITCH_Y);
    CHECK(stub_switches == 1);
    CHECK(stub_selects == 1);
    CHECK(!home_cover_visible());
    // d. A swipe to the next device scrolls, no click
    swipe_left();
    run(400);
    CHECK(tile_index() == 1);
    CHECK(stub_selects == 1);
    CHECK(!home_cover_visible());
    // e. A swipe off the first device: LVGL still clicks the tile on release, the gesture
    // keeps it from picking the cover
    lv_tileview_set_tile_by_index(tv, 0, 0, LV_ANIM_OFF);
    run(200);
    lv_obj_add_event_cb(lv_tileview_get_tile_active(tv), count_click, LV_EVENT_SHORT_CLICKED, NULL);
    swipe_right();
    run(400);
    CHECK(tile_clicks == 1);
    CHECK(stub_selects == 1);
    CHECK(!home_cover_visible());
    // f. Nothing playing: the tap does nothing, no toast
    cover(false);
    run(3000);
    CHECK(lv_screen_active() == pager);
    toasts = (int)lv_obj_get_child_count(lv_layer_top());
    selects = stub_selects;
    tap(BG_X, BG_Y);
    CHECK(stub_selects == selects);
    CHECK(!home_cover_visible());
    CHECK((int)lv_obj_get_child_count(lv_layer_top()) == toasts);
    // A long hold on the background is still a long hold, no tap
    selects = stub_selects;
    press(BG_X, BG_Y);
    run(1000);
    down = false;
    run(500);
    CHECK(stub_selects == selects);
    CHECK(home_active());
    CHECK(!test_progress());
    return test_hold_idle() || test_device_activity() || test_keys() || test_loud() || test_pin() || test_track_change() ||
           test_chip_cover() || test_battery() || test_awake();
}

// A device change must persist this many polls (SP_DEBOUNCE 3 of SP_POLL_MS 500), plus slack
#define SETTLE_MS 2000
#define POLL_MS 500

static int ntiles_shown(void)
{
    return (int)lv_obj_get_child_count(tv);
}

// A scenario starts on the pager with the device list as asked, display awake
static int bt_begin(int devs)
{
    cover(false);
    stub_bt_working = false;
    stub_vol = -1;
    stub_ndevs = devs;
    // The cover overlay stays wanted after its cover went (the next cover shows at once):
    // a scenario that opened it must not leave it open for the next one
    home_cover_show(false);
    lv_screen_load(pager);
    run(SETTLE_MS);
    lv_display_trigger_activity(NULL);
    CHECK(ntiles_shown() == (devs ? devs : 1));
    return 0;
}

static int bt_change(int devs)
{
    stub_ndevs = devs;
    lv_display_trigger_activity(NULL);
    run(SETTLE_MS);
    CHECK(ntiles_shown() == (devs ? devs : 1));
    return 0;
}

// The speaker connects (1 to 2 devices) and goes again (2 to 1), in one scenario
static int bt_cycle(void)
{
    CHECK(!bt_change(2));
    CHECK(!bt_change(1));
    return 0;
}

// Connecting a Bluetooth speaker adds an AirPlay device: the pager rebuilds its tiles
static int test_btconnect(bool v1)
{
    stub_bt_v1 = v1;
    // 0. Nothing is paired at start: the Bluetooth speaker is the first device
    if (from_empty) {
        stub_bt_only = true;
        CHECK(!bt_begin(0));
        CHECK(!bt_change(1));
        CHECK(!bt_change(0));
        stub_bt_only = false;
    }
    // a. The pager is on screen
    CHECK(!bt_begin(1));
    CHECK(!bt_change(2));
    // The reverse: the speaker disconnects
    CHECK(!bt_change(1));
    // b. The Bluetooth screen is up while the speaker connects, then it closes to the pager
    CHECK(!bt_begin(1));
    stub_bt_working = true;
    CHECK(!bt_change(2));
    stub_bt_working = false;
    lv_screen_load(pager);
    run(SETTLE_MS);
    CHECK(lv_screen_active() == pager);
    CHECK(!bt_change(1));
    // c. An AirPlay switch is sliding its thumb while the speaker connects
    stub_follow = true;
    CHECK(!bt_begin(2));
    tap(SWITCH_X, SWITCH_Y);
    CHECK(stub_switches > 0);
    run(50);
    CHECK(!bt_cycle());
    stub_follow = false;
    // d. A volume change from elsewhere is easing the ramp
    CHECK(!bt_begin(1));
    stub_vol = 30;
    run(POLL_MS);
    stub_vol = 80;
    run(POLL_MS + 20);
    CHECK(!bt_cycle());
    stub_vol = -1;
    // e. The cover overlay is up
    CHECK(!bt_begin(1));
    cover(true);
    run(SETTLE_MS);
    CHECK(!bt_change(2));
    chip_open();
    CHECK(home_cover_visible());
    CHECK(!bt_change(1));
    cover(false);
    run(SETTLE_MS);
    // Quick flaps: shorter than the debounce, nothing rebuilds, longer ones do
    CHECK(!bt_begin(1));
    for (int i = 0; i < 8; i++) {
        stub_ndevs = i % 2 ? 1 : 2;
        run(POLL_MS * 2);
    }
    stub_ndevs = 1;
    run(SETTLE_MS);
    CHECK(ntiles_shown() == 1);
    for (int i = 0; i < 6; i++) {
        stub_ndevs = i % 2 ? 1 : 2;
        run(POLL_MS * 4);
    }
    stub_ndevs = 2;
    run(SETTLE_MS);
    CHECK(ntiles_shown() == 2);
    CHECK(!bt_change(1));
    return 0;
}

#ifdef SP_TEST_REAL_BT_UI
// The paired list is the only child of the Bluetooth screen with the speaker rows
static lv_obj_t *bt_list(int rows)
{
    lv_obj_t *scr = lv_screen_active();

    for (uint32_t i = 0; i < lv_obj_get_child_count(scr); i++)
        if ((int)lv_obj_get_child_count(lv_obj_get_child(scr, i)) == rows)
            return lv_obj_get_child(scr, i);
    return NULL;
}

// Finger down on the list and dragged up, still down
static void bt_drag(void)
{
    press(120, 120);
    run(30);
    for (int i = 0; i < 8; i++) {
        py -= 12;
        run(20);
    }
    run(100);
}

// The paired list scrolls back to the top by itself, never under a finger
static int test_btscroll(void)
{
    lv_obj_t *l;
    int32_t y;

    stub_bt_rows = 6;
    lv_screen_load(pager);
    run(500);
    bt_ui_open();
    run(600);
    l = bt_list(6);
    CHECK(l);
    CHECK(lv_obj_get_scroll_y(l) == 0);
    // a. Scrolled down, it rests inside the rows (no empty space past the last one)
    bt_drag();
    down = false;
    run(300);
    y = lv_obj_get_scroll_y(l);
    CHECK(y > 0);
    CHECK(lv_obj_get_scroll_bottom(l) >= 0);
    // c. A rebuild while scrolled keeps the position
    stub_bt_rows = 7;
    run(600);
    l = bt_list(7);
    CHECK(l);
    CHECK(lv_obj_get_scroll_y(l) == y);
    // b. Left alone for 4.5 s: back at the top
    run(4500);
    CHECK(lv_obj_get_scroll_y(l) == 0);
    // c. A rebuild at the top stays at the top
    stub_bt_rows = 6;
    run(600);
    l = bt_list(6);
    CHECK(l);
    CHECK(lv_obj_get_scroll_y(l) == 0);
    // b. A finger held down on the list: no return
    bt_drag();
    y = lv_obj_get_scroll_y(l);
    CHECK(y > 0);
    // A change under the finger waits for the scroll to end, the rows stay
    stub_bt_rows = 7;
    run(600);
    CHECK(bt_list(6) == l && lv_obj_get_scroll_y(l) == y);
    stub_bt_rows = 6;
    run(9000);
    CHECK(lv_obj_get_scroll_y(l) == y);
    // The 4 s count from the release, not from the last touch
    down = false;
    run(300);
    y = lv_obj_get_scroll_y(l);
    CHECK(y > 0);
    run(3200);
    CHECK(lv_obj_get_scroll_y(l) == y);
    run(1000);
    CHECK(lv_obj_get_scroll_y(l) == 0);
    return 0;
}
// The back button's centre and the first row of the list
#define BACK_X 120
#define BACK_Y (120 - 88)
#define ROW_Y 82
// The '<' closes the list, and from the pairing and details views it returns to the list. The list
// scans by itself, the other views stop it.
static int test_btback_case(int rows, bool scrolled)
{
    stub_bt_rows = rows;
    lv_screen_load(pager);
    run(500);
    bt_ui_open();
    run(600);
    CHECK(bt_ui_active() && stub_bt_scanning);
    if (scrolled) {
        bt_drag();
        down = false;
        run(300);
        CHECK(lv_obj_get_scroll_y(bt_list(rows)) > 0);
    }
    tap(BACK_X, BACK_Y);
    run(500);
    CHECK(!bt_ui_active() && !stub_bt_scanning);
    // A found speaker under the paired ones opens the pairing view
    if (!rows) {
        stub_bt_found = 1;
        bt_ui_open();
        run(600);
        CHECK(bt_list(1));
        tap(120, ROW_Y);
        run(500);
        CHECK(bt_ui_active() && !stub_bt_scanning);
        tap(BACK_X, BACK_Y);
        run(500);
        CHECK(bt_ui_active() && stub_bt_scanning);
        tap(BACK_X, BACK_Y);
        run(500);
        CHECK(!bt_ui_active());
        stub_bt_found = 0;
    }
    // Details view
    if (rows) {
        bt_ui_open();
        run(600);
        CHECK(stub_bt_scanning && has_text(lv_screen_active(), "70%"));
        tap(120, ROW_Y);
        run(500);
        CHECK(bt_ui_active() && !stub_bt_scanning);
        tap(BACK_X, BACK_Y);
        run(500);
        CHECK(bt_ui_active());
        tap(BACK_X, BACK_Y);
        run(500);
        CHECK(!bt_ui_active());
    }
    return 0;
}

// Held on the idle screen's Bluetooth button: the controller's long press key opens the screens,
// the release clicks the button and opens them again
static int test_btback_hold(void)
{
    stub_bt_rows = 3;
    home_show();
    run(1500);
    CHECK(home_active());
    press(120 + 38, 120 + 58);
    run(400);
    stub_gesture = true;
    run(200);
    down = false;
    run(800);
    CHECK(bt_ui_active());
    tap(BACK_X, BACK_Y);
    run(500);
    CHECK(!bt_ui_active());
    CHECK(home_active());
    return 0;
}

static int test_btreadiness(void)
{
    stub_bt_rows = 1;
    stub_bt_ready = false;
    lv_screen_load(pager);
    run(500);
    bt_ui_open();
    run(600);
    CHECK(bt_ui_active() && !has_text(lv_screen_active(), "70%"));
    tap(120, ROW_Y);
    run(500);
    CHECK(has_text(lv_screen_active(), "Paired"));
    CHECK(!has_text(lv_screen_active(), "Connected"));
    stub_bt_ready = true;
    run(600);
    CHECK(has_text(lv_screen_active(), "Connected"));
    stub_bt_ready = false;
    run(600);
    CHECK(has_text(lv_screen_active(), "Paired"));
    CHECK(!has_text(lv_screen_active(), "Connected"));
    tap(BACK_X, BACK_Y);
    run(500);
    tap(BACK_X, BACK_Y);
    run(500);
    stub_bt_ready = true;
    return 0;
}
static int test_btback(void)
{
    static const int counts[] = { 0, 3, 6 };

    for (unsigned i = 0; i < sizeof(counts) / sizeof(counts[0]); i++) {
        CHECK(!test_btback_case(counts[i], false));
        if (counts[i] > 3)
            CHECK(!test_btback_case(counts[i], true));
    }
    CHECK(!test_btback_hold());
    CHECK(!test_btreadiness());
    return 0;
}
#endif

// Every screen and the cover overlay paint the idle background: same colour, opacity and glow image,
// and the same pixels in the corners, where no widget sits
static const int32_t bg_pts[][2] = { { 8, 8 }, { 231, 8 }, { 8, 231 }, { 231, 231 } };
static void shot(uint16_t *out)
{
    lv_obj_invalidate(lv_screen_active());
    run(600);
    lv_refr_now(NULL);
    for (unsigned i = 0; i < 4; i++)
        out[i] = frame[bg_pts[i][1] * 240 + bg_pts[i][0]];
}
static int bg_style(lv_obj_t *s)
{
    CHECK(lv_color_eq(lv_obj_get_style_bg_color(s, 0), lv_color_hex(TH_BG)));
    CHECK(lv_obj_get_style_bg_opa(s, 0) == LV_OPA_COVER);
    CHECK(lv_obj_get_style_bg_image_src(s, 0) == grad_idle());
    return 0;
}
static int test_bg(void)
{
    lv_obj_t *now_view = lv_obj_get_child(lv_layer_top(), 0);
    uint16_t want[4], got[4];
    CHECK(grad_idle());
    CHECK(!bg_style(pager));
    CHECK(!bg_style(now_view));
    // The logo alone first, then the idle screen fades in
    run(1000);
    CHECK(!home_active() && lv_screen_active() != pager && !shown_text(lv_screen_active(), "Seamless Point"));
    CHECK(!bg_style(lv_screen_active()));
    run(1500);
    CHECK(home_active());
    home_show();
    run(600);
    CHECK(home_active());
    CHECK(!bg_style(lv_screen_active()));
    // Without the Ethernet cable or an address a red plug shows instead of the IP
    stub_net_link = false;
    snprintf(stub_net_ip, sizeof(stub_net_ip), "%s", "192.168.1.7");
    run(1500);
    CHECK(!shown_text(lv_screen_active(), "IP") && shown_text(lv_screen_active(), "Disconnected") &&
          shown_danger(lv_screen_active()));
    stub_net_link = true;
    run(1500);
    CHECK(shown_text(lv_screen_active(), "IP  192.168.1.7") && !shown_text(lv_screen_active(), "Disconnected") &&
          !shown_danger(lv_screen_active()));
    stub_net_ip[0] = '\0';
    run(1500);
    CHECK(!shown_text(lv_screen_active(), "IP") && shown_text(lv_screen_active(), "Disconnected") &&
          shown_danger(lv_screen_active()));
    shot(want);
    CHECK(want[0] != lv_color_to_u16(lv_color_hex(TH_BG)) || want[3] != lv_color_to_u16(lv_color_hex(TH_BG)));
    lv_screen_load(pager);
    run(600);
    shot(got);
    CHECK(!memcmp(want, got, sizeof(want)));
#ifdef SP_TEST_REAL_BT_UI
    stub_bt_rows = 3;
    bt_ui_open();
    run(800);
    CHECK(bt_ui_active());
    CHECK(!bg_style(lv_screen_active()));
    shot(got);
    CHECK(!memcmp(want, got, sizeof(want)));
    bt_ui_close();
    run(800);
    lv_screen_load(pager);
    run(600);
#endif
    stub_session = true;
    home_cover_open();
    run(600);
    CHECK(home_cover_visible());
    CHECK(!home_has_cover());
    shot(got);
    CHECK(!memcmp(want, got, sizeof(want)));
    home_cover_show(false);
    return 0;
}
int main(int argc, char **argv)
{
    lv_display_t *disp;
    lv_indev_t *in;
    int rc;

    if (argc < 2 || argc > 4 || (strcmp(argv[1], "overlay") && strcmp(argv[1], "backlight") && strcmp(argv[1], "tap") &&
                                 strcmp(argv[1], "btconnect") && strcmp(argv[1], "btscroll") && strcmp(argv[1], "btback") && strcmp(argv[1], "bg"))) {
        fprintf(stderr, "usage: %s overlay|backlight|tap|btconnect [v1|v2 [empty]] | bg (btscroll, btback: sp-ui-bt-test)\n", argv[0]);
        return 2;
    }
    btconnect = !strcmp(argv[1], "btconnect");
    // The speaker is not there yet, the pager starts with the USB device only
    from_empty = btconnect && argc == 4 && !strcmp(argv[3], "empty");
    if (btconnect)
        stub_ndevs = from_empty ? 0 : 1;
    backlight = !strcmp(argv[1], "backlight");
    if (backlight) {
        snprintf(bl_dir, sizeof(bl_dir), "/tmp/sp-ui-test.XXXXXX");
        if (!mkdtemp(bl_dir) || !bl_write("max_brightness") || !bl_write("brightness"))
            return 2;
        setenv("SP_UI_BACKLIGHT", bl_dir, 1);
    } else {
        // Never the host's own backlight
        setenv("SP_UI_BACKLIGHT", "/nonexistent", 1);
    }
    lv_init();
    lv_tick_set_cb(tick);
    disp = lv_display_create(240, 240);
    lv_display_set_buffers(disp, buf, NULL, sizeof(buf), LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(disp, flush);
    in = lv_indev_create();
    lv_indev_set_type(in, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(in, read_cb);
    pager = lv_screen_active();
    // A sender on the USB device from the start, settled
    if (!strcmp(argv[1], "overlay") || !strcmp(argv[1], "backlight"))
        stub_clients = 1;
    ui_create(pager);
    tv = lv_obj_get_child(pager, 0);
    overlay = lv_obj_get_child(lv_layer_sys(), 0);
    if (!strcmp(argv[1], "btscroll") || !strcmp(argv[1], "btback")) {
#ifdef SP_TEST_REAL_BT_UI
        rc = !strcmp(argv[1], "btscroll") ? test_btscroll() : test_btback();
#else
        fprintf(stderr, "%s needs sp-ui-bt-test\n", argv[1]);
        rc = 2;
#endif
    } else if (!strcmp(argv[1], "bg")) {
        rc = test_bg();
    } else if (btconnect) {
        // Both AirPlay versions of the new device, or the one asked for
        rc = 0;
        if (argc < 3 || !strcmp(argv[2], "v2"))
            rc = test_btconnect(false);
        if (!rc && (argc < 3 || !strcmp(argv[2], "v1")))
            rc = test_btconnect(true);
    } else {
        rc = strcmp(argv[1], "tap") ? test() : test_tap();
    }
    ui_destroy();
    if (!rc && backlight && brightness() != 255) {
        fprintf(stderr, "brightness not restored on exit\n");
        rc = 1;
    }
    lv_deinit();
    if (backlight) {
        char path[96];

        snprintf(path, sizeof(path), "%s/max_brightness", bl_dir);
        unlink(path);
        snprintf(path, sizeof(path), "%s/brightness", bl_dir);
        unlink(path);
        rmdir(bl_dir);
    }
    printf("%s: %s\n", argv[1], rc ? "FAIL" : "PASS");
    return rc;
}
