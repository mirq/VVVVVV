/* vvvvvv_host: headless runner for the original game logic.
 *
 *   vvvvvv_host [--replay FILE] [--ticks N] [--trace FILE] [--no-render]
 *
 * Replay format (text, one directive per line, '#' starts a comment):
 *   <ticks> <actions...>   hold the listed actions for <ticks> ticks (RLE form)
 *   e.g.  "30"             30 ticks with nothing pressed
 *         "60 R"           60 ticks holding right
 *         "1 FLIP"         1 tick pressing flip
 * Actions: L R U D FLIP(=space) ENTER ESC MAP(=e... see below) RESTART(=r)
 *   L/R/U/D  arrow keys; FLIP = SPACE (also Z/V "action" keys are not needed);
 *   ENTER = Return; ESC = Escape; MAP = Backspace?  (kept literal, see actions[]).
 * After the replay ends nothing is pressed until --ticks is reached.
 *
 * Trace (one line per tick): tick gamestate rx ry px py vx vy nentities deaths
 * with vx/vy printed as integer thousandths so float and fixed builds compare.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "Game.h"
#include "Map.h"
#include "Entity.h"
#include "KeyPoll.h"
#include "Graphics.h"
#include "Vlogging.h"
#include "roompack.h"
#include "backend_host.h"
#include "Script.h"
#include "Music.h"

extern "C" bool vvv_port_init(void);
extern "C" void vvv_keypoll_set(unsigned int code, int down);
extern "C" void vvv_port_tick(bool render);
extern "C" void vvv_port_shutdown(void);
extern unsigned long vvv_draw_calls;

extern "C" void roompack_fatal(const char* msg, int id)
{
    fprintf(stderr, "roompack_fatal: %s (id %d)\n", msg, id);
    abort();
}

/* towerclass (inside the global `map`) loads room data in its constructor, so the
 * pack must be ready before any global constructor: init_priority(101) runs first. */
#ifndef VVV_DEFAULT_PAK
#define VVV_DEFAULT_PAK "rooms.pak"
#endif
static struct RoomPackLoader {
    RoomPackLoader() {
        const char* pak = getenv("VVV_ROOMS_PAK");
        if (!pak) pak = VVV_DEFAULT_PAK;
        FILE* pf = fopen(pak, "rb");
        if (!pf) { fprintf(stderr, "cannot open %s (set VVV_ROOMS_PAK)\n", pak); exit(1); }
        fseek(pf, 0, SEEK_END); long pn = ftell(pf); fseek(pf, 0, SEEK_SET);
        unsigned char* pd = (unsigned char*)malloc(pn);
        if (fread(pd, 1, pn, pf) != (size_t)pn) exit(1);
        fclose(pf);
        if (roompack_init(pd, pn) != 0) { fprintf(stderr, "bad rooms.pak\n"); exit(1); }
    }
} s_roompack __attribute__((init_priority(101)));

struct Action { const char* name; SDL_Keycode key; };
static const Action actions[] = {
    {"L", SDLK_LEFT}, {"R", SDLK_RIGHT}, {"U", SDLK_UP}, {"D", SDLK_DOWN},
    {"FLIP", SDLK_SPACE}, {"ENTER", SDLK_RETURN}, {"ESC", SDLK_ESCAPE},
    {"MAP", SDLK_RETURN /* in game, ENTER opens the map */},
    {"RESTART", SDLK_R}, {"BACKSPACE", SDLK_BACKSPACE},
    {"A", SDLK_A}, {"D2", SDLK_D}, {"W", SDLK_W}, {"S", SDLK_S}, {"Z", SDLK_Z}, {"V", SDLK_V},
};

struct Step { int ticks; unsigned long mask; };
static char* s_startspec = NULL; static int s_replay_ticks = 0;
static Step* s_steps; static int s_nsteps;

