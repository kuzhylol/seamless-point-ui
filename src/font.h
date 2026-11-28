#ifndef SP_FONT_H
#define SP_FONT_H
#include "lvgl.h"
// Font for song titles and artists: DejaVu Sans (Latin, Cyrillic, Greek, Hebrew, ...)
// with WenQuanYi Zen Hei for Chinese, Japanese and Korean, then the built-in font for
// symbols. LV_FONT_DEFAULT when LVGL has no FreeType or the fonts are missing.
const lv_font_t *font_text(void);
// Ubuntu Medium 12, then Montserrat 12 for the LVGL symbols, then the song fonts at 12 px for
// the rest of Unicode: short UI text and sender names. Montserrat 12 first without Ubuntu.
const lv_font_t *font_small(void);
// Ubuntu Medium 14, then Montserrat 14: short UI text such as the IP address
const lv_font_t *font_body(void);
#endif /* SP_FONT_H */
