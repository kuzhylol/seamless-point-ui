#ifndef SP_DIM_H
#define SP_DIM_H

#include <stdbool.h>

// Dims the display to 20% after 5 min without touch, never while the now playing cover shows.
// A backlight with levels (SP_UI_BACKLIGHT, else the first in /sys/class/backlight) or a
// black overlay. The touch that wakes the display is swallowed. Call after home_init().
void dim_init(void);
// Full brightness again, stops the timer
void dim_deinit(void);
// A new AirPlay client or device: full brightness, the 5 min count starts again
void dim_wake(void);
// True while the waking touch is held and shortly after: ignore the controller's gestures
bool dim_swallowing(void);

#endif /* SP_DIM_H */
