#include <SDL3/SDL.h>

extern "C" void vvv_name_texture(SDL_Texture*, const char*);
#include "ButtonGlyphs.h"
extern "C" void vvv_perf_mark(int what);
#include "CustomLevels.h"
#include "DeferCallbacks.h"
#include "Editor.h"
#include "Enums.h"
#include "Entity.h"
#include "Exit.h"
#include "FileSystemUtils.h"
#include "Font.h"
#include "FontBidi.h"
#include "Game.h"
#include "Graphics.h"
#include "GraphicsUtil.h"
#include "Input.h"
#include "InterimVersion.h"
#include "KeyPoll.h"
#include "LevelDebugger.h"
#include "Localization.h"
#include "LocalizationStorage.h"
#include "Logic.h"
#include "Map.h"
#include "Music.h"
#include "Network.h"
#include "preloader.h"
#include "ReleaseVersion.h"
#include "Render.h"
#include "RenderFixed.h"
#include "Screen.h"
#include "Script.h"
#include "UtilityClass.h"
#include "Vlogging.h"

scriptclass script;

std::vector<CustomEntity> customentities;
customlevelclass cl;
editorclass ed;

UtilityClass help;
Graphics graphics;
musicclass music;
Game game;
KeyPoll key;
mapclass map;
entityclass obj;
Screen gameScreen;

static bool startinplaytest = false;
static bool savefileplaytest = false;
static int savex = 0;
static int savey = 0;
static int saverx = 0;
static int savery = 0;
static int savegc = 0;
static int savemusic = -1;
static std::string playassets;

static std::string playtestname;



enum FuncType
{
    Func_null,
    Func_fixed,
    Func_input,
    Func_delta
};

struct ImplFunc
{
    enum FuncType type;
    void (*func)(void);
};

static void runscript(void)
{
    script.run();
}

static void teleportermodeinput(void)
{
    if (game.useteleporter)
    {
        teleporterinput();
    }
    else
    {
        script.run();
        gameinput();
    }
}

static void flipmodeoff(void)
{
    graphics.flipmode = false;
}

static void focused_begin(void);
static void focused_end(void);

static const inline struct ImplFunc* get_gamestate_funcs(
    const int gamestate,
    int* num_implfuncs
) {
    switch (gamestate)
    {

#define FUNC_LIST_BEGIN(GAMESTATE) \
    case GAMESTATE: \
    { \
        static const struct ImplFunc implfuncs[] = { \
            {Func_fixed, focused_begin},

#define FUNC_LIST_END \
            {Func_fixed, focused_end} \
        }; \
        *num_implfuncs = SDL_arraysize(implfuncs); \
        return implfuncs; \
    }

    FUNC_LIST_BEGIN(GAMEMODE)
        {Func_fixed, runscript},
        {Func_fixed, gamerenderfixed},
        {Func_delta, gamerender},
        {Func_input, gameinput},
        {Func_fixed, gamelogic},
    FUNC_LIST_END

    FUNC_LIST_BEGIN(TITLEMODE)
        {Func_input, titleinput},
        {Func_fixed, titlerenderfixed},
        {Func_delta, titlerender},
        {Func_fixed, titlelogic},
    FUNC_LIST_END

    FUNC_LIST_BEGIN(MAPMODE)
        {Func_fixed, maprenderfixed},
        {Func_delta, maprender},
        {Func_input, mapinput},
        {Func_fixed, maplogic},
    FUNC_LIST_END

    FUNC_LIST_BEGIN(TELEPORTERMODE)
        {Func_fixed, teleporterrenderfixed},
        {Func_delta, teleporterrender},
        {Func_input, teleportermodeinput},
        {Func_fixed, maplogic},
    FUNC_LIST_END

    FUNC_LIST_BEGIN(GAMECOMPLETE)
        {Func_fixed, gamecompleterenderfixed},
        {Func_delta, gamecompleterender},
        {Func_input, gamecompleteinput},
        {Func_fixed, gamecompletelogic},
    FUNC_LIST_END

    FUNC_LIST_BEGIN(GAMECOMPLETE2)
        {Func_fixed, gamecompleterenderfixed2},
        {Func_delta, gamecompleterender2},
        {Func_input, gamecompleteinput2},
        {Func_fixed, gamecompletelogic2},
    FUNC_LIST_END

    FUNC_LIST_BEGIN(EDITORMODE)
        {Func_fixed, flipmodeoff},
        {Func_input, editorinput},
        {Func_fixed, editorlogic},
        {Func_fixed, editorrenderfixed},
        {Func_delta, editorrender},
    FUNC_LIST_END

    FUNC_LIST_BEGIN(PRELOADER)
        {Func_input, preloaderinput},
        {Func_fixed, preloaderrenderfixed},
        {Func_delta, preloaderrender},
    FUNC_LIST_END

#undef FUNC_LIST_END
#undef FUNC_LIST_BEGIN

    }

    SDL_assert(0 && "Invalid gamestate!");
    return NULL;
}