static bool load_replay(const char* path)
{
    FILE* f = fopen(path, "r");
    if (!f) { fprintf(stderr, "cannot open replay %s\n", path); return false; }
    char line[256];
    int cap = 64;
    s_steps = (Step*)malloc(cap * sizeof(Step));
    while (fgets(line, sizeof line, f))
    {
        char* h = strchr(line, '#'); if (h) *h = 0;
        if (!strncmp(line, "@start ", 7)) { s_startspec = strdup(line + 7); char* nl = strpbrk(s_startspec, " \t\r\n"); if (nl) *nl = 0; continue; }
        if (!strncmp(line, "@ticks ", 7)) { s_replay_ticks = atoi(line + 7); continue; }
        char* tok = strtok(line, " \t\r\n");
        if (!tok) continue;
        Step st; st.ticks = atoi(tok); st.mask = 0;
        while ((tok = strtok(NULL, " \t\r\n")))
        {
            bool found = false;
            for (unsigned i = 0; i < sizeof(actions) / sizeof(actions[0]); i++)
                if (!strcmp(tok, actions[i].name)) { st.mask |= 1ul << i; found = true; }
            if (!found) { fprintf(stderr, "unknown action %s\n", tok); return false; }
        }
        if (s_nsteps == cap) { cap *= 2; s_steps = (Step*)realloc(s_steps, cap * sizeof(Step)); }
        s_steps[s_nsteps++] = st;
    }
    fclose(f);
    return true;
}

static void apply_keys(unsigned long mask)
{
    for (unsigned i = 0; i < sizeof(actions) / sizeof(actions[0]); i++)
        vvv_keypoll_set(actions[i].key, 0);
    for (unsigned i = 0; i < sizeof(actions) / sizeof(actions[0]); i++)
        if (mask & (1ul << i)) vvv_keypoll_set(actions[i].key, 1);
}

/* print a vfloat as integer thousandths without touching float conversions
 * that the fixed build lacks: scale via vfloat arithmetic. */
static int milli(vfloat v) { return (int)(v * 100 + (v < 0 ? vfloat(-0.5) : vfloat(0.5))); } /* velocity in 1/100 px/tick, rounded: float and 16.16 differ by ~1e-5 */


