/* Binary, big-endian replacement for the tinyxml2 save code in Game.cpp.
 *
 * Every integer is written byte by byte (no struct casts), so files are
 * identical on the Amiga and on little-endian hosts.
 *
 * unlock.vvv  : "VVST" u16 version(1) | unlock[25] u8 | unlocknotify[25] u8 |
 *               6x(besttimes,bestframes,besttrinkets,bestlives,bestrank) s32 |
 *               bestgamedeaths s32 | stat_trinkets s32 | swnbestrank s32 |
 *               swnrecord s32 | settings: musicvol s16, soundvol s16, flipmode u8,
 *               slowdown u8, noflashing u8
 * qsave/tsave : "VVSV" u16 version(1) | explored[400] u8 | flags[100] u8 |
 *               crewstats[6] u8 | collect[100] u8 | savex,savey,saverx,savery,
 *               savegc,savedir,savepoint,companion,lastsaved,supercrewmate,
 *               scmprogress,frames,seconds,minutes,hours,deathcounts,totalflips,
 *               hardestroomdeaths,hardestroom_x,hardestroom_y,currentsong
 *               (all s32) | flags u8: hardestroom_specialname, finalmode,
 *               finalstretch, showtargets, hardestroom_finalstretch | string(teleportscript) | string(hardestroom)
 *               string = u8 length + bytes
 */
#include "Game.h"
#include "Map.h"
#include "Entity.h"
#include "Music.h"
#include "Graphics.h"
#include "FileSystemUtils.h"
#include "Vlogging.h"
#include "ScreenSettings.h"
#include <stdlib.h>

namespace {
struct W {
    unsigned char b[2048]; size_t n;
    W() : n(0) {}
    void u8(int v) { if (n < sizeof b) b[n++] = (unsigned char)v; }
    void u16(int v) { u8(v >> 8); u8(v); }
    void s32(int v) { u8(v >> 24); u8(v >> 16); u8(v >> 8); u8(v); }
    void str(const std::string& s) { int l = (int)s.size(); if (l > 255) l = 255; u8(l); for (int i = 0; i < l; i++) u8(s[i]); }
    void tag(const char* t) { for (int i = 0; i < 4; i++) u8(t[i]); }
};
struct R {
    const unsigned char* b; size_t n, p; bool ok;
    R(const unsigned char* d, size_t len) : b(d), n(len), p(0), ok(true) {}
    int u8() { if (p >= n) { ok = false; return 0; } return b[p++]; }
    int u16() { int h = u8(); return (h << 8) | u8(); }
    int s32() { unsigned v = 0; for (int i = 0; i < 4; i++) v = (v << 8) | (unsigned)u8(); return (int)v; }
    std::string str() { int l = u8(); std::string s; for (int i = 0; i < l; i++) s += (char)u8(); return s; }
    bool tag(const char* t) { for (int i = 0; i < 4; i++) if (u8() != (unsigned char)t[i]) ok = false; return ok; }
};
}

bool Game::savestats(const struct ScreenSettings*, bool)
{
    W w; w.tag("VVST"); w.u16(1);
    for (int i = 0; i < numunlock; i++) w.u8(unlock[i]);
    for (int i = 0; i < numunlock; i++) w.u8(unlocknotify[i]);
    for (int i = 0; i < numtrials; i++) { w.s32(besttimes[i]); w.s32(bestframes[i]); w.s32(besttrinkets[i]); w.s32(bestlives[i]); w.s32(bestrank[i]); }
    w.s32(bestgamedeaths); w.s32(stat_trinkets); w.s32(swnbestrank); w.s32(swnrecord);
    w.u16(music.user_music_volume); w.u16(music.user_sound_volume);
    w.u8(graphics.setflipmode); w.u8(slowdown); w.u8(noflashingmode);
    return FILESYSTEM_saveFile("saves/unlock.vvv", w.b, w.n);
}
bool Game::savesettings(const struct ScreenSettings* s) { return savestats(s, true); }

