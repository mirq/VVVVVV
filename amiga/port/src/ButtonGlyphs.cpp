/* Port replacement: keyboard (and a joystick mapped onto keys) only, no controller glyphs. */
#include "ButtonGlyphs.h"
#include "Game.h"
#include "Localization.h"
extern "C" {
void BUTTONGLYPHS_init(void) {}
bool BUTTONGLYPHS_keyboard_is_available(void) { return true; }
bool BUTTONGLYPHS_keyboard_is_active(void) { return true; }
void BUTTONGLYPHS_keyboard_set_active(bool) {}
void BUTTONGLYPHS_update_layout(SDL_Gamepad*) {}
const char* BUTTONGLYPHS_get_wasd_text(void) { return "WASD"; }
const char* BUTTONGLYPHS_sdlbutton_to_glyph(SDL_GamepadButton) { return ""; }
/* The keyboard labels of the original (ButtonGlyphs.cpp); binding >= 0 asks for controller
 * glyphs, which the port has none of (NULL ends the caller's list). */
const char* BUTTONGLYPHS_get_button(const ActionSet actionset, const Action action, const int binding)
{
    if (binding >= 0) return NULL;
    switch (actionset)
    {
    case ActionSet_Menu:
        if (action.Menu == Action_Menu_Accept) return loc::gettext("ACTION");
        break;
    case ActionSet_InGame:
        switch (action.InGame)
        {
        case Action_InGame_ACTION: return loc::gettext("ACTION");
        case Action_InGame_Interact: return game.separate_interact ? "E" : loc::gettext("ENTER");
        case Action_InGame_Map: return loc::gettext("ENTER");
        case Action_InGame_Esc: return loc::gettext("ESC");
        case Action_InGame_Restart: return "R";
        }
        break;
    }
    return "?";
}
char* BUTTONGLYPHS_get_all_gamepad_buttons(char* buffer, size_t buffer_len, ActionSet, int)
{
    if (buffer_len) buffer[0] = 0;
    return buffer;
}
}
