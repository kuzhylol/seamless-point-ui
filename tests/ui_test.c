// Headless test of the dimming: the real ui.c, home.c and dim.c on a dummy 240x240 display
// with a fake tick and a scripted pointer. Usage: sp-ui-test overlay|backlight|tap
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "lvgl.h"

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
#define BTN_X 120
#define BTN_Y 184
// The tile's background, left of the volume value and inside the ring
#define BG_X 70
#define BG_Y 120

static uint32_t now = 1000;
static bool down;
static int32_t px, py;
static lv_obj_t *overlay;
static lv_obj_t *pager;
static lv_obj_t *tv;
static bool backlight;
static char bl_dir[64];
static int dims;
static bool was_visible;
static uint8_t buf[240 * 24 * 2];

static uint32_t tick(void)
{
    return now;
}

static void flush(lv_display_t *d, const lv_area_t *a, uint8_t *p)
{
    (void)a;
    (void)p;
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

static void tap(int32_t x, int32_t y)
{
    press(x, y);
    run(100);
    down = false;
    run(100);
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

static int test(void)
{
    int n;

    // 1. Without a cover: the 15 s timeout goes to the pager, dimmed at 30 s
    run(29500);
    CHECK(is_bright());
    CHECK(lv_screen_active() == pager);
    run(1500);
    CHECK(is_dimmed());
    CHECK(dims == 1);
    // 2. The waking tap doesn't press the button under it, the next tap does
    tap(BTN_X, BTN_Y);
    run(100);
    CHECK(is_bright());
    CHECK(stub_switches == 0);
    CHECK(lv_screen_active() == pager);
    tap(BTN_X, BTN_Y);
    CHECK(stub_switches == 1);
    // 3. A swipe and a long hold on the dimmed display do nothing
    run(31000);
    CHECK(is_dimmed());
    swipe_left();
    CHECK(lv_obj_get_index(lv_tileview_get_tile_active(tv)) == 0);
    CHECK(lv_screen_active() == pager);
    run(31000);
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
    run(5 * 60 * 1000);
    CHECK(dims == n);
    CHECK(is_bright());
    CHECK(home_cover_visible());
    // 5. Playback ends: 30 s at full brightness first, then one dim and no flapping
    cover(false);
    run(200);
    CHECK(!home_cover_visible());
    run(29300);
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
    run(31000);
    CHECK(is_dimmed());
    n = dims;
    stub_bt_working = true;
    run(20000);
    CHECK(is_dimmed());
    tap(120, 120);
    run(100);
    CHECK(is_bright());
    run(2 * 60 * 1000);
    CHECK(dims == n);
    CHECK(is_bright());
    stub_bt_working = false;
    run(31000);
    CHECK(is_dimmed());
    CHECK(dims == n + 1);
    return 0;
}

static int tile_clicks;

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
static int test_tap(void)
{
    int selects, toasts;

    lv_screen_load(pager);
    run(400);
    CHECK(tile_index() == 0);
    // a. Tap on the background: this device is picked and its cover shows
    cover(true);
    run(200);
    CHECK(!home_cover_visible());
    tap(BG_X, BG_Y);
    CHECK(home_cover_visible());
    CHECK(stub_selects == 1);
    CHECK(!strcmp(stub_selected, "usb"));
    // b. A tap on the cover closes it, the tile is under it again
    tap(120, 120);
    CHECK(!home_cover_visible());
    CHECK(lv_screen_active() == pager);
    CHECK(stub_selects == 1);
    // c. The AirPlay control only switches
    tap(BTN_X, BTN_Y);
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
    CHECK(stub_selects == selects + 1);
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
    return 0;
}

int main(int argc, char **argv)
{
    lv_display_t *disp;
    lv_indev_t *in;
    int rc;

    if (argc != 2 || (strcmp(argv[1], "overlay") && strcmp(argv[1], "backlight") && strcmp(argv[1], "tap"))) {
        fprintf(stderr, "usage: %s overlay|backlight|tap\n", argv[0]);
        return 2;
    }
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
    ui_create(pager);
    tv = lv_obj_get_child(pager, 0);
    overlay = lv_obj_get_child(lv_layer_sys(), 0);
    rc = strcmp(argv[1], "tap") ? test() : test_tap();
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