void Game::loadstats(struct ScreenSettings* screen_settings)
{
    unsigned char* mem = NULL; size_t len = 0;
    FILESYSTEM_loadFileToMemory("saves/unlock.vvv", &mem, &len);
    if (mem == NULL) { savestats(screen_settings, true); return; }
    R r(mem, len);
    if (r.tag("VVST") && r.u16() == 1)
    {
        for (int i = 0; i < numunlock; i++) unlock[i] = r.u8();
        for (int i = 0; i < numunlock; i++) unlocknotify[i] = r.u8();
        for (int i = 0; i < numtrials; i++) { besttimes[i] = r.s32(); bestframes[i] = r.s32(); besttrinkets[i] = r.s32(); bestlives[i] = r.s32(); bestrank[i] = r.s32(); }
        bestgamedeaths = r.s32(); stat_trinkets = r.s32(); swnbestrank = r.s32(); swnrecord = r.s32();
        int mv = r.u16(), sv = r.u16();
        bool fm = r.u8(); int sd = r.u8(); bool nf = r.u8();
        if (r.ok) { music.user_music_volume = mv; music.user_sound_volume = sv; graphics.setflipmode = fm; if (sd) slowdown = sd; noflashingmode = nf; }
        else vlog_error("unlock.vvv truncated");
    }
    else vlog_error("unlock.vvv: bad header");
    free(mem);
}
void Game::loadsettings(struct ScreenSettings*) {}

static void fill_summary(Game::Summary* s, Game* g)
{
    s->exists = true; s->seconds = g->seconds; s->minutes = g->minutes; s->hours = g->hours;
    s->saverx = g->saverx; s->savery = g->savery; s->trinkets = g->trinkets();
    for (int i = 0; i < Game::numcrew; i++) s->crewstats[i] = g->crewstats[i];
}

struct Game::Summary Game::writemaingamesave(unsigned char* out, size_t* len)
{
    struct Game::Summary summary; SDL_zero(summary);
    if (map.custommode || inspecial()) { *len = 0; return summary; }
    W w; w.tag("VVSV"); w.u16(1);
    for (int i = 0; i < 400; i++) w.u8(map.explored[i]);
    for (int i = 0; i < 100; i++) w.u8(obj.flags[i]);
    for (int i = 0; i < numcrew; i++) w.u8(crewstats[i]);
    for (int i = 0; i < 100; i++) w.u8(obj.collect[i]);
    w.s32(savex); w.s32(savey); w.s32(saverx); w.s32(savery); w.s32(savegc); w.s32(savedir);
    w.s32(savepoint); w.s32(companion); w.s32(lastsaved); w.s32(supercrewmate); w.s32(scmprogress);
    w.s32(frames); w.s32(seconds); w.s32(minutes); w.s32(hours); w.s32(deathcounts); w.s32(totalflips);
    w.s32(hardestroomdeaths); w.s32(hardestroom_x); w.s32(hardestroom_y);
    w.s32(music.nicefade ? music.nicechange : music.currentsong);
    w.u8(hardestroom_specialname); w.u8(map.finalmode); w.u8(map.finalstretch); w.u8(map.showtargets); w.u8(hardestroom_finalstretch);
    w.str(teleportscript); w.str(hardestroom);
    memcpy(out, w.b, w.n); *len = w.n;
    fill_summary(&summary, this);
    return summary;
}

