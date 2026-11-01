#ifndef SP_COVER_H
#define SP_COVER_H
#include <stddef.h>
#include <stdint.h>
// Size of a sw x sh image scaled to fit a box x box square, aspect ratio kept
void cover_fit(int sw, int sh, int box, int *w, int *h);
// Decode a JPEG or PNG cover and scale it to fit box x box (cover_fit), RGB565.
// Returns a malloc'd buffer of *w * *h * 2 bytes, NULL when it can't be decoded
// (or the UI was built without libavcodec).
uint8_t *cover_decode(const uint8_t *data, size_t len, int box, int *w, int *h);
#endif /* SP_COVER_H */
