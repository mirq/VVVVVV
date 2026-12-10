#include "paula.h"
#include <ace/managers/memory.h>
#include <ace/managers/system.h>
#include <ace/utils/custom.h>
#include <ace/utils/disk_file.h>
#include <ace/utils/file.h>
#include <hardware/dmabits.h>
#include <hardware/intbits.h>

#define CLOCK_PAL 3546895UL
#define CLOCK_NTSC 3579545UL

#define MUSIC_HALF 8192   /* bytes per half buffer: ~1 s at 8 kHz */
#define MUSIC_CHUNK 2048  /* bytes read from disk per paulaUpdate() */
#define MUSIC_HEADER 16
#define FILL_NONE 0xFF

typedef struct {
	UWORD *pData;
	ULONG ulBytes;
	UWORD uwWords;
	UWORD uwPeriod;
} tSfx;

static UWORD *s_pSilence;           /* chip: 2 zero words, looped by idle channels */
static tSfx s_pSfx[PAULA_SFX_MAX];
static UBYTE s_ubNextSfxChannel = 1;
static UBYTE s_pSilencePending[4];

static UBYTE *s_pMusicBuffer[2];    /* chip */
static tFile *s_pMusicFile;
static ULONG s_ulMusicLength;       /* samples in the track */
static ULONG s_ulMusicLoop;         /* restart position in samples */
static ULONG s_ulMusicPos;          /* next sample to read from the file */
static UWORD s_uwMusicPeriod;
static UBYTE s_isMusicPlaying;
static UBYTE s_isFirstLatch;
static UBYTE s_ubMusicLatched;      /* buffer Paula is playing now */
static UBYTE s_ubFillBuffer = FILL_NONE;
static UWORD s_uwFillPos;
static UBYTE s_ubMusicVolume = 64;

static ULONG clockConstant(void) {
	return systemIsPal() ? CLOCK_PAL : CLOCK_NTSC;
}

static UWORD rd16(const UBYTE *p) {
	return (UWORD)((p[0] << 8) | p[1]);
}

static ULONG rd32(const UBYTE *p) {
	return ((ULONG)p[0] << 24) | ((ULONG)p[1] << 16) | ((ULONG)p[2] << 8) | p[3];
}

/* Paula needs DMA off for at least one sample period before a restart is noticed.
 * The longest period used here is ~450 colour clocks, about two raster lines. */
static void waitLines(UBYTE ubLines) {
	while(ubLines--) {
		UBYTE ubLine = g_pCustom->vhposr >> 8;
		while((UBYTE)(g_pCustom->vhposr >> 8) == ubLine) {
			continue;
		}
	}
}

UBYTE paulaCreate(void) {
	s_pSilence = memAllocChipClear(4);
	s_pMusicBuffer[0] = memAllocChipClear(MUSIC_HALF);
	s_pMusicBuffer[1] = memAllocChipClear(MUSIC_HALF);
	if(!s_pSilence || !s_pMusicBuffer[0] || !s_pMusicBuffer[1]) {
		paulaDestroy();
		return 1;
	}
	g_pCustom->dmacon = DMAF_AUDIO;
	for(UBYTE i = 0; i < 4; ++i) {
		g_pCustom->aud[i].ac_vol = 0;
		g_pCustom->aud[i].ac_ptr = s_pSilence;
		g_pCustom->aud[i].ac_len = 2;
		g_pCustom->aud[i].ac_per = 400;
	}
	g_pCustom->intreq = INTF_AUD0 | INTF_AUD1 | INTF_AUD2 | INTF_AUD3;
	return 0;
}

void paulaDestroy(void) {
	paulaMusicStop();
	g_pCustom->dmacon = DMAF_AUDIO;
	for(UBYTE i = 0; i < PAULA_SFX_MAX; ++i) {
		if(s_pSfx[i].pData) {
			memFree(s_pSfx[i].pData, s_pSfx[i].ulBytes);
			s_pSfx[i].pData = 0;
		}
	}
	for(UBYTE i = 0; i < 2; ++i) {
		if(s_pMusicBuffer[i]) {
			memFree(s_pMusicBuffer[i], MUSIC_HALF);
			s_pMusicBuffer[i] = 0;
		}
	}
	if(s_pSilence) {
		memFree(s_pSilence, 4);
		s_pSilence = 0;
	}
}

