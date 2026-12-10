/* Room tile pack reader (format: amiga/tools/levels/extract_rooms.py).
 * Portable C, big-endian data read byte by byte, so it runs on the Amiga and
 * on little-endian hosts alike. */
#ifndef ROOMPACK_H
#define ROOMPACK_H

#ifdef __cplusplus
extern "C" {
#endif

#define ROOMPACK_ROOM_SHORTS 1200

/* Hand the whole pack (already in memory, owned by the caller) to the reader.
 * Returns 0 on success, -1 if the header is not a valid V6RP pack. */
int roompack_init(const unsigned char *pData, unsigned long ulSize);

/* Number of entries in the pack. */
int roompack_count(void);

/* Decode entry `id` (must be a 1200-tile room) into an internal buffer and
 * return it. The buffer is overwritten by the next roompack_get call. */
const short *roompack_get(int id);

/* Decode entry `id` into dst; `n` must equal the entry's length. Calls made before
 * roompack_init() (from global constructors) are queued and performed by roompack_init(). */
void roompack_load(int id, short *dst, unsigned long n);

/* Called on any pack error (bad id, wrong length, corrupt stream).
 * Provided by the platform layer; must not return. */
void roompack_fatal(const char *msg, int id);

#ifdef __cplusplus
}
#endif

#endif
