/* Harness stub: only the Game fields the level sources touch. */
#ifndef GAME_H
#define GAME_H
#include <string>
enum { TimeTrial_SPACESTATION1 = 0 };
class Game {
public:
    bool intimetrial = false, nocutscenes = false, nodeathmode = false;
    bool translator_exploring = false, insecretlab = false, swnmode = false, test = false;
    int companion = 0, lastsaved = 0, timetriallevel = 0, stat_trinkets = 0;
    bool crewstats[6] = {true, false, false, false, false, false};
    std::string teleportscript, teststring;
};
extern Game game;
#endif
