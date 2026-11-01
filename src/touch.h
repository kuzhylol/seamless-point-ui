#ifndef SP_TOUCH_H
#define SP_TOUCH_H
#include "lvgl.h"
// LVGL pointer on an evdev touchscreen that keeps every press and release (touch_q.h)
lv_indev_t *touch_create(const char *path);
#endif /* SP_TOUCH_H */
