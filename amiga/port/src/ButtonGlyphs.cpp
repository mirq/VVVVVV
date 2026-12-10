/* Port replacement: keyboard only, no glyphs. */
#include "ButtonGlyphs.h"
extern "C" {
void BUTTONGLYPHS_init(void) {}
bool BUTTONGLYPHS_keyboard_is_available(void) { return true; }
bool BUTTONGLYPHS_keyboard_is_active(void) { return true; }
void BUTTONGLYPHS_keyboard_set_active(bool) {}
void BUTTONGLYPHS_update_layout(SDL_Gamepad*) {}
const char* BUTTONGLYPHS_get_wasd_text(void) { return "WASD"; }
const char* BUTTONGLYPHS_sdlbutton_to_glyph(SDL_GamepadButton) { return ""; }
const char* BUTTONGLYPHS_get_button(ActionSet, Action, int) { return ""; }
char* BUTTONGLYPHS_get_all_gamepad_buttons(char* buffer, size_t buffer_len, ActionSet, int)
{
    if (buffer_len) buffer[0] = 0;
    return buffer;
}
}
