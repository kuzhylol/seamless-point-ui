#ifndef SP_META_H
#define SP_META_H

#include <stddef.h>
#include <stdint.h>

#include "airplay.h"

// shairport-sync metadata pipes of the AirPlay 2 devices: play state and cover art.
// Pipes are /tmp/sp-meta/<device> (SP_META_DIR overrides), one per v2 instance.

// Drain every pipe without blocking. Call often: the writer waits while a pipe is full.
void meta_poll(const struct airplay_dev *devs, int n);

// Cover (JPEG or PNG bytes) of the AirPlay 2 device that started playing first,
// NULL when no device plays or none has a cover. serial changes with the result.
const uint8_t *meta_cover(size_t *len, unsigned *serial);

#endif /* SP_META_H */
