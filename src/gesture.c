#include "gesture.h"

#include <fcntl.h>
#include <linux/input.h>
#include <unistd.h>

static int fd = -1;

void gesture_open(const char *path)
{
    if (fd >= 0)
        close(fd);
    fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
}

// The cst816s overlay maps the long press gesture to BTN_TOOL_TRIPLETAP (linux,keycodes),
// LVGL's evdev driver drops that key, so read it here
bool gesture_long_press(void)
{
    struct input_event ev;
    bool hit = false;

    if (fd < 0)
        return false;
    while (read(fd, &ev, sizeof(ev)) == (ssize_t)sizeof(ev))
        if (ev.type == EV_KEY && ev.code == BTN_TOOL_TRIPLETAP && ev.value == 1)
            hit = true;
    return hit;
}
