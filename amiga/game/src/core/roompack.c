#include "roompack.h"

#define ROW 40

static const unsigned char *s_pData;
static unsigned long s_ulSize;
static int s_count;
static short s_room[ROOMPACK_ROOM_SHORTS];

/* Loads requested before roompack_init(): global constructors (towerclass inside the
 * global mapclass) run before main() can read the pack from disk. They are replayed by
 * roompack_init(). */
#define ROOMPACK_PENDING_MAX 8
static struct {
	int id;
	short *dst;
	unsigned long n;
} s_pending[ROOMPACK_PENDING_MAX];
static int s_pendingCount;

static unsigned short rd16(const unsigned char *p) {
	return (unsigned short)((p[0] << 8) | p[1]);
}

static unsigned long rd32(const unsigned char *p) {
	return ((unsigned long)p[0] << 24) | ((unsigned long)p[1] << 16) |
		((unsigned long)p[2] << 8) | p[3];
}

int roompack_init(const unsigned char *pData, unsigned long ulSize) {
	if(ulSize < 8 || pData[0] != 'V' || pData[1] != '6' || pData[2] != 'R' ||
		pData[3] != 'P' || rd16(pData + 4) != 1) {
		return -1;
	}
	s_count = rd16(pData + 6);
	if(8UL + 8UL * (unsigned long)s_count > ulSize) {
		return -1;
	}
	s_pData = pData;
	s_ulSize = ulSize;
	for(int i = 0; i < s_pendingCount; ++i) {
		roompack_load(s_pending[i].id, s_pending[i].dst, s_pending[i].n);
	}
	s_pendingCount = 0;
	return 0;
}

int roompack_count(void) {
	return s_count;
}

void roompack_load(int id, short *dst, unsigned long n) {
	const unsigned char *pEntry, *p, *pEnd;
	unsigned long ulOut = 0, ulOffs;
	if(!s_pData && dst != s_room) {
		/* Before roompack_init(): remember the request, fill it on init. */
		if(s_pendingCount >= ROOMPACK_PENDING_MAX) {
			roompack_fatal("roompack: too many early loads", id);
		}
		s_pending[s_pendingCount].id = id;
		s_pending[s_pendingCount].dst = dst;
		s_pending[s_pendingCount].n = n;
		++s_pendingCount;
		return;
	}
	if(!s_pData || id < 0 || id >= s_count) {
		roompack_fatal("roompack: bad id", id);
	}
	pEntry = s_pData + 8 + 8 * id;
	ulOffs = rd32(pEntry);
	if(rd16(pEntry + 4) != n || ulOffs >= s_ulSize) {
		roompack_fatal("roompack: bad length", id);
	}
	p = s_pData + ulOffs;
	pEnd = s_pData + s_ulSize;
	while(ulOut < n) {
		unsigned char c;
		unsigned short uwCount;
		if(p >= pEnd) {
			roompack_fatal("roompack: truncated", id);
		}
		c = *p++;
		if(c < 0x40) {
			uwCount = c + 1;
			if(ulOut + uwCount > n || p + 2 * uwCount > pEnd) {
				roompack_fatal("roompack: literal overrun", id);
			}
			while(uwCount--) {
				dst[ulOut++] = (short)rd16(p);
				p += 2;
			}
		}
		else if(c < 0x80) {
			uwCount = c - 0x40 + 1;
			if(ulOut < ROW || ulOut + uwCount > n) {
				roompack_fatal("roompack: copy overrun", id);
			}
			while(uwCount--) {
				dst[ulOut] = dst[ulOut - ROW];
				++ulOut;
			}
		}
		else {
			short wValue;
			uwCount = c - 0x80 + 2;
			if(ulOut + uwCount > n || p + 2 > pEnd) {
				roompack_fatal("roompack: run overrun", id);
			}
			wValue = (short)rd16(p);
			p += 2;
			while(uwCount--) {
				dst[ulOut++] = wValue;
			}
		}
	}
}

const short *roompack_get(int id) {
	roompack_load(id, s_room, ROOMPACK_ROOM_SHORTS);
	return s_room;
}
