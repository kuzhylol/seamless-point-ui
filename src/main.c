#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>

#include "lvgl.h"
#include "gesture.h"
#include "memlog.h"
#include "ratelimit.h"
#include "touch.h"
#include "ui.h"

#if LV_USE_LINUX_FBDEV
#include <linux/fb.h>
#endif
#if LV_USE_EVDEV
#include <linux/input.h>
#endif

#define SP_UI_RES 240
#define SP_UI_MAX_SLEEP_MS 50
// A loop pass this long delays touch handling, worth a log line
#define SP_UI_SLOW_MS 150
// Sustained slowness would print every pass, one line a minute is enough
#define SP_UI_SLOW_LOG_MS (60 * 1000)

static volatile sig_atomic_t g_run = 1;

static void on_signal(int sig)
{
    (void)sig;
    g_run = 0;
}

static uint32_t tick_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint32_t)(ts.tv_sec * 1000u + ts.tv_nsec / 1000000);
}

#if LV_USE_SDL

static lv_display_t *display_init(void)
{
    lv_display_t *d = lv_sdl_window_create(SP_UI_RES, SP_UI_RES);
    if (d)
        lv_sdl_window_set_title(d, "seamless-point-ui");
    return d;
}

static void input_init(void)
{
    lv_sdl_mouse_create();
}

#elif LV_USE_LINUX_FBDEV

// Stable names created by udev for the round display (99-seamless-point.rules)
#define SP_UI_FB_ROUND "/dev/fb-round"
#define SP_UI_TOUCH_ROUND "/dev/input/touch-round"
#define SP_UI_LONG_PRESS_MS 700

static lv_display_t *display_init(void)
{
    const char *path = getenv("SP_UI_FBDEV");
    struct fb_var_screeninfo vi;
    int fd;

    if (!path || !*path)
        path = access(SP_UI_FB_ROUND, F_OK) == 0 ? SP_UI_FB_ROUND : "/dev/fb0";

    // fbdev driver reports no errors, so probe the device first
    fd = open(path, O_RDWR | O_CLOEXEC);
    if (fd < 0 || ioctl(fd, FBIOGET_VSCREENINFO, &vi) < 0) {
        fprintf(stderr, "seamless-point-ui: cannot open framebuffer %s: %s\n", path,
                strerror(errno));
        if (fd >= 0)
            close(fd);
        return NULL;
    }
    close(fd);

    printf("fb: %s %ux%u %ubpp\n", path, vi.xres, vi.yres, vi.bits_per_pixel);
    if (vi.xres != SP_UI_RES || vi.yres != SP_UI_RES)
        fprintf(stderr, "seamless-point-ui: expected %dx%d framebuffer\n", SP_UI_RES, SP_UI_RES);

    lv_display_t *d = lv_linux_fbdev_create();
    if (d)
        lv_linux_fbdev_set_file(d, path);
    return d;
}

#if LV_USE_EVDEV

#define BITS_PER_LONG (8 * sizeof(unsigned long))
#define NLONGS(n) (((n) + BITS_PER_LONG - 1) / BITS_PER_LONG)
#define TEST_BIT(b, arr) (((arr)[(b) / BITS_PER_LONG] >> ((b) % BITS_PER_LONG)) & 1UL)

// touchscreen = absolute X axis + INPUT_PROP_DIRECT
static bool is_touch(const char *path)
{
    unsigned long ev[NLONGS(EV_CNT)] = {0};
    unsigned long abs[NLONGS(ABS_CNT)] = {0};
    unsigned long prop[NLONGS(INPUT_PROP_CNT)] = {0};
    bool ok = false;
    int fd = open(path, O_RDONLY | O_CLOEXEC);

    if (fd < 0)
        return false;
    if (ioctl(fd, EVIOCGBIT(0, sizeof(ev)), ev) >= 0 && TEST_BIT(EV_ABS, ev) &&
        ioctl(fd, EVIOCGBIT(EV_ABS, sizeof(abs)), abs) >= 0 &&
        (TEST_BIT(ABS_X, abs) || TEST_BIT(ABS_MT_POSITION_X, abs)) &&
        ioctl(fd, EVIOCGPROP(sizeof(prop)), prop) >= 0 && TEST_BIT(INPUT_PROP_DIRECT, prop))
        ok = true;
    close(fd);
    return ok;
}

static const char *find_touch(char *buf, size_t n, bool *fallback)
{
    *fallback = false;
    for (int i = 0; i < 32; i++) {
        snprintf(buf, n, "/dev/input/event%d", i);
        if (is_touch(buf))
            return buf;
    }
    if (access("/dev/input/event0", R_OK) == 0) {
        *fallback = true;
        return "/dev/input/event0";
    }
    return NULL;
}

static void input_init(void)
{
    char buf[64];
    bool fallback = false;
    const char *path = getenv("SP_UI_EVDEV");

    if ((!path || !*path) && access(SP_UI_TOUCH_ROUND, F_OK) == 0)
        path = SP_UI_TOUCH_ROUND;
    if (!path || !*path)
        path = find_touch(buf, sizeof(buf), &fallback);
    if (!path) {
        printf("touch: none\n");
        return;
    }
    // Not lv_evdev_create: it keeps only the last state, a quick tap between two reads is lost
    lv_indev_t *in = touch_create(path);

    if (!in) {
        fprintf(stderr, "seamless-point-ui: cannot open input %s, running without touch\n", path);
        return;
    }
    // LVGL's own long press opens Bluetooth, the controller gesture is only a bonus
    lv_indev_set_long_press_time(in, SP_UI_LONG_PRESS_MS);
    gesture_open(path);
    printf("touch: %s%s\n", path, fallback ? " (fallback, not detected as touchscreen)" : "");
}

#else

static void input_init(void)
{
    printf("touch: disabled (LV_USE_EVDEV=0)\n");
}

#endif /* LV_USE_EVDEV */

#else
#error "lvgl built without LV_USE_LINUX_FBDEV or LV_USE_SDL"
#endif

int main(void)
{
    struct sigaction sa;
    uint32_t slow_logged = 0;

    // Under systemd stdout is a pipe, line buffering keeps startup lines in time order
    setvbuf(stdout, NULL, _IOLBF, 0);
    lv_init();
    lv_tick_set_cb(tick_ms);

    if (!display_init()) {
        lv_deinit();
        return 1;
    }
    input_init();
    ui_create(lv_screen_active());
    memlog_init();

    // no SA_RESTART so usleep wakes up on signal
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = on_signal;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);

    while (g_run) {
        uint32_t t0 = tick_ms();
        uint32_t ms = lv_timer_handler();
        uint32_t spent = tick_ms() - t0;

        if (spent > SP_UI_SLOW_MS) {
            if (log_due(&slow_logged, tick_ms(), SP_UI_SLOW_LOG_MS))
                fprintf(stderr, "seamless-point-ui: slow loop pass %u ms\n", (unsigned)spent);
            memlog_note("slow");
        }
        if (ms > SP_UI_MAX_SLEEP_MS)
            ms = SP_UI_MAX_SLEEP_MS;
        usleep((ms ? ms : 1) * 1000);
    }

    ui_destroy();
    lv_deinit();
    return 0;
}
