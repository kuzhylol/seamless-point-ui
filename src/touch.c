#include "touch.h"

#include <fcntl.h>
#include <linux/input.h>
#include <stdlib.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include "touch_q.h"

// How often LVGL reads the touch, its default follows the display refresh
#define TOUCH_READ_MS 10

struct touch {
    int fd;
    int min_x, max_x, min_y, max_y;
    struct touch_q q;
    struct touch_sample last;
};

// Raw range to screen pixels, like lv_evdev
static int32_t scale(int v, int in_min, int in_max, int32_t out_max)
{
    if (in_max > in_min)
        v = (int)((long)(v - in_min) * out_max / (in_max - in_min));
    return LV_CLAMP(0, v, out_max);
}

static void touch_read(lv_indev_t *indev, lv_indev_data_t *data)
{
    struct touch *t = lv_indev_get_driver_data(indev);
    lv_display_t *disp = lv_indev_get_display(indev);
    struct input_event ev[32];
    ssize_t r;

    while ((r = read(t->fd, ev, sizeof(ev))) > 0)
        for (size_t i = 0; i < (size_t)r / sizeof(ev[0]); i++)
            touch_q_event(&t->q, ev[i].type, ev[i].code, ev[i].value);
    // One report per call, LVGL calls again at once while more are queued
    touch_q_pop(&t->q, &t->last);
    data->continue_reading = t->q.count > 0;
    data->state = t->last.pressed ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
    data->point.x = scale(t->last.x, t->min_x, t->max_x, lv_display_get_horizontal_resolution(disp) - 1);
    data->point.y = scale(t->last.y, t->min_y, t->max_y, lv_display_get_vertical_resolution(disp) - 1);
}

static void range(int fd, unsigned axis, int *min, int *max)
{
    struct input_absinfo a;

    if (ioctl(fd, EVIOCGABS(axis), &a) == 0) {
        *min = a.minimum;
        *max = a.maximum;
    }
}

lv_indev_t *touch_create(const char *path)
{
    struct touch *t = calloc(1, sizeof(*t));
    lv_indev_t *in;

    if (!t)
        return NULL;
    t->fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (t->fd < 0) {
        free(t);
        return NULL;
    }
    range(t->fd, ABS_X, &t->min_x, &t->max_x);
    range(t->fd, ABS_Y, &t->min_y, &t->max_y);
    in = lv_indev_create();
    if (!in) {
        close(t->fd);
        free(t);
        return NULL;
    }
    lv_indev_set_type(in, LV_INDEV_TYPE_POINTER);
    lv_indev_set_driver_data(in, t);
    lv_indev_set_read_cb(in, touch_read);
    lv_timer_set_period(lv_indev_get_read_timer(in), TOUCH_READ_MS);
    return in;
}