enum IndexCode
{
    Index_none,
    Index_end
};

static const struct ImplFunc* gamestate_funcs = NULL;
static int num_gamestate_funcs = 0;
static int gamestate_func_index = -1;

static enum IndexCode increment_gamestate_func_index(void)
{
    gamestate_func_index++;

    if (gamestate_func_index == num_gamestate_funcs)
    {
        /* Reached the end of current gamestate order.
         * Re-fetch for new order if gamestate changed.
         */
        gamestate_funcs = get_gamestate_funcs(
            game.gamestate,
            &num_gamestate_funcs
        );

        /* Also run callbacks that were deferred to end of func sequence. */
        DEFER_execute_callbacks();

        gamestate_func_index = 0;

        return Index_end;
    }

    return Index_none;
}

static void unfocused_run(void);

static const struct ImplFunc unfocused_func_list[] = {
    {
        Func_input, /* we still need polling when unfocused */
        NULL
    },
    {
        Func_delta,
        unfocused_run
    }
};
static const struct ImplFunc* unfocused_funcs = unfocused_func_list;
static int num_unfocused_funcs = SDL_arraysize(unfocused_func_list);
static int unfocused_func_index = 0; // This does not get incremented on start, do NOT use -1!

static enum IndexCode increment_unfocused_func_index(void)
{
    unfocused_func_index++;

    if (unfocused_func_index == num_unfocused_funcs)
    {
        unfocused_func_index = 0;

        return Index_end;
    }

    return Index_none;
}

static const struct ImplFunc** active_funcs = NULL;
static int* num_active_funcs = NULL;
static int* active_func_index = NULL;
static enum IndexCode (*increment_func_index)(void) = NULL;

enum LoopCode
{
    Loop_continue,
    Loop_stop
};

static enum LoopCode loop_assign_active_funcs(void)
{
    if (key.isActive)
    {
        active_funcs = &gamestate_funcs;
        num_active_funcs = &num_gamestate_funcs;
        active_func_index = &gamestate_func_index;
        increment_func_index = &increment_gamestate_func_index;
    }
    else
    {
        active_funcs = &unfocused_funcs;
        num_active_funcs = &num_unfocused_funcs;
        active_func_index = &unfocused_func_index;
        increment_func_index = &increment_unfocused_func_index;
    }
    return Loop_continue;
}

static enum LoopCode loop_run_active_funcs(void)
{
    while ((*active_funcs)[*active_func_index].type != Func_delta)
    {
        const struct ImplFunc* implfunc = &(*active_funcs)[*active_func_index];
        enum IndexCode index_code;

        if (implfunc->type == Func_input && !game.inputdelay)
        {
            key.Poll();
        }

        if (implfunc->type != Func_null && implfunc->func != NULL)
        {
            vvv_perf_mark(100 + *active_func_index);
            implfunc->func();
            vvv_perf_mark(200 + *active_func_index);
        }

        index_code = increment_func_index();

        if (index_code == Index_end)
        {
            return Loop_continue;
        }
    }

