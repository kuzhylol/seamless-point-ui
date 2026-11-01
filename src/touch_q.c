#include "touch_q.h"

#include <linux/input.h>

static struct touch_sample *tail(struct touch_q *t)
{
    return &t->q[(t->head + t->count - 1) % TOUCH_Q_LEN];
}

// One report per SYN_REPORT. Moves with the same state merge, state changes are kept.
static void push(struct touch_q *t)
{
    if (t->count && tail(t)->pressed == t->cur.pressed) {
        *tail(t) = t->cur;
        return;
    }
    if (t->count == TOUCH_Q_LEN) {
        // Full: drop the oldest, the newest state matters most
        t->head = (t->head + 1) % TOUCH_Q_LEN;
        t->count--;
    }
    t->count++;
    *tail(t) = t->cur;
}

void touch_q_event(struct touch_q *t, uint16_t type, uint16_t code, int32_t value)
{
    switch (type) {
    case EV_ABS:
        if (code == ABS_X || code == ABS_MT_POSITION_X)
            t->cur.x = value;
        else if (code == ABS_Y || code == ABS_MT_POSITION_Y)
            t->cur.y = value;
        else if (code == ABS_MT_TRACKING_ID)
            t->cur.pressed = value != -1;
        break;
    case EV_KEY:
        // Gesture keys are read by gesture.c, only the touch itself counts here
        if (code == BTN_TOUCH || code == BTN_MOUSE)
            t->cur.pressed = value != 0;
        break;
    case EV_SYN:
        if (code == SYN_REPORT)
            push(t);
        break;
    default:
        break;
    }
}

bool touch_q_pop(struct touch_q *t, struct touch_sample *out)
{
    if (!t->count)
        return false;
    *out = t->q[t->head];
    t->head = (t->head + 1) % TOUCH_Q_LEN;
    t->count--;
    return true;
}
