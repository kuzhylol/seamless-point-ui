#ifndef SP_META_H
#define SP_META_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "airplay.h"
// shairport-sync metadata pipes of the AirPlay 2 devices: play state and cover art.
// Pipes are /tmp/sp-meta/<device> (SP_META_DIR overrides), one per v2 instance.
struct meta_now {
    char title[128];
    char artist[128];
    double elapsed;   // seconds at `at`
    double duration;  // seconds, 0 when unknown
    unsigned long at; // CLOCK_MONOTONIC ms of `elapsed`
    bool has_elapsed;
    bool paused;
    bool remote;      // the source accepts DACP remote control
};
// Drain every pipe without blocking. Call often: the writer waits while a pipe is full.
void meta_poll(const struct airplay_dev *devs, int n);
// Cover (JPEG or PNG bytes) of the AirPlay 2 device that started playing first,
// NULL when no device plays or none has a cover. serial changes with the result.
const uint8_t *meta_cover(size_t *len, unsigned *serial);
// Device id of the last cover meta_cover() returned, kept after playback ends, "" before
const char *meta_last_device(void);
// Now playing details of the device meta_cover() picked, NULL when there is none
const struct meta_now *meta_now(void);
// Track position in seconds, advanced from the last report while playing
double meta_position(const struct meta_now *now);
// Send a DACP command ("playpause", "nextitem", "previtem") to that device's source
bool meta_remote(const char *cmd);
#endif /* SP_META_H */