    /* About to switch over to rendering... but call this first. */
    graphics.renderfixedpre();

    return Loop_stop;
}

static enum LoopCode loop_begin(void);
static enum LoopCode loop_end(void);

static enum LoopCode (*const meta_funcs[])(void) = {
    loop_begin,
    loop_assign_active_funcs,
    loop_run_active_funcs,
    loop_end
};
static int meta_func_index = 0;

static void inline fixedloop(void)
{
    while (true)
    {
        enum LoopCode loop_code = meta_funcs[meta_func_index]();
        if (loop_code == Loop_stop) break;
        meta_func_index = (meta_func_index + 1) % SDL_arraysize(meta_funcs);
    }
}
static void inline deltaloop(void);
static void cleanup(void)
{
    /* Order matters! */
    if (FILESYSTEM_isInit()) /* not necessary but silences logs */
    {
        game.savestatsandsettings();
    }

    graphics.grphx.destroy();
    graphics.destroy_buffers();
    graphics.destroy();
    font::bidi_destroy();
    font::destroy();
    gameScreen.destroy();
    music.destroy();
    map.destroy();
    NETWORK_shutdown();
    loc::resettext(true);
    SDL_Quit();
    FILESYSTEM_deinit();
}

#ifdef VVV_AMIGA
extern "C" void vvv_platform_exit(int code); /* amiga_main.c: ACE teardown (calls cleanup()) */
#endif
SDL_NORETURN void VVV_exit(const int exit_code)
{
#ifdef VVV_AMIGA
    vvv_platform_exit(exit_code);
#endif
    cleanup();
    exit(exit_code);
}


