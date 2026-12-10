/* Port replacement for Localization.cpp: English only, gettext is a passthrough. */
#include "Localization.h"
#include "LocalizationStorage.h"
#include "Game.h"
#include "UtilityClass.h"
#include "VFormat.h"

namespace loc
{
int lang_set = 0;
bool pre_title_lang_menu = false;
std::string lang = "en";
std::string lang_custom = "";
bool english_sprites = false;
std::string new_level_font = "";
LangMeta langmeta;
std::vector<LangMeta> languagelist;
int languagelist_curlang;
bool show_translator_menu = false;
size_t limitscheck_current_overflow;
std::vector<std::string> testable_script_ids;
int n_untranslated_roomnames = 0;
int n_unexplained_roomnames = 0;
int n_untranslated_roomnames_custom = 0;
int n_unexplained_roomnames_custom = 0;
int n_untranslated_roomnames_area[9];
int n_untranslated[COUNT_UNTRANSLATED_INDEX] = {0};
std::vector<TextOverflow> text_overflows;

static bool s_init = false;
static void ensure_init(void)
{
    if (s_init) return;
    s_init = true;
    langmeta.active = true;
    langmeta.code = "en";
    langmeta.nativename = "English";
    langmeta.credit = "";
    langmeta.action_hint = "Press Space, Z, or V to select";
    langmeta.gamepad_hint = "Press {button} to select";
    langmeta.menu_select = "[ {label} ]";
    langmeta.menu_select_tight = "[{label}]";
    langmeta.autowordwrap = true;
    langmeta.toupper = true;
    langmeta.toupper_i_dot = false;
    langmeta.toupper_lower_escape_char = false;
    langmeta.rtl = false;
    langmeta.font_idx = 0;
}

const LangMeta* get_langmeta(void) { ensure_init(); return &langmeta; }
const char* gettext(const char* eng) { return eng; }
const char* gettext_case(const char* eng, char) { return eng; }
const char* gettext_plural(const char* eng_plural, const char* eng_singular, int n)
{
    return (n == 1 || n == -1) ? eng_singular : eng_plural;
}
void gettext_plural_fill(char* buf, size_t buf_len, const char* eng_plural, const char* eng_singular, const char* args_index, ...)
{
    va_list args;
    va_start(args, args_index);
    int count = va_arg(args, int);
    va_end(args);
    const char* tra = gettext_plural(eng_plural, eng_singular, count);
    va_start(args, args_index);
    vformat_buf_valist(buf, buf_len, tra, args_index, args);
    va_end(args);
}
std::string getnumber(int n, const char*) { return help.String(n); }
const TextboxFormat* gettext_cutscene(const std::string&, const std::string&, char) { return NULL; }
const char* get_roomname_explanation(bool, int, int) { return ""; }
const char* get_roomname_translation(bool, int, int) { return ""; }
const char* gettext_roomname(bool, int, int, const char* eng, bool) { return eng; }
const char* gettext_roomname_special(const char* eng) { return eng; }
bool is_cutscene_translated(const std::string&) { return false; }
uint32_t toupper_ch(uint32_t ch) { return (ch >= 'a' && ch <= 'z') ? ch - 0x20 : ch; }
std::string toupper(const std::string& lower)
{
    std::string up(lower);
    for (size_t i = 0; i < up.size(); i++) if (up[i] >= 'a' && up[i] <= 'z') up[i] -= 0x20;
    return up;
}
std::string remove_toupper_escape_chars(const std::string& s) { return s; }

unsigned char form_for_count(int) { return 0; }
void unloadtext_custom(void) {}
void resettext(bool) { ensure_init(); }
void loadtext(bool) { ensure_init(); }
void loadtext_custom(const char*) {}
void loadlanguagelist(void) { ensure_init(); languagelist.clear(); }
static struct InitOnce { InitOnce() { ensure_init(); } } s_initOnce;
}
