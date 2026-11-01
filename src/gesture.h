#ifndef SP_GESTURE_H
#define SP_GESTURE_H

#include <stdbool.h>

// Read hardware gestures from the touch device, next to the LVGL pointer
void gesture_open(const char *path);

// True once per CST816S long press since the last call
bool gesture_long_press(void);

#endif /* SP_GESTURE_H */
