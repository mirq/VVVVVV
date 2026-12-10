/* Paula audio for the VVVVVV port: streamed music + one-shot sound effects.
 *
 * Channels 0 (left) and 3 (right) play the same music stream; channels 1 (left) and
 * 2 (right) play sound effects. No interrupt handler is installed: paulaUpdate() polls
 * INTREQR once per frame and refills the music double buffer from disk in small chunks,
 * so a slow disk read never stalls a single frame for long.
 *
 * Music files: .v6m (amiga/tools/audio/make_music.py). Effects: ACE ptplayer .sfx v2
 * files (amiga/tools/audio/make_sfx.py), loaded to chip RAM once at start.
 * Requires the OS to be usable for file reads (ACE file API).
 */
#ifndef PAULA_H
#define PAULA_H

#include <ace/types.h>

#ifdef __cplusplus
extern "C" {
#endif

#define PAULA_SFX_MAX 32

/* Allocates chip buffers. Returns 0 on success. */
UBYTE paulaCreate(void);
void paulaDestroy(void);

/* Loads effect `ubId` from a .sfx v2 file into chip RAM. Returns 0 on success. */
UBYTE paulaSfxLoad(UBYTE ubId, const char *szPath);

/* Plays effect `ubId` on the less recently used effect channel. Volume 0..64. */
void paulaSfxPlay(UBYTE ubId, UBYTE ubVolume);

/* Starts streaming a .v6m file, looping it. Returns 0 on success. Stops any current track. */
UBYTE paulaMusicPlay(const char *szPath);
void paulaMusicStop(void);
UBYTE paulaMusicIsPlaying(void);

/* Music volume 0..64 (applied immediately). */
void paulaMusicSetVolume(UBYTE ubVolume);
UBYTE paulaMusicGetVolume(void);

/* Call once per frame (50 Hz). Keeps the stream fed and silences finished effects. */
void paulaUpdate(void);

#ifdef __cplusplus
}
#endif

#endif
