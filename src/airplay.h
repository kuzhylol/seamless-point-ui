#ifndef SP_AIRPLAY_H
#define SP_AIRPLAY_H

#include <stdbool.h>

// Selected AirPlay receiver: "v1" or "v2"
const char *airplay_get(void);

// Switch in the background via airplay-version-ctl, returns 0 if started
int airplay_set(const char *version);

// True while a switch is running (also reaps the finished child)
bool airplay_busy(void);

#endif /* SP_AIRPLAY_H */
