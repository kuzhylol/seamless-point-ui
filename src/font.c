#include "font.h"

#include <stdlib.h>

// Fonts from ttf-dejavu-sans and ttf-wqy-zenhei, SP_UI_FONT / SP_UI_FONT_CJK override
#define FONT_TEXT "/usr/share/fonts/truetype/DejaVuSans.ttf"
#define FONT_CJK "/usr/share/fonts/truetype/wqy-zenhei.ttc"
#define FONT_SIZE 14
#define FONT_SMALL 12

#if LV_USE_FREETYPE
static const char *env_or(const char *name, const char *def)
{
    const char *v = getenv(name);
    return (v && *v) ? v : def;
}

static lv_font_t *load(const char *path, uint32_t size)
{
    return lv_freetype_font_create(path, LV_FREETYPE_FONT_RENDER_MODE_BITMAP, size, LV_FREETYPE_FONT_STYLE_NORMAL);
}

// DejaVu, then CJK, then the built-in font in symbols, NULL without any font file
static const lv_font_t *chain(uint32_t size, const lv_font_t *symbols)
{
    lv_font_t *text = load(env_or("SP_UI_FONT", FONT_TEXT), size);
    lv_font_t *cjk = load(env_or("SP_UI_FONT_CJK", FONT_CJK), size);

    // Each font hands missing glyphs to the next one
    if (cjk)
        cjk->fallback = symbols;
    if (text)
        text->fallback = cjk ? cjk : symbols;
    return text ? text : cjk;
}
#endif

const lv_font_t *font_text(void)
{
#if LV_USE_FREETYPE
    static const lv_font_t *font;
    static bool tried;

    if (tried)
        return font ? font : LV_FONT_DEFAULT;
    tried = true;
    font = chain(FONT_SIZE, LV_FONT_DEFAULT);
    if (!font)
        LV_LOG_WARN("no FreeType fonts, song text is Latin only");
    return font ? font : LV_FONT_DEFAULT;
#else
    return LV_FONT_DEFAULT;
#endif
}

const lv_font_t *font_small(void)
{
#if LV_FONT_MONTSERRAT_12
    // Montserrat first: the UI's Latin and the LVGL symbols (DejaVu has its own U+F001),
    // the FreeType fonts for everything else in a sender's name
    static lv_font_t font;
    static bool ready;

    if (!ready) {
        ready = true;
        font = lv_font_montserrat_12;
#if LV_USE_FREETYPE
        font.fallback = chain(FONT_SMALL, NULL);
#endif
    }
    return &font;
#else
    return LV_FONT_DEFAULT;
#endif
}
