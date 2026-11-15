#ifndef SP_GRAD_H
#define SP_GRAD_H
#include <stdint.h>
#include "lvgl.h"
// Soft radial glows over a dark base, pre-rendered into 240x240 RGB565 with an ordered
// dither: LVGL's own gradients band at 16 bpp. Shown as a bg_image, rendered only when the
// colours change, so nothing is drawn per frame.
#define GRAD_W 240
#define GRAD_H 240
struct grad_spot {
    int32_t x, y;   // centre offset from the screen centre
    int32_t r;      // radius, the glow is gone there
    uint32_t color; // 0xRRGGBB
    uint8_t pct;    // colour over the base at the centre, percent
};
// One buffer each, allocated on first use and reused
enum grad_slot {
    GRAD_IDLE,
    GRAD_NOW,
    GRAD_SLOTS,
};
// Render n spots over base into px (GRAD_W x GRAD_H)
void grad_render(uint16_t *px, uint32_t base, const struct grad_spot *s, int n);
// The slot's image with these spots over TH_BG, re-rendered only when they changed.
// NULL when out of memory: keep the flat background.
const lv_image_dsc_t *grad_get(enum grad_slot slot, const struct grad_spot *s, int n);
// The background of every screen: the idle screen's brand violet from the top left and
// AirPlay cyan from the bottom right over TH_BG
#define GRAD_IDLE_SPOTS 2
extern const struct grad_spot grad_idle_glow[GRAD_IDLE_SPOTS];
const lv_image_dsc_t *grad_idle(void);
// Dark background colour (0xRRGGBB) from a cover's dominant colour, RGB565 pixels
uint32_t grad_cover_tint(const uint8_t *rgb565, int w, int h);
#endif /* SP_GRAD_H */