/* ---- port entry points (called by host_main.cpp / the Amiga main loop) ---- */
extern "C" bool vvv_port_init(void)
{
    vlog_init();
    if (!FILESYSTEM_init(NULL, NULL, NULL, NULL, NULL))
    {
        vlog_error("Unable to initialize filesystem!");
        return false;
    }
    NETWORK_init();

    // Set up screen
    graphics.init();

    game.init();
    game.seed_use_sdl_getticks = false;

    game.gamestate = PRELOADER;

    game.menustart = false;

    // Initialize title screen to cyan
    graphics.titlebg.colstate = 10;
    map.nexttowercolour();

    map.ypos = (700-29) * 8;
    map.oldypos = map.ypos;
    map.setbgobjlerp(graphics.towerbg);
    map.setbgobjlerp(graphics.titlebg);

    {
        // Prioritize unlock.vvv first (2.2 and below),
        // but settings have been migrated to settings.vvv (2.3 and up)
        struct ScreenSettings screen_settings;
        SDL_zero(screen_settings);
        ScreenSettings_default(&screen_settings);
        game.loadstats(&screen_settings);
        game.loadsettings(&screen_settings);
        gameScreen.init(&screen_settings);
    }

    BUTTONGLYPHS_init();
    font::load_main();
    font::bidi_init();

    // This loads music too...
    if (!graphics.reloadresources())
    {
        /* Something wrong with the default assets? We can't use them to
         * display the error message, and we have to bail. */
        const char* message;
        if (FILESYSTEM_levelDirHasError())
        {
            message = FILESYSTEM_getLevelDirError();
        }
        else
        {
            message = loc::gettext("Something went wrong, but we forgot the error message.");
        }
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Error", message, NULL);

        VVV_exit(1);
    }

    loc::loadtext(false);
    loc::loadlanguagelist();
    game.createmenu(Menu::mainmenu);

    graphics.create_buffers();
    {
        vvv_name_texture(graphics.gameTexture, "game");
        vvv_name_texture(graphics.gameplayTexture, "gameplay");
        vvv_name_texture(graphics.menuTexture, "menu");
        vvv_name_texture(graphics.ghostTexture, "ghost");
        vvv_name_texture(graphics.tempShakeTexture, "shake");
        vvv_name_texture(graphics.foregroundTexture, "foreground");
        vvv_name_texture(graphics.backgroundTexture, "background");
        vvv_name_texture(graphics.tempScrollingTexture, "tempscroll");
        vvv_name_texture(graphics.towerbg.texture, "towerbg");
        vvv_name_texture(graphics.titlebg.texture, "titlebg");
    }

#ifdef VVV_AMIGA
    game.skipfakeload = true; /* the fake loading screen is ~9 full-screen fills: far too slow on a 68000 */
#endif
    if (game.skipfakeload)
        game.gamestate = TITLEMODE;
    if (game.slowdown == 0) game.slowdown = 30;

    int min_lang_set = loc::lang_set_current;
    if (false)
    {
        /* For people who manage tons of basedirs, never re-ask
         * the language, except in the default basedir. */
        min_lang_set = 1;
    }

    if (loc::lang_set < min_lang_set && !loc::languagelist.empty())
    {
        loc::pre_title_lang_menu = true;
        game.gamestate = TITLEMODE;
        game.menustart = true;
        game.createmenu(Menu::language);
        game.currentmenuoption = loc::languagelist_curlang;
    }

    //Check to see if you've already unlocked some achievements here from before the update
    if (game.swnbestrank > 0){
        if(game.swnbestrank >= 1) game.unlockAchievement("vvvvvvsupgrav5");
        if(game.swnbestrank >= 2) game.unlockAchievement("vvvvvvsupgrav10");
        if(game.swnbestrank >= 3) game.unlockAchievement("vvvvvvsupgrav15");
        if(game.swnbestrank >= 4) game.unlockAchievement("vvvvvvsupgrav20");
        if(game.swnbestrank >= 5) game.unlockAchievement("vvvvvvsupgrav30");
        if(game.swnbestrank >= 6) game.unlockAchievement("vvvvvvsupgrav60");
    }

    if (game.unlock[UnlockTrophy_GAME_COMPLETE])
    {
        game.unlockAchievement("vvvvvvgamecomplete");
    }
    if (game.unlock[UnlockTrophy_FLIPMODE_COMPLETE])
    {
        game.unlockAchievement("vvvvvvgamecompleteflip");
    }
    if (game.unlock[UnlockTrophy_NODEATHMODE_COMPLETE])
    {
        game.unlockAchievement("vvvvvvmaster");
    }

    if (game.bestgamedeaths > -1) {
        if (game.bestgamedeaths <= 500) {
            game.unlockAchievement("vvvvvvcomplete500");
        }
        if (game.bestgamedeaths <= 250) {
            game.unlockAchievement("vvvvvvcomplete250");
        }
        if (game.bestgamedeaths <= 100) {
            game.unlockAchievement("vvvvvvcomplete100");
        }
        if (game.bestgamedeaths <= 50) {
            game.unlockAchievement("vvvvvvcomplete50");
        }
    }

    if (game.bestrank[TimeTrial_SPACESTATION1] >= 3)
    {
        game.unlockAchievement("vvvvvvtimetrial_station1_fixed");
    }
    if (game.bestrank[TimeTrial_LABORATORY] >= 3)
    {
        game.unlockAchievement("vvvvvvtimetrial_lab_fixed");
    }
    if (game.bestrank[TimeTrial_TOWER] >= 3)
    {
        game.unlockAchievement("vvvvvvtimetrial_tower_fixed");
    }
    if (game.bestrank[TimeTrial_SPACESTATION2] >= 3)
    {
        game.unlockAchievement("vvvvvvtimetrial_station2_fixed");
    }
    if (game.bestrank[TimeTrial_WARPZONE] >= 3)
    {
        game.unlockAchievement("vvvvvvtimetrial_warp_fixed");
    }
    if (game.bestrank[TimeTrial_FINALLEVEL] >= 3)
    {
        game.unlockAchievement("vvvvvvtimetrial_final_fixed");
    }

    obj.init();

    obj.init();

    key.isActive = true;

    gamestate_funcs = get_gamestate_funcs(game.gamestate, &num_gamestate_funcs);
    loop_assign_active_funcs();
    return true;
}

