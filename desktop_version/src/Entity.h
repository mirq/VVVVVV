#ifndef ENTITY_H
#define ENTITY_H

#include <SDL3/SDL.h>
#include <string>
#include <vector>

#include "BlockV.h"
#include "Ent.h"
#include "Game.h"
#include "Maths.h"

enum
{
    BLOCK = 0,
    TRIGGER = 1,
    DAMAGE = 2,
    DIRECTIONAL = 3,
    SAFE = 4,
    ACTIVITY = 5
};

enum ActivityContext
{
    ActivityContext_NORMAL = 0,
    ActivityContext_INTERACT = 1,
    ActivityContext_CUSTOM = 2
};

class entityclass
{
public:
    void init(void);

    void resetallflags(void);

    void fatal_top(void)
    {
        createblock(DAMAGE, -8, -8, 384, 16);
    }
    void fatal_bottom(void)
    {
        createblock(DAMAGE, -8, 224, 384, 16);
    }
    void fatal_left(void)
    {
        createblock(DAMAGE, -8, -8, 16, 260);
    }
    void fatal_right(void)
    {
        createblock(DAMAGE, 312, -8, 16, 260);
    }

    int swncolour(int t);

    void swnenemiescol(int t);

    void gravcreate(int ypos, int dir, int xoff = 0, int yoff = 0);

    void generateswnwave(int t);

    void createblock(int t, int xp, int yp, int w, int h, int trig = 0, const std::string& script = "", ActivityContext context = ActivityContext_NORMAL);

    bool disableentity(int t);

    void removeallblocks(void);

    void disableblock(int t);

    void disableblockat(int x, int y);

    void moveblockto(int x1, int y1, int x2, int y2, int w, int h);

    void removetrigger(int t);

    void copylinecross(std::vector<entclass>& linecrosskludge, int t);

    void revertlinecross(std::vector<entclass>& linecrosskludge, int t, int s);

    void createentity(int xp, int yp, int t, int meta1, int meta2,
                      int p1, int p2, int p3, int p4);
    void createentity(int xp, int yp, int t, int meta1, int meta2,
                      int p1, int p2);
    void createentity(int xp, int yp, int t, int meta1, int meta2,
                      int p1);
    void createentity(int xp, int yp, int t, int meta1, int meta2);
    void createentity(int xp, int yp, int t, int meta1);
    void createentity(int xp, int yp, int t);

    bool updateentities(int i);

    void animateentities(int i);

    void animatehumanoidcollision(int i);

    int getcompanion(void);

    int getplayer(void);

    int getscm(void);

    int getlineat(int t);

    int getcrewman(int t);
    int getcustomcrewman(int t);

    int getteleporter(void);

    bool entitycollide(int a, int b);

    bool checkdamage(bool scm = false);

    int checktrigger(int* block_idx);

    int checkactivity(void);

    bool checkplatform(const SDL_Rect& temprect, int* px, int* py);

    bool checkblocks(const SDL_Rect& temprect, vfloat dx, vfloat dy, int dr, bool skipdirblocks);

    bool checktowerspikes(int t);

    bool checkwall(bool invincible, const SDL_Rect& temprect, vfloat dx, vfloat dy, int dr, bool skipblocks, bool skipdirblocks);
    bool checkwall(bool invincible, const SDL_Rect& temprect);

    vfloat hplatformat(int px, int py);

    bool entityhlinecollide(int t, int l);

    bool entityvlinecollide(int t, int l);

    bool entitywarphlinecollide(int t, int l);
    bool entitywarpvlinecollide(int t, int l);

    void customwarplinecheck(int i);

    vfloat entitycollideplatformroof(int t);

    vfloat entitycollideplatformfloor(int t);

    bool entitycollidefloor(int t);

    bool entitycollideroof(int t);

    bool testwallsx(int t, int tx, int ty, bool skipdirblocks);

    bool testwallsy(int t, int tx, int ty);

    void applyfriction(int t, vfloat xrate, vfloat yrate);

    void updateentitylogic(int t);


    void entitymapcollision(int t);

    void movingplatformfix(int t, int j);

    void entitycollisioncheck(void);

    void collisioncheck(int i, int j, bool scm = false);

    void stuckprevention(int t);


    std::vector<entclass> entities;

    int k;


    std::vector<blockclass> blocks;
#ifdef VVV_PORT
    /* Port speed-up for the collision loops (68000): indices of the blocks checkblocks() and
     * checkdamage() look at. Blocks are only appended (createblock) or cleared
     * (removeallblocks) and their type never changes, so the lists are rebuilt when
     * block_generation moves; rectangles are still read from blocks[] live. */
    unsigned int block_generation = 1, block_lists_generation = 0;
    std::vector<short> collision_blocks, damage_blocks;
    /* checkblocks(): the non-empty BLOCK/SAFE/DIRECTIONAL rectangles as x0,y0,x1,y1 (exclusive)
     * plus a kind (0 BLOCK, 1 SAFE, 2 + trigger DIRECTIONAL), rebuilt with the lists; the
     * generation also moves when a rectangle changes (disableblock, moveblockto) */
    struct CollisionRect { short x0, y0, x1, y1; short kind; };
    std::vector<CollisionRect> collision_rects;
    std::vector<short> collision_rect_of_block; /* blocks[i] -> collision_rects index or -1 */
    /* blocks[i].xp/yp packed as (x << 16) | (y & 0xFFFF) for disableblockat/moveblockto;
     * block_xy_ok is false if a coordinate does not fit 16 bits (then the plain loops run) */
    std::vector<uint32_t> block_xy;
    bool block_xy_ok;
    void update_block_lists(void);
    void block_rect_changed(size_t i);
#endif
    bool flags[100];
    bool collect[100];
    bool customcollect[100];

    int platformtile;
    bool vertplatforms, horplatforms;

    // :(
    bool nearelephant, upsetmode;
    int upset;

    //Trophy Text
    int trophytext, trophytype;
    int oldtrophytext;

    //Secret lab scripts
    int altstates;

    //Custom stuff
    int customenemy;
    int customplatformtile;
    bool customwarpmode, customwarpmodevon, customwarpmodehon;
    std::string customscript;
    bool customcrewmoods[Game::numcrew];
    std::string customactivitycolour;
    std::string customactivitytext;
    int customactivitypositiony;
};

#ifndef OBJ_DEFINITION
extern entityclass obj;
#endif

#endif /* ENTITY_H */
