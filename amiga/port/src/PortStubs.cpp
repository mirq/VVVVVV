/* Port stubs for dropped features: translator tools, level debugger, IME. */
#include <string>
#include "RoomnameTranslator.h"
#include "LevelDebugger.h"
#include "LocalizationMaint.h"
#include "IMERender.h"
#include <string>

namespace roomname_translator
{
bool enabled = false;
bool edit_mode = false;
SDL_Surface* dimbuffer = NULL;
SDL_Rect fullscreen_rect = {0, 0, 320, 240};
void set_enabled(bool) {}
bool is_pausing(void) { return false; }
void overlay_render(bool*, bool*, int*, int*, int*) {}
bool overlay_input(void) { return false; }
}
namespace level_debugger
{
bool is_pausing(void) { return false; }
bool is_active(void) { return false; }
void input(void) {}
void logic(void) {}
void render(void) {}
void set_forced(void) {}
}
namespace loc
{
bool sync_lang_files(void) { return false; }
bool save_roomname_to_file(const std::string&, bool, int, int, const char*, const char*) { return false; }
bool save_roomname_explanation_to_files(bool, int, int, const char*) { return false; }
void local_limits_check(void) {}
void global_limits_check(void) {}
void populate_testable_script_ids(void) {}
bool populate_cutscene_test(const char*) { return false; }
}
void ime_render(void) {}
void ime_set_rect(SDL_FRect*) {}