UBYTE paulaSfxLoad(UBYTE ubId, const char *szPath) {
	UBYTE pHeader[9];
	tFile *pFile;
	ULONG ulBytes;
	if(ubId >= PAULA_SFX_MAX) {
		return 1;
	}
	pFile = diskFileOpen(szPath, DISK_FILE_MODE_READ, 1);
	if(!pFile) {
		return 1;
	}
	if(fileReadBytes(pFile, pHeader, sizeof(pHeader)) != sizeof(pHeader) ||
		pHeader[0] != 2 || rd32(pHeader + 5) != 0) {
		fileClose(pFile);
		return 1;
	}
	s_pSfx[ubId].uwWords = rd16(pHeader + 1);
	ulBytes = (ULONG)s_pSfx[ubId].uwWords * 2;
	s_pSfx[ubId].uwPeriod = (UWORD)((clockConstant() + rd16(pHeader + 3) / 2) / rd16(pHeader + 3));
	s_pSfx[ubId].pData = memAllocChip(ulBytes);
	if(!s_pSfx[ubId].pData) {
		fileClose(pFile);
		return 1;
	}
	s_pSfx[ubId].ulBytes = ulBytes;
	fileReadBytes(pFile, (UBYTE *)s_pSfx[ubId].pData, ulBytes);
	fileClose(pFile);
	return 0;
}

void paulaSfxPlay(UBYTE ubId, UBYTE ubVolume) {
	UBYTE ubCh;
	UWORD uwBit;
	const tSfx *pSfx;
	if(ubId >= PAULA_SFX_MAX || !s_pSfx[ubId].pData) {
		return;
	}
	pSfx = &s_pSfx[ubId];
	ubCh = s_ubNextSfxChannel;
	s_ubNextSfxChannel = (ubCh == 1) ? 2 : 1;
	uwBit = (UWORD)(1 << ubCh);

	g_pCustom->dmacon = uwBit;
	waitLines(3);
	/* Skip the leading zero word; it is there for ptplayer-style looping. */
	g_pCustom->aud[ubCh].ac_ptr = pSfx->pData + 1;
	g_pCustom->aud[ubCh].ac_len = pSfx->uwWords - 1;
	g_pCustom->aud[ubCh].ac_per = pSfx->uwPeriod;
	g_pCustom->aud[ubCh].ac_vol = ubVolume > 64 ? 64 : ubVolume;
	g_pCustom->dmacon = DMAF_SETCLR | uwBit;
	/* Paula latches the pointer within a few lines; next frame we queue silence
	 * so the effect plays once instead of looping. */
	s_pSilencePending[ubCh] = 1;
}

/* Reads up to ulBytes of music, wrapping at the loop point. */
static void musicRead(UBYTE *pDest, ULONG ulBytes) {
	while(ulBytes) {
		ULONG ulLeft = s_ulMusicLength - s_ulMusicPos;
		ULONG ulNow = ulBytes < ulLeft ? ulBytes : ulLeft;
		if(ulNow) {
			fileReadBytes(s_pMusicFile, pDest, ulNow);
			pDest += ulNow;
			ulBytes -= ulNow;
			s_ulMusicPos += ulNow;
		}
		if(s_ulMusicPos >= s_ulMusicLength) {
			s_ulMusicPos = s_ulMusicLoop;
			fileSeek(s_pMusicFile, MUSIC_HEADER + s_ulMusicLoop, FILE_SEEK_SET);
		}
	}
}

