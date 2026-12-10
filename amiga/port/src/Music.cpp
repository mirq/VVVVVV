/* Port replacement for Music.cpp: same song-selection state machine as the
 * original (currentsong / nicechange / halted...), but no audio. Fades finish
 * instantly. The Amiga build keeps this logic and adds ptplayer calls at the
 * marked hooks (vvv_music_play / vvv_sfx_play). */
#define MUSIC_DEFINITION
#include "Music.h"
#include "Game.h"
#include "UtilityClass.h"
#include "Graphics.h"
#include "Map.h"
#include "Script.h"
#include "Vlogging.h"

extern "C" void vvv_music_play(int song);
extern "C" void vvv_music_stop(void);
extern "C" void vvv_sfx_play(int sfx);

static bool s_paused = true;

musicclass::musicclass(void)
{
    safeToProcessMusic = false;
    m_doFadeInVol = false;
    m_doFadeOutVol = false;
    controlVolume = 0;
    user_music_volume = USER_VOLUME_MAX;
    user_sound_volume = USER_VOLUME_MAX;
    currentsong = -1;
    haltedsong = -1;
    nicechange = -1;
    nicefade = false;
    quick_fade = true;
    mmmmmm = false;
    usingmmmmmm = false;
    num_pppppp_tracks = 16;
    num_mmmmmm_tracks = 0;
}

void musicclass::init(void) { num_pppppp_tracks = 16; }
void musicclass::destroy(void) {}
extern "C" void vvv_music_volume(int volume);
/* 0..USER_VOLUME_MAX in the original; the platform maps it to Paula's 0..64 */
void musicclass::set_music_volume(int volume) { vvv_music_volume(volume); }
void musicclass::set_sound_volume(int) {}

bool musicclass::play(int t)
{
    if (num_pppppp_tracks > 0) t %= num_pppppp_tracks;
    safeToProcessMusic = true;
    if (currentsong == t && !m_doFadeOutVol) return true;
    currentsong = t;
    haltedsong = -1;
    if (t == -1) return true;
    s_paused = false;
    vvv_music_play(t);
    return true;
}
bool musicclass::playid(const char*) { return false; }
bool musicclass::idexists(const char*) { return false; }
bool musicclass::isextra(int) { return false; }
const char* musicclass::getid(int) { return ""; }

void musicclass::resume(void)
{
    if (currentsong == -1) { currentsong = haltedsong; haltedsong = -1; }
    /* pause() stopped the stream: start it again (from the top: the stream has no resume point) */
    if (s_paused && currentsong != -1) vvv_music_play(currentsong);
    s_paused = false;
}
void musicclass::resumefade(const int) { resume(); }
void musicclass::fadein(void) { resumefade(3000); }
void musicclass::pause(void) { s_paused = true; vvv_music_stop(); }
void musicclass::haltdasmusik(void) { haltdasmusik(false); }
void musicclass::haltdasmusik(const bool from_fade)
{
    pause();
    haltedsong = currentsong;
    currentsong = -1;
    m_doFadeInVol = false;
    m_doFadeOutVol = false;
    if (!from_fade) { nicefade = false; nicechange = -1; }
}
void musicclass::silencedasmusik(void) { controlVolume = 0; m_doFadeInVol = false; m_doFadeOutVol = false; }
void musicclass::fadeMusicVolumeIn(int) {}
void musicclass::fadeMusicVolumeOut(const int) { haltdasmusik(true); }
void musicclass::fadeout(const bool quick_fade_) { quick_fade = quick_fade_; fadeMusicVolumeOut(0); }
void musicclass::processmusicfadein(void) {}
void musicclass::processmusicfadeout(void) {}
void musicclass::processmusic(void)
{
    if (!safeToProcessMusic) return;
    if (nicefade && halted())
    {
        play(nicechange);
        nicechange = -1;
        nicefade = false;
    }
}
void musicclass::niceplay(int t)
{
    if (currentsong != t)
    {
        if (currentsong != -1) fadeout(false);
        nicefade = true;
    }
    nicechange = t;
}

