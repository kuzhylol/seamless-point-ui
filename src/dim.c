#include "dim.h"

#include <dirent.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "lvgl.h"

#include "home.h"
#include "ratelimit.h"

#define SP_DIM_MS (5 * 60 * 1000)
#define SP_DIM_LEVEL 20
#define SP_DIM_FADE_MS 400
#define SP_DIM_WAKE_MS 150
// Same rate as the cover poll, a cover that shows up wakes the display at once
#define SP_DIM_POLL_MS 100
// A gesture key read right after the release still belongs to the waking touch
#define SP_DIM_SWALLOW_TAIL_MS 200
#define SP_DIM_LOG_MS 60000
#define SP_DIM_SYSFS "/sys/class/backlight"

struct dim_backend {
    const char *name;
    void (*set)(int32_t pct);
};

static lv_obj_t *overlay;
static lv_timer_t *timer;
static const struct dim_backend *backend;
static char bl_dir[PATH_MAX];
static char bl_path[PATH_MAX];
static int bl_max;
static int bl_written = -1;
static uint32_t write_logged;
static bool dimmed;
// The overlay holds a press: the waking touch, or one during the wake fade
static bool pressing;
static bool released;
static uint32_t released_at;
// Last time the display was woken or the cover was up, the 5 min count starts there too
static uint32_t bright_at;
static int32_t level = 100;

// Black over everything, content shows through at pct
static void overlay_set(int32_t pct)
{
    lv_obj_set_style_bg_opa(overlay, (lv_opa_t)((100 - pct) * 255 / 100), 0);
}

static void sysfs_set(int32_t pct)
{
    int v = bl_max * pct / 100;
    FILE *f;
    bool ok;

    if (v < 1)
        v = 1;
    if (v == bl_written)
        return;
    f = fopen(bl_path, "w");
    ok = f && fprintf(f, "%d\n", v) > 0;
    if (f && fclose(f) != 0)
        ok = false;
    bl_written = ok ? v : -1;
    if (!ok && log_due(&write_logged, lv_tick_get(), SP_DIM_LOG_MS))
        fprintf(stderr, "seamless-point-ui: cannot write %s\n", bl_path);
}

static const struct dim_backend overlay_backend = { "overlay", overlay_set };
static const struct dim_backend sysfs_backend = { "sysfs", sysfs_set };

// A backlight with levels and a writable brightness, fbtft's on/off one has max_brightness 0
static bool backlight_ok(const char *dir)
{
    char path[PATH_MAX];
    int max = 0;
    FILE *f;

    if ((size_t)snprintf(path, sizeof(path), "%s/max_brightness", dir) >= sizeof(path))
        return false;
    f = fopen(path, "r");
    if (!f)
        return false;
    if (fscanf(f, "%d", &max) != 1)
        max = 0;
    fclose(f);
    if (max <= 1)
        return false;
    if ((size_t)snprintf(path, sizeof(path), "%s/brightness", dir) >= sizeof(path))
        return false;
    if (access(path, W_OK) != 0)
        return false;
    memcpy(bl_path, path, sizeof(bl_path));
    snprintf(bl_dir, sizeof(bl_dir), "%s", dir);
    bl_max = max;
    return true;
}

// SP_UI_BACKLIGHT, else the first backlight with levels, else the overlay
static const struct dim_backend *backend_pick(void)
{
    const char *env = getenv("SP_UI_BACKLIGHT");
    char dir[PATH_MAX];
    struct dirent *e;
    DIR *d;

    if (env && *env) {
        if (backlight_ok(env))
            return &sysfs_backend;
        fprintf(stderr, "seamless-point-ui: %s has no brightness levels, dimming with an overlay\n", env);
        return &overlay_backend;
    }
    d = opendir(SP_DIM_SYSFS);
    if (!d)
        return &overlay_backend;
    while ((e = readdir(d))) {
        if (e->d_name[0] == '.')
            continue;
        if ((size_t)snprintf(dir, sizeof(dir), "%s/%s", SP_DIM_SYSFS, e->d_name) >= sizeof(dir))
            continue;
        if (backlight_ok(dir)) {
            closedir(d);
            return &sysfs_backend;
        }
    }
    closedir(d);
    return &overlay_backend;
}

