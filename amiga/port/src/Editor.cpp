/* Port stub: no level editor. */
#include "Editor.h"
editorclass::editorclass(void) {}
void editorclass::reset(void) {}
void editorclass::show_note(const char*) {}
void editorlogic(void) {}
void editorinput(void) {}
void editorrender(void) {}
void editorrenderfixed(void) {}
#include "CustomLevels.h"
RoomProperty::RoomProperty(void) { SDL_memset(this, 0, sizeof(*this)); }