/* One logic tick. Equivalent to one pass of the original deltaloop's
 * "while (accumulator >= timestep)" body followed by its render step. */
#ifdef VVV_AMIGA
extern "C" void vvv_set_flipmode(int on); /* amiga/game/src/platform/sdl_amiga.cpp */
#endif
extern "C" void vvv_port_tick(bool render)
{
    vvv_perf_mark(0);
    enum IndexCode index_code = increment_func_index();
    if (index_code == Index_end)
    {
        loop_assign_active_funcs();
    }
    graphics.renderfixedpost();
    fixedloop();
    vvv_perf_mark(1);
    graphics.alpha = 1;
    if (render && active_func_index != NULL && *active_func_index != -1 && active_funcs != NULL)
    {
        const struct ImplFunc* implfunc = &(*active_funcs)[*active_func_index];
        if (implfunc->type == Func_delta && implfunc->func != NULL)
        {
#ifdef VVV_AMIGA
            vvv_set_flipmode(graphics.flipmode);
#endif
            graphics.clear();
            graphics.set_render_target(graphics.gameTexture);
            vvv_perf_mark(115);
            implfunc->func();
            vvv_perf_mark(215);
            gameScreen.RenderPresent();
        }
    }
    vvv_perf_mark(2);
}

extern "C" void vvv_port_shutdown(void) { cleanup(); }

/* New game positioned at room rx,ry, player x,y, gravity g (0 normal, 1 flipped), through the
 * game's own quicksave loader. Used by the m68k profiler bench (@start); the host build has
 * the same logic in host_main.cpp. */
static int s_start_debug = 0;
/* debugging aid for the platform overlays */
extern "C" int vvv_port_debug_state(int what)
{
    switch (what)
    {
    case 0: return game.gamestate;
    case 1: return game.roomx;
    case 2: return game.roomy;
    case 3: return s_start_debug;
    case 4: return game.mapheld;
    case 5: return graphics.menuoffset;
    case 6: return graphics.resumegamemode;
    case 7: return (int) graphics.fademode;
    case 8: return game.press_map;
    case 9: return key.isDown(13);
    case 10: { const int i = obj.getplayer(); return i >= 0 ? obj.entities[i].xp : -1; }
    case 11: { const int i = obj.getplayer(); return i >= 0 ? obj.entities[i].yp : -1; }
    case 12: return graphics.flipmode;
    default: return 0;
    }
}

/* Testing aid (debugstart.txt "mode N"): start one of the game's modes directly, N = StartMode
 * (3-8 time trials, 11 secret lab, 12-19 intermissions; see Script.h). */
/* Testing aid (debugstart.txt "flip"): the next game starts in flip mode */
extern "C" void vvv_port_set_flipmode(int on) { graphics.setflipmode = on != 0; }
/* Testing aid (debugstart.txt "fcol"): the final level's colour cycling, as after the final
 * stretch trigger (Game.cpp state 3006-ish), without playing there */
extern "C" void vvv_port_debug_finalcolour(void)
{
    map.final_colormode = true;
    map.final_colorframe = 1;
    /* and the final stretch's starfield (Game.cpp sets these at the trigger) */
    map.finalstretch = true;
    map.warpx = false;
    map.warpy = false;
    map.background = 6;
}

extern "C" bool vvv_port_start_mode(int mode)
{
    if (mode < 0 || mode > Start_INTERMISSION2_VICTORIA) return false;
    music.currentsong = -1; music.nicefade = false;
    script.startgamemode((enum StartMode) mode);
    s_start_debug = 100 + mode;
    return true;
}

