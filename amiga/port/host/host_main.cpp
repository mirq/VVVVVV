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

extern bool vvv_port_init(void);
extern void vvv_port_tick(bool render);
extern void vvv_port_shutdown(void);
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
        key.keymap[actions[i].key] = false;
    for (unsigned i = 0; i < sizeof(actions) / sizeof(actions[0]); i++)
        if (mask & (1ul << i)) key.keymap[actions[i].key] = true;
}

/* print a vfloat as integer thousandths without touching float conversions
 * that the fixed build lacks: scale via vfloat arithmetic. */
static int milli(vfloat v) { return (int)(v * 1000); }

int main(int argc, char** argv)
{
    const char* replay = NULL; const char* tracepath = NULL;
    int ticks = 600; bool render = true;
    for (int i = 1; i < argc; i++)
    {
        if (!strcmp(argv[i], "--replay") && i + 1 < argc) replay = argv[++i];
        else if (!strcmp(argv[i], "--ticks") && i + 1 < argc) ticks = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--trace") && i + 1 < argc) tracepath = argv[++i];
        else if (!strcmp(argv[i], "--no-render")) render = false;
        else if (!strcmp(argv[i], "--dump-frames")) { i++; /* not implemented: headless backend has no pixels */ }
        else if (!strcmp(argv[i], "--every")) { i++; }
        else { fprintf(stderr, "usage: %s [--replay F] [--ticks N] [--trace F] [--no-render]\n", argv[0]); return 2; }
    }
    if (replay && !load_replay(replay)) return 1;

    FILE* tf = tracepath ? fopen(tracepath, "w") : NULL;
    if (!vvv_port_init()) return 1;

    int step = 0, stepleft = s_nsteps ? s_steps[0].ticks : 0;
    for (int t = 0; t < ticks; t++)
    {
        unsigned long mask = 0;
        while (step < s_nsteps && stepleft == 0) { step++; stepleft = step < s_nsteps ? s_steps[step].ticks : 0; }
        if (step < s_nsteps) { mask = s_steps[step].mask; stepleft--; }
        apply_keys(mask);

        vvv_port_tick(render);

        if (tf)
        {
            int idx = obj.getplayer();
            int xp = 0, yp = 0, vx = 0, vy = 0;
            if (idx >= 0) { xp = obj.entities[idx].xp; yp = obj.entities[idx].yp; vx = milli(obj.entities[idx].vx); vy = milli(obj.entities[idx].vy); }
            fprintf(tf, "%d gs=%d menu=%d/%d room=%d,%d p=%d,%d v=%d,%d ents=%d deaths=%d\n", t, game.gamestate, (int)game.currentmenuname, game.currentmenuoption, game.roomx, game.roomy,
                    xp, yp, vx, vy, (int)obj.entities.size(), game.deathcounts);
        }
    }
    if (tf) fclose(tf);
    fprintf(stderr, "done: %d ticks, gamestate=%d room=%d,%d draw calls=%lu\n", ticks, game.gamestate, game.roomx, game.roomy, vvv_draw_calls);
    return 0;
}
