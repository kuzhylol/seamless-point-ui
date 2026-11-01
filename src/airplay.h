#ifndef SP_AIRPLAY_H
#define SP_AIRPLAY_H

#include <stdbool.h>

#define AIRPLAY_DEV_MAX 8

struct airplay_dev {
    char id[32];   // shairport-sync instance: "usb" or BT MAC without colons
    char name[64];
    char card[32]; // USB: ALSA card id
    bool bt;
    int clients;   // AirPlay senders connected to its receiver now
};

// Selected AirPlay receiver of a device: "v1" or "v2"
const char *airplay_get(const char *dev);

// Switch a device in the background via airplay-version-ctl, returns 0 if started
int airplay_set(const char *dev, const char *version);

// Device being switched, NULL when idle (also reaps the finished child)
const char *airplay_busy(void);

// Connected devices (USB first) with their AirPlay clients, returns the count
int airplay_devices(struct airplay_dev *out, int max);

#endif /* SP_AIRPLAY_H */
