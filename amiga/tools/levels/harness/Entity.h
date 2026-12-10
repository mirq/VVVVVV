/* Harness stub: records every entity/block call so two builds can be compared. */
#ifndef ENTITY_H
#define ENTITY_H
#include <string>
#include <vector>
#include "Maths.h"
#define rn(rx, ry) ((rx) + ((ry) * 100))
enum ActivityContext { ActivityContext_NORMAL = 0, ActivityContext_INTERACT = 1, ActivityContext_CUSTOM = 2 };
enum { EntityColour_CREW_PURPLE = 20 };
struct entclass { int rule = 0, tile = 0; };
class entityclass {
public:
    std::vector<std::string> log;
    std::vector<entclass> entities;
    bool flags[100] = {};
    int altstates = 0, platformtile = 0;
    bool nearelephant = false;
    void createentity(int xp, int yp, int t, int m1 = -1, int m2 = -1, int p1 = 0, int p2 = 320, int p3 = 0, int p4 = 240);
    void createblock(int t, int xp, int yp, int w, int h, int trig = 0, const std::string& script = "", ActivityContext c = ActivityContext_NORMAL);
    void fatal_top() { log.push_back("fatal_top"); }
    void fatal_bottom() { log.push_back("fatal_bottom"); }
    int getcrewman(int c) { log.push_back("getcrewman " + std::to_string(c)); return entities.empty() ? -1 : 0; }
};
extern entityclass obj;
#endif
