#include "font.h"

#include <stdlib.h>

// Fonts from ttf-dejavu-sans and ttf-wqy-zenhei, SP_UI_FONT / SP_UI_FONT_CJK override
#define FONT_TEXT "/usr/share/fonts/truetype/DejaVuSans.ttf"
#define FONT_CJK "/usr/share/fonts/truetype/wqy-zenhei.ttc"
#define FONT_SIZE 14

#if LV_USE_FREETYPE
static const char *env_or(const char *name, const char *def)
{
    const char *v = getenv(name);
    return (v && *v) ? v : def;
}

static lv_font_t *load(const char *path)
{
    return lv_freetype_font_create(path, LV_FREETYPE_FONT_RENDER_MODE_BITMAP, FONT_SIZE,
                                   LV_FREETYPE_FONT_STYLE_NORMAL);
}
#endif

const lv_font_t *font_text(void)
{
#if LV_USE_FREETYPE
    static const lv_font_t *font;
    static bool tried;
    lv_font_t *text, *cjk;

    if (tried)
        return font ? font : LV_FONT_DEFAULT;
    tried = true;
    text = load(env_or("SP_UI_FONT", FONT_TEXT));
    cjk = load(env_or("SP_UI_FONT_CJK", FONT_CJK));
    // Each font hands missing glyphs to the next one
    if (cjk)
        cjk->fallback = LV_FONT_DEFAULT;
    if (text)
        text->fallback = cjk ? cjk : LV_FONT_DEFAULT;
    font = text ? text : cjk;
    if (!font)
        LV_LOG_WARN("no FreeType fonts, song text is Latin only");
    return font ? font : LV_FONT_DEFAULT;
#else
    return LV_FONT_DEFAULT;
#endif
}
