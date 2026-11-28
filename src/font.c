#include "font.h"

#include <stdlib.h>

// Fonts from ttf-dejavu-sans, ttf-wqy-zenhei and ttf-ubuntu-sans, SP_UI_FONT, SP_UI_FONT_CJK
// and SP_UI_FONT_UI override
#define FONT_TEXT "/usr/share/fonts/truetype/DejaVuSans.ttf"
#define FONT_CJK "/usr/share/fonts/truetype/wqy-zenhei.ttc"
#define FONT_UI "/usr/share/fonts/truetype/Ubuntu-M.ttf"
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

// Ubuntu Medium has no glyphs in the LVGL symbol range, they come from next, NULL without the file
static const lv_font_t *ui_font(uint32_t size, const lv_font_t *next)
{
#if LV_USE_FREETYPE
    lv_font_t *ui = load(env_or("SP_UI_FONT_UI", FONT_UI), size);

    if (ui)
        ui->fallback = next;
    return ui;
#else
    (void)size;
    (void)next;
    return NULL;
#endif
}

#if LV_FONT_MONTSERRAT_12
// The built-in font's LVGL symbols (U+F000 to U+F8FF), nothing else. Ubuntu Medium has an old
// Mac "fi" ligature at U+F001, LV_SYMBOL_AUDIO: in front of it this keeps every symbol LVGL's.
static bool symbol_glyph(const lv_font_t *f, lv_font_glyph_dsc_t *dsc, uint32_t letter, uint32_t next)
{
    if (letter < 0xF000 || letter > 0xF8FF)
        return false;
    return lv_font_montserrat_12.get_glyph_dsc(f, dsc, letter, next);
}
#endif

const lv_font_t *font_small(void)
{
#if LV_FONT_MONTSERRAT_12
    // Montserrat before DejaVu: the LVGL symbols (DejaVu has its own U+F001), the FreeType
    // fonts for everything else in a sender's name
    static lv_font_t font, symbols;
    static const lv_font_t *ui;
    static bool ready;

    if (!ready) {
        ready = true;
        font = lv_font_montserrat_12;
#if LV_USE_FREETYPE
        font.fallback = chain(FONT_SMALL, NULL);
#endif
        ui = ui_font(FONT_SMALL, &font);
        if (ui) {
            // Ubuntu's lines: the symbols sit on them as any other glyph
            symbols = lv_font_montserrat_12;
            symbols.get_glyph_dsc = symbol_glyph;
            symbols.line_height = ui->line_height;
            symbols.base_line = ui->base_line;
            symbols.fallback = ui;
        }
    }
    return ui ? &symbols : &font;
#else
    return LV_FONT_DEFAULT;
#endif
}

const lv_font_t *font_body(void)
{
    static const lv_font_t *ui;
    static bool ready;

    if (!ready) {
        ready = true;
        ui = ui_font(FONT_SIZE, LV_FONT_DEFAULT);
    }
    return ui ? ui : LV_FONT_DEFAULT;
}