UBYTE paulaMusicPlay(const char *szPath) {
	UBYTE pHeader[MUSIC_HEADER];
	UWORD uwRate;
	paulaMusicStop();
	s_pMusicFile = diskFileOpen(szPath, DISK_FILE_MODE_READ, 1);
	if(!s_pMusicFile) {
		return 1;
	}
	if(fileReadBytes(s_pMusicFile, pHeader, MUSIC_HEADER) != MUSIC_HEADER ||
		pHeader[0] != 'V' || pHeader[1] != '6' || pHeader[2] != 'M' || pHeader[3] != 'U' ||
		rd16(pHeader + 4) != 1) {
		fileClose(s_pMusicFile);
		s_pMusicFile = 0;
		return 1;
	}
	uwRate = rd16(pHeader + 6);
	s_ulMusicLength = rd32(pHeader + 8);
	s_ulMusicLoop = rd32(pHeader + 12);
	if(!uwRate || s_ulMusicLength < 2 * MUSIC_HALF || s_ulMusicLoop >= s_ulMusicLength) {
		fileClose(s_pMusicFile);
		s_pMusicFile = 0;
		return 1;
	}
	s_uwMusicPeriod = (UWORD)((clockConstant() + uwRate / 2) / uwRate);
	s_ulMusicPos = 0;
	musicRead(s_pMusicBuffer[0], MUSIC_HALF);
	musicRead(s_pMusicBuffer[1], MUSIC_HALF);

	g_pCustom->intreq = INTF_AUD0 | INTF_AUD3;
	g_pCustom->aud[0].ac_ptr = (UWORD *)s_pMusicBuffer[0];
	g_pCustom->aud[3].ac_ptr = (UWORD *)s_pMusicBuffer[0];
	g_pCustom->aud[0].ac_len = MUSIC_HALF / 2;
	g_pCustom->aud[3].ac_len = MUSIC_HALF / 2;
	g_pCustom->aud[0].ac_per = s_uwMusicPeriod;
	g_pCustom->aud[3].ac_per = s_uwMusicPeriod;
	g_pCustom->aud[0].ac_vol = s_ubMusicVolume;
	g_pCustom->aud[3].ac_vol = s_ubMusicVolume;
	s_ubMusicLatched = 0;
	s_isFirstLatch = 1;
	s_ubFillBuffer = FILL_NONE;
	s_isMusicPlaying = 1;
	/* Both channels start in the same write, so they stay in phase. */
	g_pCustom->dmacon = DMAF_SETCLR | DMAF_AUD0 | DMAF_AUD3;
	return 0;
}

void paulaMusicStop(void) {
	if(!s_isMusicPlaying && !s_pMusicFile) {
		return;
	}
	g_pCustom->dmacon = DMAF_AUD0 | DMAF_AUD3;
	g_pCustom->aud[0].ac_vol = 0;
	g_pCustom->aud[3].ac_vol = 0;
	s_isMusicPlaying = 0;
	if(s_pMusicFile) {
		fileClose(s_pMusicFile);
		s_pMusicFile = 0;
	}
}

UBYTE paulaMusicIsPlaying(void) {
	return s_isMusicPlaying;
}

void paulaMusicSetVolume(UBYTE ubVolume) {
	s_ubMusicVolume = ubVolume > 64 ? 64 : ubVolume;
	if(s_isMusicPlaying) {
		g_pCustom->aud[0].ac_vol = s_ubMusicVolume;
		g_pCustom->aud[3].ac_vol = s_ubMusicVolume;
	}
}

UBYTE paulaMusicGetVolume(void) {
	return s_ubMusicVolume;
}

void paulaUpdate(void) {
	for(UBYTE ubCh = 1; ubCh <= 2; ++ubCh) {
		if(s_pSilencePending[ubCh]) {
			g_pCustom->aud[ubCh].ac_ptr = s_pSilence;
			g_pCustom->aud[ubCh].ac_len = 2;
			s_pSilencePending[ubCh] = 0;
		}
	}
	if(!s_isMusicPlaying) {
		return;
	}
	if(g_pCustom->intreqr & INTF_AUD0) {
		/* Paula has just started a buffer: queue the other one behind it. */
		UBYTE ubNow = s_isFirstLatch ? 0 : (UBYTE)(s_ubMusicLatched ^ 1);
		UBYTE ubNext = (UBYTE)(ubNow ^ 1);
		g_pCustom->intreq = INTF_AUD0 | INTF_AUD3;
		g_pCustom->aud[0].ac_ptr = (UWORD *)s_pMusicBuffer[ubNext];
		g_pCustom->aud[3].ac_ptr = (UWORD *)s_pMusicBuffer[ubNext];
		s_ubMusicLatched = ubNow;
		if(s_isFirstLatch) {
			/* Buffer 1 is still fresh from paulaMusicPlay(). */
			s_isFirstLatch = 0;
		}
		else {
			/* The buffer that just finished is free; refill it over the next frames. */
			s_ubFillBuffer = ubNext;
			s_uwFillPos = 0;
		}
	}
	if(s_ubFillBuffer != FILL_NONE) {
		musicRead(s_pMusicBuffer[s_ubFillBuffer] + s_uwFillPos, MUSIC_CHUNK);
		s_uwFillPos += MUSIC_CHUNK;
		if(s_uwFillPos >= MUSIC_HALF) {
			s_ubFillBuffer = FILL_NONE;
		}
	}
}
