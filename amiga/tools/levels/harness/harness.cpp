/* Dumps every room the level classes can produce, for a set of game states.
 * Built twice: against the original sources (ORIGINAL) and against the
 * extract_rooms.py output + rooms.pak (PACKED). The two dumps must match. */
#include <stdio.h>
#include <stdlib.h>
#include <string>
#include <vector>
#include "Game.h"
#include "Entity.h"
#include "Spacestation2.h"
#include "Otherlevel.h"
#include "Labclass.h"
#include "WarpClass.h"
#include "Finalclass.h"
#include "Tower.h"
#ifdef PACKED
#include "roompack.h"
#endif

Game game;
entityclass obj;

void entityclass::createentity(int xp, int yp, int t, int m1, int m2, int p1, int p2, int p3, int p4) {
    char b[160];
    snprintf(b, sizeof b, "ent %d %d %d %d %d %d %d %d %d", xp, yp, t, m1, m2, p1, p2, p3, p4);
    log.push_back(b);
}

void entityclass::createblock(int t, int xp, int yp, int w, int h, int trig, const std::string& script, ActivityContext c) {
    char b[160];
    snprintf(b, sizeof b, "block %d %d %d %d %d %d %d ", t, xp, yp, w, h, trig, (int) c);
    log.push_back(b + script);
}

static unsigned long hash_tiles(const short* p, int n) {
    unsigned long h = 2166136261u;
    for (int i = 0; i < n; i++) { h ^= (unsigned short) p[i]; h *= 16777619u; h &= 0xffffffffu; }
    return h;
}

#ifdef PACKED
static std::vector<int> s_used;
extern "C" void roompack_fatal(const char* msg, int id) { fprintf(stderr, "%s %d\n", msg, id); exit(2); }
extern "C" const short* harness_roompack_get(int id) { s_used[id]++; return roompack_get(id); }
extern "C" void harness_roompack_load(int id, short* d, unsigned long n) { s_used[id]++; roompack_load(id, d, n); }
#endif

static int s_nonempty;

static void emit(const char* cls, int rx, int ry, const short* tiles, const char* name, const std::string& extra) {
    unsigned long h = hash_tiles(tiles, 1200);
    bool empty = true;
    for (int i = 0; i < 1200; i++) if (tiles[i]) { empty = false; break; }
    if (empty && obj.log.empty()) return;
    s_nonempty++;
    printf("%s %d %d tiles=%08lx name=\"%s\" %s\n", cls, rx, ry, h, name ? name : "(null)", extra.c_str());
    for (size_t i = 0; i < obj.log.size(); i++) printf("  %s\n", obj.log[i].c_str());
}

static void dump_state(const char* label) {
    printf("=== %s\n", label);
    spacestation2class ss; otherlevelclass ol; labclass lb; warpclass wp; finalclass fn;
    char extra[128];
    for (int ry = 0; ry < 200; ry++) for (int rx = 0; rx < 200; rx++) {
        obj.log.clear(); obj.entities.assign(1, entclass());
        const short* t = ss.loadlevel(rx, ry);
        snprintf(extra, sizeof extra, "sp=%d", ss.roomname_special);
        emit("ss", rx, ry, t, ss.roomname, extra);

        obj.log.clear(); obj.entities.assign(1, entclass());
        t = ol.loadlevel(rx, ry);
        snprintf(extra, sizeof extra, "sp=%d hidden=\"%s\" ts=%d", ol.roomname_special, ol.hiddenname ? ol.hiddenname : "", ol.roomtileset);
        emit("ol", rx, ry, t, ol.roomname, extra);

        obj.log.clear(); obj.entities.assign(1, entclass());
        t = lb.loadlevel(rx, ry);
        snprintf(extra, sizeof extra, "sp=%d rcol=%d", lb.roomname_special, lb.rcol);
        emit("lb", rx, ry, t, lb.roomname, extra);

        obj.log.clear(); obj.entities.assign(1, entclass());
        t = wp.loadlevel(rx, ry);
        snprintf(extra, sizeof extra, "sp=%d rcol=%d wx=%d wy=%d", wp.roomname_special, wp.rcol, wp.warpx, wp.warpy);
        emit("wp", rx, ry, t, wp.roomname, extra);

        obj.log.clear(); obj.entities.assign(1, entclass());
        t = fn.loadlevel(rx, ry);
        snprintf(extra, sizeof extra, "sp=%d wx=%d wy=%d", fn.roomname_special, fn.warpx, fn.warpy);
        emit("fn", rx, ry, t, fn.roomname, extra);
    }
    printf("game: tele=\"%s\" swn=%d test=%d\n", game.teleportscript.c_str(), game.swnmode, game.test);
}

int main(int argc, char** argv) {
#ifdef PACKED
    if (argc < 2) { fprintf(stderr, "usage: %s rooms.pak\n", argv[0]); return 1; }
    FILE* f = fopen(argv[1], "rb");
    if (!f) { perror(argv[1]); return 1; }
    static unsigned char buf[1 << 20];
    unsigned long n = fread(buf, 1, sizeof buf, f);
    fclose(f);
    if (roompack_init(buf, n) != 0) { fprintf(stderr, "bad pack\n"); return 1; }
    s_used.assign(roompack_count(), 0);
#else
    (void) argc; (void) argv;
#endif
    static towerclass tower;   /* constructor loads the main tower map and background */
    printf("tower main=%08lx back=%08lx\n", hash_tiles(tower.contents, 40 * 700), hash_tiles(tower.back, 40 * 120));
    tower.loadminitower1(); printf("mini1=%08lx\n", hash_tiles(tower.minitower, 40 * 100));
    tower.loadminitower2(); printf("mini2=%08lx\n", hash_tiles(tower.minitower, 40 * 100));

    struct { const char* label; void (*set)(void); } states[] = {
        { "default", [] {} },
        { "timetrial", [] { game.intimetrial = true; game.timetriallevel = 5; } },
        { "nocutscenes", [] { game.nocutscenes = true; } },
        { "nodeath", [] { game.nodeathmode = true; } },
        { "translator", [] { game.translator_exploring = true; } },
        { "trinkets20+secretlab", [] { game.stat_trinkets = 20; game.insecretlab = true; } },
        { "altstates1+lastsaved2", [] { obj.altstates = 1; game.lastsaved = 2; } },
        { "altstates2+lastsaved4+companion", [] { obj.altstates = 2; game.lastsaved = 4; game.companion = 1; } },
        { "flags", [] { for (int i = 0; i < 100; i++) obj.flags[i] = true; for (int i = 0; i < 6; i++) game.crewstats[i] = true; } },
    };
    for (auto& s : states) {
        game = Game(); obj.altstates = 0; for (int i = 0; i < 100; i++) obj.flags[i] = false;
        s.set();
        s_nonempty = 0;
        dump_state(s.label);
        fprintf(stderr, "%-34s %d non-empty rooms\n", s.label, s_nonempty);
    }
#ifdef PACKED
    int unused = 0;
    for (size_t i = 0; i < s_used.size(); i++) if (!s_used[i]) { fprintf(stderr, "pack entry %zu never requested\n", i); unused++; }
    fprintf(stderr, "pack entries: %zu, never requested: %d\n", s_used.size(), unused);
#endif
    return 0;
}
