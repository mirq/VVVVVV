/* Port replacement for Font.cpp: fixed 8x8 font metrics, no glyph loading.
 * font::print draws through the backend hook vvv_font_print (host: no-op). */
#include "Font.h"
#include <string.h>

extern "C" void vvv_font_print(unsigned flags, int x, int y, const char* text, int r, int g, int b);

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
void load_main(void) {}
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

void print(uint32_t flags, int x, int y, const char* text, uint8_t r, uint8_t g, uint8_t b)
{
    vvv_font_print(flags, x, y, text, r, g, b);
}
void print(uint32_t flags, int x, int y, const std::string& text, uint8_t r, uint8_t g, uint8_t b)
{
    vvv_font_print(flags, x, y, text.c_str(), r, g, b);
}
int print_wrap(uint32_t flags, int x, int y, const char* text, uint8_t r, uint8_t g, uint8_t b, int linespacing, int maxwidth)
{
    if (maxwidth < 0) maxwidth = 320;
    if (linespacing < 0) linespacing = 10;
    std::string w = string_wordwrap(flags, text, maxwidth);
    int lines = 0;
    size_t i = 0;
    while (i <= w.size())
    {
        size_t j = w.find('\n', i);
        std::string line = w.substr(i, j == std::string::npos ? std::string::npos : j - i);
        vvv_font_print(flags, x, y + lines * linespacing, line.c_str(), r, g, b);
        lines++;
        if (j == std::string::npos) break;
        i = j + 1;
    }
    return lines;
}
}