extern "C" bool vvv_port_start_at(int rx, int ry, int x, int y, int g)
{
    game.start();
    game.saverx = rx; game.savery = ry; game.savex = x; game.savey = y; game.savegc = g;
    game.savedir = 1; game.savepoint = 0; game.lastsaved = 0; game.teleportscript = "";
    music.currentsong = -1; music.nicefade = false;
    s_start_debug = 1;
    if (!game.savequick()) return false;
    s_start_debug = 2;
    script.startgamemode(Start_MAINGAME_QUICKSAVE);
    s_start_debug = 10 + game.gamestate;
    return true;
}

static enum LoopCode loop_begin(void)
{
    if (game.inputdelay)
    {
        key.Poll();
    }

    // Update network per frame.
    NETWORK_update();

    return Loop_continue;
}

static void unfocused_run(void)
{
    if (!game.blackout)
    {
        graphics.fill_rect(0, 0, 0);
#define FLIP(YPOS) graphics.flipmode ? 232 - YPOS : YPOS
#define FLIP_PR_CJK_LOW (graphics.flipmode ? PR_CJK_HIGH : PR_CJK_LOW)
#define FLIP_PR_CJK_HIGH (graphics.flipmode ? PR_CJK_LOW : PR_CJK_HIGH)
        /* The pause screen can also appear on the language screen, where highlighting
         * a language changes the used language metadata but not the loaded strings... */
        uint32_t flags = PR_CEN | PR_BOR | PR_FONT_IDX(loc::langmeta.font_idx, loc::langmeta.rtl);
        font::print(flags | FLIP_PR_CJK_HIGH, -1, FLIP(110), loc::gettext("Game paused"), 196 - help.glow, 255 - help.glow, 196 - help.glow);

        if (BUTTONGLYPHS_keyboard_is_available())
        {
            font::print(flags | FLIP_PR_CJK_LOW, -1, FLIP(120), loc::gettext("[click to resume]"), 196 - help.glow, 255 - help.glow, 196 - help.glow);

            font::print(flags | FLIP_PR_CJK_HIGH, -1, FLIP(220), loc::gettext("Press M to mute in game"), 164 - help.glow, 196 - help.glow, 164 - help.glow);
            font::print(flags, -1, FLIP(230), loc::gettext("Press N to mute music only"), 164 - help.glow, 196 - help.glow, 164 - help.glow);
        }
#undef FLIP_PR_CJK_HIGH
#undef FLIP_PR_CJK_LOW
#undef FLIP
    }
    graphics.render();
    //We are minimised, so lets put a bit of a delay to save CPU
#ifndef SDL_PLATFORM_EMSCRIPTEN
    SDL_Delay(100);
#endif
}

static void focused_begin(void)
{
    map.nexttowercolour_set = false;
}

static void focused_end(void)
{
    game.gameclock();
    music.processmusic();
    graphics.processfade();
}

static enum LoopCode loop_end(void)
{
    ++game.framecounter;

    //We did editorinput, now it's safe to turn this off
    key.linealreadyemptykludge = false;

    //Mute button
    if (key.isDown(KEYBOARD_m) && game.mutebutton<=0 && !key.textentry())
    {
        game.mutebutton = 8;
        if (game.muted)
        {
            game.muted = false;
        }
        else
        {
            game.muted = true;
        }
    }
    if(game.mutebutton>0)
    {
        game.mutebutton--;
    }

    if (key.isDown(KEYBOARD_n) && game.musicmutebutton <= 0 && !key.textentry())
    {
        game.musicmutebutton = 8;
        game.musicmuted = !game.musicmuted;
    }
    if (game.musicmutebutton > 0)
    {
        game.musicmutebutton--;
    }

    music.updatemutestate();

    if (key.resetWindow)
    {
        key.resetWindow = false;
        gameScreen.ResizeScreen(-1, -1);
    }

    return Loop_continue;
}