static void level_exec(void *var, int32_t v)
{
    (void)var;
    level = v;
    backend->set(v);
}

// The overlay keeps a press it got until the release, so the finger never reaches below
static void wake_done(lv_anim_t *a)
{
    (void)a;
    if (!dimmed && !pressing)
        lv_obj_add_flag(overlay, LV_OBJ_FLAG_HIDDEN);
}

static void fade(int32_t to, uint32_t ms, lv_anim_completed_cb_t done)
{
    lv_anim_t a;

    lv_anim_delete(&level, NULL);
    lv_anim_init(&a);
    lv_anim_set_var(&a, &level);
    lv_anim_set_exec_cb(&a, level_exec);
    lv_anim_set_values(&a, level, to);
    lv_anim_set_duration(&a, ms);
    if (done)
        lv_anim_set_completed_cb(&a, done);
    lv_anim_start(&a);
}

static void wake(void)
{
    dimmed = false;
    bright_at = lv_tick_get();
    fade(100, SP_DIM_WAKE_MS, wake_done);
    fprintf(stderr, "seamless-point-ui: display on\n");
}

static void dim(void)
{
    dimmed = true;
    lv_obj_remove_flag(overlay, LV_OBJ_FLAG_HIDDEN);
    fade(SP_DIM_LEVEL, SP_DIM_FADE_MS, NULL);
    fprintf(stderr, "seamless-point-ui: display dimmed\n");
}

static void on_overlay(lv_event_t *e)
{
    if (lv_event_get_code(e) == LV_EVENT_PRESSED) {
        pressing = true;
        if (dimmed)
            wake();
        return;
    }
    // Released or lost: the next touch goes through once the wake fade is done
    pressing = false;
    released = true;
    released_at = lv_tick_get();
    if (!dimmed && level == 100)
        lv_obj_add_flag(overlay, LV_OBJ_FLAG_HIDDEN);
}

// Only a touch, the cover or dim_wake() wakes the display, lv_display_trigger_activity() only postpones the dim
static void poll_cb(lv_timer_t *t)
{
    (void)t;
    if (home_cover_visible()) {
        bright_at = lv_tick_get();
        if (dimmed)
            wake();
        return;
    }
    if (dimmed)
        return;
    if (lv_display_get_inactive_time(NULL) >= SP_DIM_MS && lv_tick_elaps(bright_at) >= SP_DIM_MS)
        dim();
}

void dim_wake(void)
{
    if (!timer)
        return;
    if (dimmed)
        wake();
    else
        bright_at = lv_tick_get();
}

void dim_init(void)
{
    backend = backend_pick();
    // Above the cover on lv_layer_top, takes every press while it shows
    overlay = lv_obj_create(lv_layer_sys());
    lv_obj_remove_style_all(overlay);
    lv_obj_set_size(overlay, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_bg_color(overlay, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(overlay, LV_OPA_TRANSP, 0);
    lv_obj_remove_flag(overlay, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_flag(overlay, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_event_cb(overlay, on_overlay, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(overlay, on_overlay, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(overlay, on_overlay, LV_EVENT_PRESS_LOST, NULL);
    // Full brightness, also after a run that ended dimmed
    level = 100;
    backend->set(level);
    bright_at = lv_tick_get();
    timer = lv_timer_create(poll_cb, SP_DIM_POLL_MS, NULL);
    if (backend == &sysfs_backend)
        fprintf(stderr, "seamless-point-ui: dim backend %s\n", bl_dir);
    else
        fprintf(stderr, "seamless-point-ui: dim backend %s\n", backend->name);
}

void dim_deinit(void)
{
    if (timer) {
        lv_timer_delete(timer);
        timer = NULL;
    }
    lv_anim_delete(&level, NULL);
    dimmed = false;
    pressing = false;
    if (!backend)
        return;
    level = 100;
    backend->set(level);
    lv_obj_add_flag(overlay, LV_OBJ_FLAG_HIDDEN);
}

bool dim_swallowing(void)
{
    return pressing || (released && lv_tick_elaps(released_at) < SP_DIM_SWALLOW_TAIL_MS);
}
