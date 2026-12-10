/* Thin C wrappers over ACE's file API for the C++ FileSystemUtils override.
 * Paths are relative to the current directory (the game starts in its own drawer). */
#include <ace/utils/disk_file.h>
#include <ace/utils/file.h>
#include <proto/dos.h>
#include <stdlib.h>
#include "vvv_libc.h"
#include <string.h>

void vvvFsInit(void) {
	BPTR lock = Lock((CONST_STRPTR)"saves", ACCESS_READ);
	if(lock) {
		UnLock(lock);
	}
	else {
		lock = CreateDir((CONST_STRPTR)"saves");
		if(lock) {
			UnLock(lock);
		}
	}
}

UBYTE vvvFsExists(const char *path) { return diskFileExists(path); }
UBYTE vvvFsDelete(const char *path) { return diskFileDelete(path); }

UBYTE vvvFsSave(const char *path, const UBYTE *data, ULONG len) {
	tFile *f = diskFileOpen(path, DISK_FILE_MODE_WRITE, 1);
	if(!f) {
		return 0;
	}
	/* ACE's diskFileWrite returns fwrite's item count (1), not bytes, for writes of 512 bytes
	 * or more (ACE 5feb792), so write in smaller chunks to get a usable byte count. */
	ULONG w = 0;
	while(w < len) {
		ULONG n = len - w > 256 ? 256 : len - w;
		ULONG done = fileWriteBytes(f, data + w, n);
		if(done != n) {
			break;
		}
		w += n;
	}
	fileClose(f);
	return w == len;
}

/* Returns a malloc'd buffer (caller free()s) or 0. */
UBYTE *vvvFsLoad(const char *path, ULONG *len) {
	*len = 0;
	if(!diskFileExists(path)) {
		return 0;
	}
	tFile *f = diskFileOpen(path, DISK_FILE_MODE_READ, 1);
	if(!f) {
		return 0;
	}
	LONG size = fileGetSize(f);
	UBYTE *buf = size > 0 ? (UBYTE *)malloc((size_t)size + 2) : 0;
	if(buf && fileReadBytes(f, buf, (ULONG)size) == (ULONG)size) {
		*len = (ULONG)size;
	}
	else if(buf) {
		free(buf);
		buf = 0;
	}
	fileClose(f);
	return buf;
}