/* ---------- save round-trip test (--save-test write|verify) ---------- */
struct Snap { const char* name; int val; };
static void snapshot_state(FILE* f)
{
    #define S(n, v) fprintf(f, "%s %d\n", n, (int)(v))
    S("savex", game.savex); S("savey", game.savey); S("saverx", game.saverx); S("savery", game.savery);
    S("savegc", game.savegc); S("savedir", game.savedir); S("savepoint", game.savepoint);
    S("companion", game.companion); S("lastsaved", game.lastsaved); S("supercrewmate", game.supercrewmate);
    S("scmprogress", game.scmprogress); S("frames", game.frames); S("seconds", game.seconds);
    S("minutes", game.minutes); S("hours", game.hours); S("deathcounts", game.deathcounts);
    S("totalflips", game.totalflips); S("hardestroomdeaths", game.hardestroomdeaths);
    S("hardestroom_x", game.hardestroom_x); S("hardestroom_y", game.hardestroom_y);
    S("hardestroom_specialname", game.hardestroom_specialname);
    S("hardestroom_finalstretch", game.hardestroom_finalstretch);
    S("finalmode", map.finalmode); S("finalstretch", map.finalstretch); S("showtargets", map.showtargets);
    S("trinkets", game.trinkets());
    for (int i = 0; i < 6; i++) fprintf(f, "crew%d %d\n", i, (int)game.crewstats[i]);
    for (int i = 0; i < 100; i++) fprintf(f, "flag%d %d\n", i, (int)obj.flags[i]);
    for (int i = 0; i < 100; i++) fprintf(f, "collect%d %d\n", i, (int)obj.collect[i]);
    for (int i = 0; i < 400; i++) fprintf(f, "explored%d %d\n", i, (int)map.explored[i]);
    fprintf(f, "str teleportscript %s\n", game.teleportscript.c_str());
    fprintf(f, "str hardestroom %s\n", game.hardestroom.c_str());
    #undef S
}
static int save_test_write(const char* dir)
{
    /* distinctive state on top of whatever the replay produced */
    for (int i = 0; i < 100; i++) obj.flags[i] = (i % 3) == 0;
    for (int i = 0; i < 100; i++) obj.collect[i] = i < 20 && (i % 5) == 1;
    for (int i = 0; i < 6; i++) game.crewstats[i] = (i % 2) == 0;
    for (int i = 0; i < 400; i++) map.explored[i] = (i % 7) < 3;
    game.frames = 11; game.seconds = 22; game.minutes = 33; game.hours = 4;
    game.totalflips = 123; game.hardestroomdeaths = 9; game.hardestroom_x = 3; game.hardestroom_y = 4;
    game.hardestroom_specialname = true; game.hardestroom_finalstretch = true;
    game.hardestroom = "Test Room Name"; game.teleportscript = "testscript";
    game.savex = 111; game.savey = 88; game.saverx = 105; game.savery = 106; game.savegc = 1; game.savedir = 0; game.savepoint = 2;
    game.companion = 7; game.lastsaved = 3; game.supercrewmate = true; game.scmprogress = 2;
    if (!game.savetele() || !game.savequick()) { fprintf(stderr, "SAVE FAILED\n"); return 1; }
    char path[700]; snprintf(path, sizeof path, "%s/snapshot.txt", dir);
    FILE* f = fopen(path, "w"); if (!f) return 1;
    snapshot_state(f); fclose(f);
    fprintf(stderr, "save-test write: room %d,%d savepos %d,%d deaths %d trinkets %d\n", game.saverx, game.savery, game.savex, game.savey, game.deathcounts, game.trinkets());
    return 0;
}
static int save_test_verify(const char* dir)
{
    char path[700]; snprintf(path, sizeof path, "%s/snapshot.txt", dir);
    FILE* want = fopen(path, "r"); if (!want) { fprintf(stderr, "no snapshot\n"); return 1; }
    char wanttxt[65536]; size_t wn = fread(wanttxt, 1, sizeof wanttxt - 1, want); wanttxt[wn] = 0; fclose(want);
    int bad = 0;
    for (int kind = 0; kind < 2; kind++)
    {
        /* 1) raw load into a fresh state (loader only) -> must equal the snapshot exactly,
         *    except what the loader itself derives from flags (showtargets <- flag 12) */
        obj.entities.clear();
        SDL_memset(obj.flags, 0, sizeof(obj.flags)); SDL_memset(obj.collect, 0, sizeof(obj.collect));
        SDL_memset(map.explored, 0, sizeof(map.explored)); SDL_zero(game.crewstats);
        game.savex = game.savey = game.saverx = game.savery = game.frames = game.seconds = game.minutes = game.hours = 0;
        game.deathcounts = game.totalflips = game.hardestroomdeaths = 0; game.teleportscript = ""; game.hardestroom = "";
        if (kind == 0) game.loadtele(); else game.loadquick();
        char gotpath[700]; snprintf(gotpath, sizeof gotpath, "%s/restored_%d.txt", dir, kind);
        FILE* g = fopen(gotpath, "w"); snapshot_state(g); fclose(g);
        FILE* r = fopen(gotpath, "r"); char gottxt[65536]; size_t gn = fread(gottxt, 1, sizeof gottxt - 1, r); gottxt[gn] = 0; fclose(r);
        int diffs = 0;
        char* a = wanttxt; char* b = gottxt;
        while (*a && *b)
        {
            char* ae = strchr(a, '\n'); char* be = strchr(b, '\n');
            if (!ae || !be) break;
            if (!strncmp(a, "showtargets", 11)) { a = ae + 1; b = be + 1; continue; } /* derived: flag 12 forces it on */
            if (ae - a != be - b || strncmp(a, b, ae - a)) { diffs++; if (diffs <= 8) fprintf(stderr, "  MISMATCH want '%.*s' got '%.*s'\n", (int)(ae - a), a, (int)(be - b), b); }
            a = ae + 1; b = be + 1;
        }
        /* 2) the real start path (hardreset + game.start + load + gotoroom): room and player position */
        script.startgamemode(kind == 0 ? Start_MAINGAME_TELESAVE : Start_MAINGAME_QUICKSAVE);
        int pi = obj.getplayer();
        int px = pi >= 0 ? obj.entities[pi].xp : -1, py = pi >= 0 ? obj.entities[pi].yp : -1;
        bool live = (game.roomx == game.saverx && game.roomy == game.savery && px == game.savex && py == game.savey);
        fprintf(stderr, "save-test verify %s: state fields %s (%d diffs); live room %d,%d player %d,%d (save %d,%d,%d,%d) %s\n",
                kind == 0 ? "telesave" : "quicksave", diffs ? "DIFFER" : "identical", diffs, game.roomx, game.roomy, px, py,
                game.saverx, game.savery, game.savex, game.savey, live ? "OK" : "WRONG");
        /* summary read back from disk */
        game.loadsummary();
        struct Game::Summary& su = kind == 0 ? game.last_telesave : game.last_quicksave;
        fprintf(stderr, "   summary: exists=%d room=%d,%d time=%d:%d:%d trinkets=%d\n", (int)su.exists, su.saverx, su.savery, su.hours, su.minutes, su.seconds, su.trinkets);
        if (diffs || !live || !su.exists) bad = 1;
    }
    fprintf(stderr, bad ? "SAVE TEST FAIL\n" : "SAVE TEST PASS\n");
    return bad;
}

