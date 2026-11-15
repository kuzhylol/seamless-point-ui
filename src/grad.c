#include "grad.h"

#include <stdlib.h>
#include <string.h>

// Public but not pulled in by lvgl.h
#include "src/misc/cache/instance/lv_image_cache.h"

#include "theme.h"

#define GRAD_MAX_SPOTS 4
// Fixed point of the falloff, 1.0
#define GRAD_ONE 4096
// Greyscale covers get a neutral blue-grey
#define GRAD_GREY_TINT 0x141C2C

struct slot {
    lv_image_dsc_t dsc;
    uint16_t *px;
    struct grad_spot spots[GRAD_MAX_SPOTS];
    int n;
    bool ready;
};

const struct grad_spot grad_idle_glow[GRAD_IDLE_SPOTS] = { { -70, -80, 170, TH_PRIMARY, 18 }, { 80, 90, 150, TH_AP2, 10 } };
static struct slot slots[GRAD_SLOTS];

static const uint8_t bayer[4][4] = { { 0, 8, 2, 10 }, { 12, 4, 14, 6 }, { 3, 11, 1, 9 }, { 15, 7, 13, 5 } };

static int chan(uint32_t c, int shift)
{
    return (int)(c >> shift & 0xFF);
}

void grad_render(uint16_t *px, uint32_t base, const struct grad_spot *s, int n)
{
    int br = chan(base, 16), bg = chan(base, 8), bb = chan(base, 0);

    for (int y = 0; y < GRAD_H; y++) {
        for (int x = 0; x < GRAD_W; x++) {
            // Channels in 8.4 fixed point
            int64_t r = br * 16, g = bg * 16, b = bb * 16;
            int d = bayer[y & 3][x & 3];
            int r5, g6, b5;

            for (int i = 0; i < n; i++) {
                int64_t dx = x - (GRAD_W / 2 + s[i].x), dy = y - (GRAD_H / 2 + s[i].y);
                int64_t d2 = dx * dx + dy * dy, r2 = (int64_t)s[i].r * s[i].r;
                int64_t t, f;

                if (d2 >= r2)
                    continue;
                // (1 - d²/r²)², smooth to zero at the rim without a sqrt
                t = GRAD_ONE - d2 * GRAD_ONE / r2;
                f = t * t / GRAD_ONE * s[i].pct;
                r += (chan(s[i].color, 16) - br) * 16 * f / (100 * GRAD_ONE);
                g += (chan(s[i].color, 8) - bg) * 16 * f / (100 * GRAD_ONE);
                b += (chan(s[i].color, 0) - bb) * 16 * f / (100 * GRAD_ONE);
            }
            // 5-bit red and blue steps are 8 levels (128 in 8.4), 6-bit green 4 (64)
            r5 = (int)((r + d * 8) / 128);
            g6 = (int)((g + d * 4) / 64);
            b5 = (int)((b + d * 8) / 128);
            r5 = r5 < 0 ? 0 : r5 > 31 ? 31 : r5;
            g6 = g6 < 0 ? 0 : g6 > 63 ? 63 : g6;
            b5 = b5 < 0 ? 0 : b5 > 31 ? 31 : b5;
            px[y * GRAD_W + x] = (uint16_t)(r5 << 11 | g6 << 5 | b5);
        }
    }
}

// Field by field, the struct has padding
static bool same(const struct slot *g, const struct grad_spot *s, int n)
{
    if (!g->ready || g->n != n)
        return false;
    for (int i = 0; i < n; i++)
        if (g->spots[i].x != s[i].x || g->spots[i].y != s[i].y || g->spots[i].r != s[i].r ||
            g->spots[i].color != s[i].color || g->spots[i].pct != s[i].pct)
            return false;
    return true;
}

const lv_image_dsc_t *grad_get(enum grad_slot slot, const struct grad_spot *s, int n)
{
    struct slot *g = &slots[slot];

    if (n > GRAD_MAX_SPOTS)
        n = GRAD_MAX_SPOTS;
    if (same(g, s, n))
        return &g->dsc;
    if (!g->px && !(g->px = malloc(GRAD_W * GRAD_H * 2)))
        return NULL;
    // A cached decode of the old pixels must not be drawn
    if (g->ready)
        lv_image_cache_drop(&g->dsc);
    grad_render(g->px, TH_BG, s, n);
    memcpy(g->spots, s, sizeof(*s) * (size_t)n);
    g->n = n;
    g->ready = true;
    g->dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    g->dsc.header.cf = LV_COLOR_FORMAT_RGB565;
    g->dsc.header.w = GRAD_W;
    g->dsc.header.h = GRAD_H;
    g->dsc.header.stride = GRAD_W * 2;
    g->dsc.data_size = GRAD_W * GRAD_H * 2;
    g->dsc.data = (const uint8_t *)g->px;
    return &g->dsc;
}

const lv_image_dsc_t *grad_idle(void)
{
    return grad_get(GRAD_IDLE, grad_idle_glow, GRAD_IDLE_SPOTS);
}
uint32_t grad_cover_tint(const uint8_t *rgb565, int w, int h)
{
    // Saturation-weighted mean over every 4th pixel of every 4th row, grey barely counts
    uint64_t sr = 0, sg = 0, sb = 0, sw = 0;
    lv_color_hsv_t hsv;
    lv_color_t c;

    for (int y = 0; y < h; y += 4) {
        for (int x = 0; x < w; x += 4) {
            const uint8_t *p = rgb565 + ((size_t)y * (size_t)w + (size_t)x) * 2;
            uint16_t v = (uint16_t)(p[0] | p[1] << 8);
            int r = (v >> 8) & 0xF8, g = (v >> 3) & 0xFC, b = (v << 3) & 0xF8;
            int mx = r > g ? (r > b ? r : b) : (g > b ? g : b);
            int mn = r < g ? (r < b ? r : b) : (g < b ? g : b);
            uint32_t wgt = (uint32_t)(mx - mn) * (uint32_t)mx / 255 + 1;

            sr += (uint64_t)r * wgt;
            sg += (uint64_t)g * wgt;
            sb += (uint64_t)b * wgt;
            sw += wgt;
        }
    }
    if (!sw)
        return GRAD_GREY_TINT;
    hsv = lv_color_rgb_to_hsv((uint8_t)(sr / sw), (uint8_t)(sg / sw), (uint8_t)(sb / sw));
    if (hsv.s < 15)
        return GRAD_GREY_TINT;
    c = lv_color_hsv_to_rgb(hsv.h, hsv.s > 70 ? 70 : hsv.s, 24);
    return (uint32_t)c.red << 16 | (uint32_t)c.green << 8 | c.blue;
}
