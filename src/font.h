#ifndef SP_FONT_H
#define SP_FONT_H
#include "lvgl.h"
// Font for song titles and artists: DejaVu Sans (Latin, Cyrillic, Greek, Hebrew, ...)
// with WenQuanYi Zen Hei for Chinese, Japanese and Korean, then the built-in font for
// symbols. LV_FONT_DEFAULT when LVGL has no FreeType or the fonts are missing.
const lv_font_t *font_text(void);
// Montserrat 12, then the same fonts at 12 px for the rest of Unicode: sender names
const lv_font_t *font_small(void);
#endif /* SP_FONT_H */