bool Game::readmaingamesave(const unsigned char* data, size_t len)
{
    R r(data, len);
    if (!r.tag("VVSV") || r.u16() != 1) { vlog_error("bad save header"); return false; }
    for (int i = 0; i < 400; i++) map.explored[i] = r.u8();
    for (int i = 0; i < 100; i++) obj.flags[i] = r.u8();
    for (int i = 0; i < numcrew; i++) crewstats[i] = r.u8();
    for (int i = 0; i < 100; i++) obj.collect[i] = r.u8();
    savex = r.s32(); savey = r.s32(); saverx = r.s32(); savery = r.s32(); savegc = r.s32(); savedir = r.s32();
    savepoint = r.s32(); companion = r.s32(); lastsaved = r.s32(); supercrewmate = r.s32(); scmprogress = r.s32();
    frames = r.s32(); seconds = r.s32(); minutes = r.s32(); hours = r.s32(); deathcounts = r.s32(); totalflips = r.s32();
    hardestroomdeaths = r.s32(); hardestroom_x = r.s32(); hardestroom_y = r.s32();
    int song = r.s32();
    hardestroom_specialname = r.u8(); map.finalmode = r.u8(); map.finalstretch = r.u8(); map.showtargets = r.u8();
    hardestroom_finalstretch = r.u8();
    teleportscript = r.str(); hardestroom = r.str();
    if (!r.ok) { vlog_error("save truncated"); return false; }
    if (song != -1) music.play(song);
    if (map.finalmode) { map.final_colormode = false; map.final_mapcol = 0; map.final_colorframe = 0; }
    if (map.finalstretch) { map.final_colormode = true; map.final_mapcol = 0; map.final_colorframe = 1; }
    map.showteleporters = true;
    if (obj.flags[12]) map.showtargets = true;
    if (obj.flags[42]) map.showtrinkets = true;
    return true;
}

static bool load_save(Game* g, const char* name)
{
    unsigned char* mem = NULL; size_t len = 0;
    FILESYSTEM_loadFileToMemory(name, &mem, &len);
    if (!mem) return false;
    bool ok = g->readmaingamesave(mem, len);
    free(mem);
    return ok;
}
static bool store_save(Game* g, const char* name, struct Game::Summary* sum)
{
    unsigned char buf[2048]; size_t len = 0;
    *sum = g->writemaingamesave(buf, &len);
    if (len == 0) return false;
    return FILESYSTEM_saveFile(name, buf, len);
}
static void summary_from(Game* g, const char* name, struct Game::Summary* s)
{
    SDL_zero(*s);
    unsigned char* mem = NULL; size_t len = 0;
    FILESYSTEM_loadFileToMemory(name, &mem, &len);
    if (!mem) return;
    /* peek at the summary fields by loading into a scratch Game copy is too heavy;
     * parse the header fields directly (same layout as writemaingamesave) */
    R r(mem, len);
    if (r.tag("VVSV") && r.u16() == 1)
    {
        r.p += 400 + 100;
        for (int i = 0; i < Game::numcrew; i++) s->crewstats[i] = r.u8();
        int collected = 0; for (int i = 0; i < 100; i++) collected += r.u8();
        r.s32(); r.s32(); s->saverx = r.s32(); s->savery = r.s32();
        r.p += 2 * 4 + 5 * 4; /* savegc, savedir, savepoint..scmprogress */
        r.s32(); s->seconds = r.s32(); s->minutes = r.s32(); s->hours = r.s32();
        s->trinkets = collected;
        if (r.ok) { s->exists = true; }
    }
    free(mem);
}

void Game::loadquick(void) { load_save(this, "saves/qsave.vvv"); }
void Game::loadtele(void) { load_save(this, "saves/tsave.vvv"); }
bool Game::savetele(void)
{
    if (map.custommode || inspecial()) return false;
    if (!store_save(this, "saves/tsave.vvv", &last_telesave)) { vlog_error("Could Not Save game!"); return false; }
    return true;
}
bool Game::savequick(void)
{
    if (map.custommode || inspecial()) return false;
    if (!store_save(this, "saves/qsave.vvv", &last_quicksave)) { vlog_error("Could Not Save game!"); return false; }
    return true;
}
void Game::loadsummary(void)
{
    summary_from(this, "saves/tsave.vvv", &last_telesave);
    summary_from(this, "saves/qsave.vvv", &last_quicksave);
}
/* custom levels are dropped */
void Game::customloadquick(const std::string&) {}
bool Game::customsavequick(const std::string&) { return false; }
void Game::loadcustomlevelstats(void) {}
void Game::savecustomlevelstats(void) {}
