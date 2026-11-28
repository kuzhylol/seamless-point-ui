#ifndef SP_META_H
#define SP_META_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "airplay.h"
// shairport-sync metadata pipes of the AirPlay devices: play state, cover art and the sender.
// Pipes are /tmp/sp-meta/<device> (SP_META_DIR overrides), one per instance, v1 or v2.
// Everything belongs to the sender's session and is dropped when it ends: disconnect,
// aend after a stop, the instance stopping or the sender's connection gone for 3 s.
struct meta_now {
    char title[128];
    char artist[128];
    double elapsed;   // seconds at `at`
    double duration;  // seconds, 0 when unknown
    unsigned long at; // CLOCK_MONOTONIC ms of `elapsed`
    bool has_elapsed;
    bool paused;
    bool remote;      // a command reaches the sender: DACP (classic) or the AirPlay 2 command FIFO
    char host_name[64];  // sender's name ("Oleh's iPhone"), "" when unknown
    char host_model[32]; // AirPlay 2 model ("iPhone14,2"), "" when unknown
    char host_agent[96]; // classic user agent ("iTunes/12.12 (Macintosh; ...)"), "" when unknown
};
// Kind of sender, from the model, the user agent or the name
enum meta_host {
    META_HOST_AIRPLAY,
    META_HOST_IPHONE,
    META_HOST_IPAD,
    META_HOST_IPOD,
    META_HOST_MAC,
    META_HOST_PC,
    META_HOST_APPLE_TV,
    META_HOST_HOMEPOD,
};
// Drain every pipe without blocking. Call often: the writer waits while a pipe is full.
// devs[i].clients ends a session whose sender stayed disconnected.
void meta_poll(const struct airplay_dev *devs, int n);
// Cover (JPEG or PNG bytes) of the device meta_select() picked, else of the device that
// started playing first. NULL when no device plays or none has a cover. serial changes with the result.
const uint8_t *meta_cover(size_t *len, unsigned *serial);
// Device id of the last cover meta_cover() returned, kept after playback ends, "" before
const char *meta_last_device(void);
// Now playing details of the device meta_cover() picked, NULL when there is none
const struct meta_now *meta_now(void);
// Now playing details of one device's session, NULL when it has none
const struct meta_now *meta_device(const char *id);
// Name of the sender connected to that device, kept across tracks and reconnects, "" when none
const char *meta_sender(const char *id);
// Show this device's cover and now playing instead of the automatic pick, until its
// session ends or it stops. False and no change when it has no cover now.
bool meta_select(const char *id);
// Same, also before its cover arrives: such a pick lasts while the session is open, meta_now()
// answers for it and meta_cover() has no bytes until the art comes. False when it has no session.
bool meta_pick(const char *id);
// Sender kind: the model prefix, then the user agent, then the name, else META_HOST_AIRPLAY
enum meta_host meta_host_kind(const struct meta_now *now);
// "iPhone", "iPad", "iPod", "Mac", "PC", "Apple TV", "HomePod" or "AirPlay"
const char *meta_host_type(enum meta_host kind);
// Sender's own name, else its kind ("iPhone"), else an unknown model, else "AirPlay"
const char *meta_host_label(const struct meta_now *now);
// Track position in seconds, advanced from the last report while playing
double meta_position(const struct meta_now *now);
// Send a command ("playpause", "nextitem", "previtem") to that device's source, over DACP or, for AirPlay 2, the <device>.remote FIFO
bool meta_remote(const char *cmd);
// Same for the sender of one device's session, false when it has none or no remote control
bool meta_remote_device(const char *id, const char *cmd);
// Changes when a sender changes its volume, pauses or resumes, on any device
unsigned meta_activity(void);
// Changes when a sender has to ask for a device's password (pinr), *id the device asked last
unsigned meta_pin_asked(const char **id);
#endif /* SP_META_H */
