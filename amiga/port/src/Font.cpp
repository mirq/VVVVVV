/* Port replacement for Font.cpp: fixed 8x8 font metrics, no glyph loading.
 * font::print draws through the backend hook vvv_font_print (host: no-op). */
#include "Font.h"
#include <string.h>

#include "Graphics.h"
#include "GraphicsResources.h"
#include "UTF8.h"
#include "UtilityClass.h"
SDL_Texture* LoadImage(const char* filename, TextureLoadType type);
extern "C" void vvv_name_texture(SDL_Texture* t, const char* name);
static SDL_Texture* s_fonttex = NULL;

namespace font
{
void bidi_init(void) {}
void bidi_destroy(void) {}
uint8_t font_idx_options_n = 0;
uint8_t font_idx_options[20];
uint8_t font_idx_level = 0;
bool font_idx_level_is_custom = false;

bool find_main_font_by_name(const char*, uint8_t* idx) { *idx = 0; return false; }
const char* get_main_font_name(uint8_t) { return "font"; }
const char* get_main_font_display_name(uint8_t) { return "8x8"; }
const char* get_level_font_display_name(void) { return "8x8"; }
uint8_t get_font_idx_8x8(void) { return 0; }
bool level_font_is_main_idx(uint8_t) { return true; }
void set_level_font(const char*) {}
void set_level_font_interface(void) {}
void set_level_font_new(void) {}
void load_main(void)
{
    if (s_fonttex == NULL) { s_fonttex = LoadImage("graphics/font.png", TEX_WHITE); vvv_name_texture(s_fonttex, "font"); }
}
void load_custom(const char*) {}
void unload_custom(void) {}
void destroy(void) {}

static int scale_of(uint32_t flags) { return (int)(flags & 7) + 1; }

/* count code points (UTF-8 lead bytes) */
static int cp_count(const char* s)
{
    int n = 0;
    for (; *s; s++) if (((unsigned char)*s & 0xC0) != 0x80) n++;
    return n;
}

std::string string_wordwrap(uint32_t flags, const std::string& s, int maxwidth, short* lines)
{
    int maxchars = maxwidth / (8 * scale_of(flags));
    if (maxchars < 1) maxchars = 1;
    std::string out;
    int linelen = 0, nlines = 1;
    size_t i = 0;
    while (i < s.size())
    {
        if (s[i] == '\n') { out += '\n'; linelen = 0; nlines++; i++; continue; }
        if (s[i] == ' ') { /* space: handled with next word */ }
        size_t j = i;
        while (j < s.size() && s[j] != ' ' && s[j] != '\n') j++;
        std::string word = s.substr(i, j - i);
        int wl = cp_count(word.c_str());
        if (!word.empty())
        {
            if (linelen > 0 && linelen + wl > maxchars) { out += '\n'; linelen = 0; nlines++; }
            out += word; linelen += wl;
        }
        if (j < s.size() && s[j] == ' ')
        {
            if (linelen + 1 <= maxchars) { out += ' '; linelen++; }
            j++;
        }
        i = j;
    }
    if (lines) *lines = (short)nlines;
    return out;
}
std::string string_wordwrap_balanced(uint32_t flags, const std::string& s, int maxwidth) { return string_wordwrap(flags, s, maxwidth); }
std::string string_unwordwrap(const std::string& s)
{
    std::string r(s);
    for (size_t i = 0; i < r.size(); i++) if (r[i] == '\n') r[i] = ' ';
    return r;
}
bool glyph_dimensions(uint32_t, uint8_t* w, uint8_t* h) { if (w) *w = 8; if (h) *h = 8; return true; }
int len(uint32_t flags, const char* text)
{
    /* longest line */
    int best = 0, cur = 0;
    for (const char* p = text; ; p++)
    {
        if (*p == '\n' || *p == 0) { if (cur > best) best = cur; cur = 0; if (!*p) break; }
        else if (((unsigned char)*p & 0xC0) != 0x80) cur++;
    }
    return best * 8 * scale_of(flags);
}
int height(uint32_t flags) { return 8 * scale_of(flags); }
bool is_rtl(uint32_t) { return false; }

/* glyph index in font.png (16x16 grid of 8x8): 0x00-0x7F -> 0-127, 0xA0-0x17F -> 128-383 */
static int glyph_idx(uint32_t cp)
{
    if (cp < 0x80) return (int)cp;
    if (cp >= 0xA0 && cp <= 0x17F) return 128 + (int)(cp - 0xA0);
    return '?';
}

#ifdef VVV_AMIGA
/* amiga/game/src/platform/sdl_amiga.cpp: whole-string drawing (one blit per plane) */
extern "C" bool vvv_text_glyphs(const unsigned short* glyphs, int n, int x, int y,
    unsigned char r, unsigned char g, unsigned char b, int outline, int scale);
#endif

void print(uint32_t flags, int x, int y, const char* text, uint8_t r, uint8_t g, uint8_t b)
{
    if (s_fonttex == NULL) return;
#ifdef VVV_AMIGA
    if (scale_of(flags) <= 4) /* flip mode: the renderer mirrors the glyphs */
    {
        const int cen = ((flags >> 18) & 3);
        if (cen == 1 || cen == 2)
        {
            const int tl = len(flags, text);
            if (cen == 1) { if (x == -1) x = 160; x -= tl / 2; if (x < 0) x = 0; }
            else x -= tl;
        }
        const int bri = (~(flags >> 8)) & 0xff;
        if (bri < 255) { r = r * bri / 255; g = g * bri / 255; b = b * bri / 255; }
        int outline = 0;
        if (flags & PR_FULLBOR) outline = 2;
        else if ((flags & PR_BOR) && !graphics.notextoutline) outline = 1;
        unsigned short glyphs[40];
        int n = 0;
        const char* p = text;
        uint32_t cp;
        /* one line only; multi-line strings go the per-glyph way below */
        bool simple = strchr(text, '\n') == NULL;
        /* UTF8_next() steps past the terminator when it returns 0, so the end is noted here
         * (testing *p afterwards read the byte after the string and sent most strings down the
         * slow per-glyph path) */
        bool ended = false;
        while (simple && n < 40)
        {
            cp = UTF8_next(&p);
            if (cp == 0) { ended = true; break; }
            glyphs[n++] = (unsigned short)glyph_idx(cp);
        }
        if (!ended && *p == 0) ended = true; /* exactly 40 glyphs */
        if (simple && ended && vvv_text_glyphs(glyphs, n, x, y, r, g, b, outline, scale_of(flags)))
        {
            return;
        }
        /* fall back: alignment and brightness are already applied */
        flags &= ~(3u << 18);
        flags &= ~(0xFFu << 8);
    }
#endif
    const int scale = scale_of(flags);
    const int bri = (~(flags >> 8)) & 0xff;
    const int cen = ((flags >> 18) & 3);
    if (cen == 1 || cen == 2)
    {
        const int tl = len(flags, text);
        if (cen == 1) { if (x == -1) x = 160; x -= tl / 2; if (x < 0) x = 0; }
        else x -= tl;
    }
    if ((flags & PR_BOR) && !graphics.notextoutline)
    {
        static const int off[4][2] = {{0,-1},{-1,0},{1,0},{0,1}};
        for (int i = 0; i < 4; i++)
            print(flags & ~(PR_BOR | (3u << 18)), x + off[i][0] * scale, y + off[i][1] * scale, text, 0, 0, 0);
    }
    if (flags & PR_FULLBOR)
    {
        static const int off[8][2] = {{0,-1},{-1,0},{1,0},{0,1},{-1,-1},{1,1},{-1,1},{1,-1}};
        for (int i = 0; i < 8; i++)
            print(flags & ~(PR_FULLBOR | (3u << 18)), x + off[i][0] * scale, y + off[i][1] * scale, text, 0, 0, 0);
    }
    if (bri < 255) { r = r * bri / 255; g = g * bri / 255; b = b * bri / 255; }
    const char* p = text;
    uint32_t cp;
    const int step = scale << 3; /* a variable multiply is a __mulsi3 call on the 68000 */
    const int scaley = graphics.flipmode ? -scale : scale;
    int px = x;
    while ((cp = UTF8_next(&p)))
    {
#ifdef VVV_AMIGA
        if (graphics.flipmode)
        {
            /* mirrored glyph (the renderer flips text in flip mode) */
            const unsigned short gl = (unsigned short)glyph_idx(cp);
            if (vvv_text_glyphs(&gl, 1, px, y, r, g, b, 0, scale)) { px += step; continue; }
        }
#endif
        graphics.draw_grid_tile(s_fonttex, glyph_idx(cp), px, y, 8, 8, r, g, b, scale, scaley);
        px += step;
    }
}
void print(uint32_t flags, int x, int y, const std::string& text, uint8_t r, uint8_t g, uint8_t b)
{
    print(flags, x, y, text.c_str(), r, g, b);
}
int print_wrap(uint32_t flags, int x, int y, const char* text, uint8_t r, uint8_t g, uint8_t b, int linespacing, int maxwidth)
{
    if (maxwidth < 0) maxwidth = 320;
    if (linespacing < 0) linespacing = 10;
    std::string w = string_wordwrap(flags, text, maxwidth);
    /* flip mode (as the original): lines are stacked upwards from the last one, so that they
     * read top to bottom once the whole screen is flipped */
    int total = 1;
    if (graphics.flipmode)
        for (size_t k = 0; k < w.size(); k++) if (w[k] == '\n') total++;
    int lines = 0;
    size_t i = 0;
    while (i <= w.size())
    {
        size_t j = w.find('\n', i);
        std::string line = w.substr(i, j == std::string::npos ? std::string::npos : j - i);
        const int row = graphics.flipmode ? total - 1 - lines : lines;
        print(flags, x, y + row * linespacing, line.c_str(), r, g, b);
        lines++;
        if (j == std::string::npos) break;
        i = j + 1;
    }
    return lines;
}
}