int main(int argc, char** argv)
{
    const char* replay = NULL; const char* tracepath = NULL;
    int ticks = 600; bool ticks_given = false; bool render = true;
    const char* startspec = NULL; bool scan = false; const char* savetest = NULL;
    const char* dumpdir = NULL; int every = 1; const char* statspath = NULL;
    for (int i = 1; i < argc; i++)
    {
        if (!strcmp(argv[i], "--replay") && i + 1 < argc) replay = argv[++i];
        else if (!strcmp(argv[i], "--ticks") && i + 1 < argc) ticks = atoi(argv[++i]), ticks_given = true;
        else if (!strcmp(argv[i], "--trace") && i + 1 < argc) tracepath = argv[++i];
        else if (!strcmp(argv[i], "--no-render")) render = false;
        else if (!strcmp(argv[i], "--dump-frames") && i + 1 < argc) dumpdir = argv[++i];
        else if (!strcmp(argv[i], "--every") && i + 1 < argc) every = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--start") && i + 1 < argc) startspec = argv[++i];
        else if (!strcmp(argv[i], "--scan-rooms")) scan = true;
        else if (!strcmp(argv[i], "--save-test") && i + 1 < argc) savetest = argv[++i];
        else if (!strcmp(argv[i], "--draw-stats") && i + 1 < argc) statspath = argv[++i];
        else { fprintf(stderr, "usage: %s [--replay F] [--ticks N] [--trace F] [--no-render] [--dump-frames DIR --every K] [--draw-stats F]\n", argv[0]); return 2; }
    }
    if (replay && !load_replay(replay)) return 1;
    if (!startspec) startspec = s_startspec;
    if (!ticks_given && s_replay_ticks) ticks = s_replay_ticks;

    FILE* tf = tracepath ? fopen(tracepath, "w") : NULL;
    FILE* stf = statspath ? fopen(statspath, "w") : NULL;
    if (!vvv_port_init()) return 1;

    if (savetest && !strcmp(savetest, "verify"))
    {
        const char* sd = getenv("VVVVVV_SAVEDIR"); if (!sd) sd = "/tmp/vvvvvv_host_saves";
        return save_test_verify(sd);
    }
    if (scan)
    {
        /* list every room: area, name, background, tileset, warp/tower flags */
        for (int ry = 100; ry < 120; ry++)
            for (int rx = 100; rx < 120; rx++)
            {
                obj.entities.clear(); obj.collect[0] = obj.collect[0]; map.loadlevel(rx, ry);
                {
                    /* entities created by loadlevel: type counts, platforms/enemies/conveyors */
                    int np = 0, ne = 0, nc = 0, ng = 0, nd = 0, nq = 0, nck = 0, nt = 0, nw = 0;
                    for (size_t e = 0; e < obj.entities.size(); e++)
                    {
                        entclass& en = obj.entities[e];
                        if (en.type == EntityType_MOVING && en.isplatform) np++;
                        else if (en.type == EntityType_MOVING) ne++;
                        if (en.animate == 10 || en.animate == 11) nc++;
                        if (en.type == EntityType_HORIZONTAL_GRAVITY_LINE || en.type == EntityType_VERTICAL_GRAVITY_LINE) ng++;
                        if (en.type == EntityType_DISAPPEARING_PLATFORM) nd++;
                        if (en.type == EntityType_QUICKSAND) nq++;
                        if (en.type == EntityType_CHECKPOINT) nck++;
                        if (en.type == EntityType_TRINKET) nt++;
                        if (en.type == EntityType_WARP_TOKEN) nw++;
                    }
                    printf("ents: plat=%d enemy=%d conv=%d gline=%d disapp=%d crumble=%d chk=%d trinket=%d wtoken=%d  ", np, ne, nc, ng, nd, nq, nck, nt, nw);
                }
                printf("%d,%d area=%d bg=%d tileset=%d warpx=%d warpy=%d tower=%d minitower=%d name=\"%s\"\n", rx, ry,
                       map.area(rx, ry), map.background, map.tileset, (int)map.warpx, (int)map.warpy,
                       (int)map.towermode, (int)map.minitowermode, map.roomname);
            }
        return 0;
    }
    if (startspec)
    {
        /* --start rx,ry,x,y[,gravity]: new game positioned there, via the game's own quicksave loader */
        int a[5] = {104, 110, 232, 113, 0};
        int n = sscanf(startspec, "%d,%d,%d,%d,%d", &a[0], &a[1], &a[2], &a[3], &a[4]);
        if (n < 4) { fprintf(stderr, "--start rx,ry,x,y[,gravity]\n"); return 2; }
        game.start();
        game.saverx = a[0]; game.savery = a[1]; game.savex = a[2]; game.savey = a[3]; game.savegc = a[4];
        game.savedir = 1; game.savepoint = 0; game.lastsaved = 0; game.teleportscript = "";
        music.currentsong = -1; music.nicefade = false;
        if (!game.savequick()) { fprintf(stderr, "could not write start save\n"); return 1; }
        script.startgamemode(Start_MAINGAME_QUICKSAVE);
    }

    int step = 0, stepleft = s_nsteps ? s_steps[0].ticks : 0;
    for (int t = 0; t < ticks; t++)
    {
        unsigned long mask = 0;
        while (step < s_nsteps && stepleft == 0) { step++; stepleft = step < s_nsteps ? s_steps[step].ticks : 0; }
        if (step < s_nsteps) { mask = s_steps[step].mask; stepleft--; }
        apply_keys(mask);

        if (stf) vvv_stats_begin_frame();
        vvv_port_tick(render);
        if (stf)
        {
            char tag[160];
            snprintf(tag, sizeof tag, "gs=%d menu=%d room=%d,%d tower=%d", game.gamestate, (int)game.currentmenuname, game.roomx, game.roomy, (int)map.towermode);
            vvv_stats_end_frame(stf, t, tag);
        }
        if (dumpdir && render && (t % every) == 0)
        {
            int w, h; const unsigned char* px = vvv_texture_pixels(NULL, &w, &h);
            char path[600]; snprintf(path, sizeof path, "%s/frame_%05d.png", dumpdir, t);
            vvv_png_write(path, px, w, h);
        }

        if (tf)
        {
            int esum = 0;
            for (size_t e = 0; e < obj.entities.size(); e++) esum += obj.entities[e].xp * 3 + obj.entities[e].yp + obj.entities[e].tile;
            int idx = obj.getplayer();
            int xp = 0, yp = 0, vx = 0, vy = 0;
            if (idx >= 0) { xp = obj.entities[idx].xp; yp = obj.entities[idx].yp; vx = milli(obj.entities[idx].vx); vy = milli(obj.entities[idx].vy); }
#ifndef VVV_VFLOAT_FLOAT
            if (getenv("VVV_TRACE_RAW") && idx >= 0) fprintf(tf, "#raw vx=%d vy=%d ax=%d\n", (int)obj.entities[idx].vx.v, (int)obj.entities[idx].vy.v, (int)obj.entities[idx].ax.v);
#endif
            if (getenv("VVV_TRACE_ENTS"))
                for (size_t e = 0; e < obj.entities.size(); e++)
                {
                    entclass& en = obj.entities[e];
                    fprintf(tf, "#ent %d type=%d rule=%d xp=%d yp=%d vx=%d vy=%d ax=%d para=%d behave=%d state=%d\n", (int)e, (int)en.type, en.rule, en.xp, en.yp, milli(en.vx), milli(en.vy), milli(en.ax), milli(en.para), en.behave, en.state);
                }
            fprintf(tf, "%d gs=%d menu=%d/%d room=%d,%d p=%d,%d v=%d,%d ents=%d deaths=%d g=%d es=%d\n", t, game.gamestate, (int)game.currentmenuname, game.currentmenuoption, game.roomx, game.roomy,
                    xp, yp, vx, vy, (int)obj.entities.size(), game.deathcounts, game.gravitycontrol, esum);
        }
    }
    if (savetest && !strcmp(savetest, "write"))
    {
        const char* sd = getenv("VVVVVV_SAVEDIR"); if (!sd) sd = "/tmp/vvvvvv_host_saves";
        if (save_test_write(sd)) return 1;
    }
    if (tf) fclose(tf);
    if (stf) fclose(stf);
    fprintf(stderr, "done: %d ticks, gamestate=%d room=%d,%d draw calls=%lu\n", ticks, game.gamestate, game.roomx, game.roomy, vvv_draw_calls);
    return 0;
}
