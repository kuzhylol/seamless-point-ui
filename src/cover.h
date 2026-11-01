#ifndef SP_COVER_H
#define SP_COVER_H

#include <stddef.h>
#include <stdint.h>

// Decode a JPEG or PNG cover and scale it to size x size RGB565, cropped to the centre.
// Returns a malloc'd buffer of size * size * 2 bytes, NULL when it can't be decoded
// (or the UI was built without libavcodec).
uint8_t *cover_decode(const uint8_t *data, size_t len, int size);

#endif /* SP_COVER_H */
