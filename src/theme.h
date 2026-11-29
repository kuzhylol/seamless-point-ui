#ifndef SP_THEME_H
#define SP_THEME_H
#include <stdbool.h>
#include <stdint.h>
#include "lvgl.h"

#include "font.h"
#include "meta.h"

// Palette, every value exact in RGB565 (R and B multiples of 8, G of 4)
#define TH_BG 0x080C18         // every screen background
#define TH_SURFACE 0x182030    // buttons, rows, disabled
#define TH_SURFACE_HI 0x202C40 // arc tracks, secondary buttons
#define TH_OUTLINE 0x303C50    // inactive page dots
#define TH_TEXT 0xF0F4F8       // primary text
#define TH_TEXT_2 0xA8B4C8     // secondary text
#define TH_TEXT_3 0x707C90     // 12 px hints on TH_BG only
#define TH_PRIMARY 0x8070F8    // primary actions
#define TH_AP2 0x20C8E8        // AirPlay 2
#define TH_AP1 0xF8A030        // AirPlay classic
#define TH_BT 0x4890F8         // Bluetooth
#define TH_USB 0xF070B0        // USB
#define TH_SUCCESS 0x48D880    // connected, streaming
#define TH_WARNING 0xF8D040    // switching, connecting
#define TH_DANGER 0xF85858     // forget, failures
#define TH_DANGER_TEXT 0xF8A0A0 // text on the danger tint
#define TH_ON_ACCENT 0x080C18  // text and icons on filled accents

// Type scale, the default font where LVGL lacks a size
#if LV_FONT_MONTSERRAT_12
#define TH_FONT_CAPTION (&lv_font_montserrat_12)
#else
#define TH_FONT_CAPTION LV_FONT_DEFAULT
#endif
#define TH_FONT_BODY LV_FONT_DEFAULT
#if LV_FONT_MONTSERRAT_16
#define TH_FONT_LABEL (&lv_font_montserrat_16)
#else
#define TH_FONT_LABEL LV_FONT_DEFAULT
#endif
#if LV_FONT_MONTSERRAT_20
#define TH_FONT_TITLE (&lv_font_montserrat_20)
#else
#define TH_FONT_TITLE LV_FONT_DEFAULT
#endif
#if LV_FONT_MONTSERRAT_24
#define TH_FONT_ICON (&lv_font_montserrat_24)
#else
#define TH_FONT_ICON LV_FONT_DEFAULT
#endif
#if LV_FONT_MONTSERRAT_40
#define TH_FONT_HERO (&lv_font_montserrat_40)
#else
#define TH_FONT_HERO TH_FONT_ICON
#endif
// Song text in any language, FreeType
#define TH_FONT_SONG font_text()

// Every full-screen ring: r 114
#define TH_RING_D 228
#define TH_TOUCH_MIN 44

// Shared styles, call once before any other th_ function
void th_init(void);
// The common screen background: TH_BG with the idle glow, flat TH_BG when out of memory
void th_screen_bg(lv_obj_t *obj);
// Accent over TH_BG at pct percent
lv_color_t th_tint(uint32_t accent, uint8_t pct);
// Centred label at a centre offset
lv_obj_t *th_label(lv_obj_t *parent, const char *text, const lv_font_t *font, uint32_t color, int32_t x,
                   int32_t y);
// Rounded button with a centred label (child 0), press feedback, hit area at least 44 px high
lv_obj_t *th_pill(lv_obj_t *parent, const char *text, int32_t w, int32_t h, int32_t x, int32_t y, lv_color_t bg,
                  uint32_t fg, lv_event_cb_t cb, void *user);
// cb(user) once a single tap on obj is certain: a short press that stayed in place and no
// second touch within TH_TAP_MS. Double taps, swipes, drags and long presses never call it.
#define TH_TAP_MS 300
typedef void (*th_tap_cb)(void *user);
void th_on_tap(lv_obj_t *obj, th_tap_cb cb, void *user);
// A long hold took over the touch: drops a tap still waiting to count, and the lift of this
// touch is no tap either
void th_tap_cancel(void);
// Non-interactive capsule: tinted fill, accent text, optional leading dot
lv_obj_t *th_chip(lv_obj_t *parent, const char *text, uint32_t accent, bool dot, int32_t x, int32_t y);
void th_chip_set(lv_obj_t *chip, const char *text, uint32_t accent);
// Full-screen arc, not clickable, no knob
lv_obj_t *th_ring(lv_obj_t *parent, int32_t width, uint32_t track, uint32_t indicator);
// Back chevron at the top of a secondary view
lv_obj_t *th_back(lv_obj_t *parent, lv_event_cb_t cb);
// Short message on lv_layer_top above the cover, hides by itself, replaces the previous one
void th_toast(const char *sym, const char *text, uint32_t accent);
// A finger is on the touch screen now: lists and pages must not change under it
bool th_touching(void);
// Move an arc to v, eased over a quarter second with anim, replaces a running move
void th_arc_to(lv_obj_t *arc, int32_t v, bool anim);
// Icon of a kind of AirPlay sender
const char *th_host_icon(enum meta_host kind);
const char *th_battery_icon(int level);
// Lookup name for tests and renders
void th_name(lv_obj_t *obj, const char *name);
#endif /* SP_THEME_H */
