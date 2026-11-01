#ifndef SP_TOUCH_Q_H
#define SP_TOUCH_Q_H
#include <stdbool.h>
#include <stdint.h>
// Touch reports from evdev events. Unlike LVGL's evdev driver, a press and release
// that arrive between two reads both reach LVGL, so quick taps are never lost.
#define TOUCH_Q_LEN 16
struct touch_sample {
    int x;
    int y;
    bool pressed;
};
struct touch_q {
    struct touch_sample cur;
    struct touch_sample q[TOUCH_Q_LEN];
    int head;
    int count;
};
// Feed one input_event (type, code, value)
void touch_q_event(struct touch_q *t, uint16_t type, uint16_t code, int32_t value);
// Oldest unread report, false when there is none
bool touch_q_pop(struct touch_q *t, struct touch_sample *out);
#endif /* SP_TOUCH_Q_H */
