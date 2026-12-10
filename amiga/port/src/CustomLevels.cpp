/* Port stub: custom levels are dropped. cl exists only so the original logic
 * links; every query answers "no custom level". */
#define CL_DEFINITION
#include "CustomLevels.h"

customlevelclass::customlevelclass(void)
{
    levmusic = 0; mapwidth = mapheight = 5; rtl = false; version = 0;
    onewaycol_override = false; textboxlimit_fix = false; player_colour = 0;
    for (int i = 0; i < numrooms; i++) { roomproperties[i].tileset = 0; }
}
void customlevelclass::reset(void) {}
const int* customlevelclass::loadlevel(int, int) { return contents; }
int customlevelclass::gettile(const int, const int, const int, const int) { return 0; }
const RoomProperty* customlevelclass::getroomprop(const int, const int) { return &roomproperties[0]; }
void customlevelclass::setroomwarpdir(const int, const int, const int) {}
void customlevelclass::getDirectoryData(void) {}
bool customlevelclass::load(std::string) { return false; }
void customlevelclass::generatecustomminimap(void) {}
int customlevelclass::findtrinket(int) { return -1; }
int customlevelclass::findcrewmate(int) { return -1; }
void customlevelclass::findstartpoint(void) {}
int customlevelclass::getlevelcol(const int, const int) { return 0; }
int customlevelclass::getwarpbackground(int, int) { return 0; }
int customlevelclass::numtrinkets(void) { return 0; }
int customlevelclass::numcrewmates(void) { return 0; }
SDL_Color customlevelclass::getonewaycol(int, int) { SDL_Color c = {0, 0, 0, 255}; return c; }
SDL_Color customlevelclass::getonewaycol(void) { SDL_Color c = {0, 0, 0, 255}; return c; }