static const int areamap[] = {
    4, 3, 3, 3, 3, 3, 3, 3, 4,-2, 4, 4, 4,12,12,12,12,12,12,12,
    4, 3, 3, 3, 3, 3, 3, 4, 4,-2, 4, 4, 4, 4,12,12,12,12,12,12,
    4, 4, 4, 4, 3, 4, 4, 4, 4,-2, 4, 4, 4, 4,12,12,12,12,12,12,
    4, 4, 4, 4, 3, 4, 4, 4, 4,-2, 4, 4, 1, 1, 1, 1,12,12,12,12,
    4, 4, 3, 3, 3, 4, 4, 4, 4,-2,-2,-2, 1, 1, 1, 1, 4, 4, 4, 4,
    4, 4, 4, 4, 4, 4, 4, 4, 4,-2, 1, 1, 1, 1, 1, 1,11,11,-1, 4,
    4, 4, 4, 4, 4, 4, 4, 4, 4,-2, 1, 1, 1, 1, 1, 1, 1,11,11,11,
    4, 4, 4, 4, 4, 4, 4, 4, 4,-2, 1, 1, 1, 1, 1, 1, 1, 1, 1,11,
    4, 4, 4, 4, 4, 4, 4, 4, 4,-2, 4, 4, 4, 1, 1, 1, 1, 1, 1, 3,
    4, 4, 4, 4, 4, 4, 4, 4,-2,-2, 4, 4, 4, 1, 1, 1, 1, 1, 1, 4,
    4, 4,-1,-1,-1, 4, 4, 4, 4,-2, 4, 4, 4, 1, 1, 1, 1, 1, 1, 4,
    4, 4,-1,-1,-1, 4, 4, 4, 4,-2, 4, 1, 1, 1, 1, 1, 1, 1, 1, 4,
    4, 4, 4, 4, 4, 4, 4, 4, 4,-2, 4, 1, 1, 1, 1, 1, 1, 4, 1, 4,
    4, 4, 4, 4, 4, 4, 4, 4, 4,-2, 4, 1, 1, 1, 1, 1, 1, 4, 1, 4,
    4, 4, 4, 4, 4, 4, 4, 4, 4,-2, 4,-1,-3, 4, 4, 4, 4, 4, 1, 4,
    4, 4, 4, 4, 4, 3, 3, 3, 4,-2, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4,
    4, 4, 3, 3, 3, 3, 3, 3, 4,-2, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4,
    4, 3, 3, 3, 3, 3, 3, 3, 4,-2, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4,
    3, 3, 3, 3, 3, 4, 4, 3, 4,-2, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4,
    3, 3, 3, 3, 3, 4, 4, 3, 4,-2, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4
};

SDL_COMPILE_TIME_ASSERT(areamap, SDL_arraysize(areamap) == 20 * 20);

void musicclass::changemusicarea(int x, int y)
{
    int room;
    int track;

    if (script.running)
    {
        return;
    }

    room = musicroom(x, y);

    if (!INBOUNDS_ARR(room, areamap))
    {
        SDL_assert(0 && "Music map index out-of-bounds!");
        return;
    }

    track = areamap[room];

    switch (track)
    {
    case -1:
        /* Don't change music. */
        return;
    case -2:
        /* Special case: Tower music, changes with Flip Mode. */
        if (graphics.setflipmode)
        {
            track = 9; /* ecroF evitisoP */
        }
        else
        {
            track = 2; /* Positive Force */
        }
        break;
    case -3:
        /* Special case: start of Space Station 2. */
        if (game.intimetrial)
        {
            track = 1; /* Pushing Onwards */
        }
        else
        {
            track = 4; /* Passion for Exploring */
        }
        break;
    }

    niceplay(track);
}

bool musicclass::playef(int t) { vvv_sfx_play(t); return true; }
bool musicclass::playefid(const char*) { return false; }
bool musicclass::soundidexists(const char*) { return false; }
bool musicclass::soundisextra(int) { return false; }
const char* musicclass::getsoundid(int) { return ""; }
void musicclass::pauseef(void) {}
void musicclass::resumeef(void) {}
bool musicclass::halted(void) { return s_paused; }
void musicclass::updatemutestate(void) {}
