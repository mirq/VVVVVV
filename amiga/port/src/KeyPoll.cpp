/* Port replacement for KeyPoll.cpp: no SDL events. The platform layer (host:
 * replay file; Amiga: keyboard/joystick) writes key.keymap / key.buttonmap
 * directly before each logic tick. */
#define KEY_DEFINITION
#include "KeyPoll.h"


KeyPoll::KeyPoll(void)
{
    isActive = true;
    resetWindow = false;
    sensitivity = 2000;
    leftbutton = rightbutton = middlebutton = 0;
    mousex = mousey = 0;
    pressedbackspace = false;
    imebuffer_start = imebuffer_length = 0;
    linealreadyemptykludge = false;
    xVel = yVel = 0;
    wasFullscreen = 0;
}
void KeyPoll::toggleFullscreen(void) {}
int inline KeyPoll::getThreshold(void) { return 20000 - sensitivity * 6; }
void KeyPoll::enabletextentry(void) { keybuffer = ""; }
void KeyPoll::disabletextentry(void) {}
bool KeyPoll::textentry(void) { return false; }
void KeyPoll::Poll(void) {}
bool KeyPoll::isDown(SDL_Keycode k)
{
    std::map<SDL_Keycode, bool>::iterator it = keymap.find(k);
    return it != keymap.end() && it->second;
}
bool KeyPoll::isDown(std::vector<SDL_GamepadButton> buttons)
{
    for (size_t i = 0; i < buttons.size(); i++) if (isDown(buttons[i])) return true;
    return false;
}
bool KeyPoll::isDown(SDL_GamepadButton b)
{
    std::map<SDL_GamepadButton, bool>::iterator it = buttonmap.find(b);
    return it != buttonmap.end() && it->second;
}
bool KeyPoll::controllerButtonDown(void) { return false; }
bool KeyPoll::controllerWantsLeft(bool) { return false; }
bool KeyPoll::controllerWantsRight(bool) { return false; }
bool KeyPoll::controllerWantsUp(void) { return false; }
bool KeyPoll::controllerWantsDown(void) { return false; }
