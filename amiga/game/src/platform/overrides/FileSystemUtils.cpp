/* Amiga FileSystemUtils: no PhysFS, no zip, no XML. Assets are not read through this interface
 * on the Amiga (the platform layer loads data/*.bin itself); saves live in saves/ next to the exe.
 * Same function set as the host implementation (amiga/port/src/FileSystemUtils.cpp). */
#include "FileSystemUtils.h"
#include "BinaryBlob.h"
#include "tinyxml2.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern "C" {
void vvvFsInit(void);
unsigned char vvvFsExists(const char *path);
unsigned char vvvFsDelete(const char *path);
unsigned char vvvFsSave(const char *path, const unsigned char *data, unsigned long len);
unsigned char *vvvFsLoad(const char *path, unsigned long *len);
}

static bool s_init = false;
static bool s_levelerr = false;
static char s_levelerrtext[64] = "";
static char s_savedir[] = "saves";

int FILESYSTEM_init(char*, char*, char*, char*, char*) { vvvFsInit(); s_init = true; return 1; }
bool FILESYSTEM_isInit(void) { return s_init; }
void FILESYSTEM_deinit(void) { s_init = false; }
char* FILESYSTEM_getUserSaveDirectory(void) { return s_savedir; }
char* FILESYSTEM_getUserLevelDirectory(void) { return s_savedir; }
char* FILESYSTEM_getUserMainLangDirectory(void) { return s_savedir; }
bool FILESYSTEM_isMainLangDirFromRepo(void) { return false; }
bool FILESYSTEM_doesLangDirExist(void) { return true; }
bool FILESYSTEM_doesFontsDirExist(void) { return true; }
bool FILESYSTEM_setLangWriteDir(void) { return false; }
bool FILESYSTEM_restoreWriteDir(void) { return true; }
bool FILESYSTEM_isFile(const char* filename) { return vvvFsExists(filename); }
bool FILESYSTEM_isMounted(const char*) { return false; }
void FILESYSTEM_loadZip(const char*) {}
bool FILESYSTEM_mountAssets(const char*) { return true; }
void FILESYSTEM_unmountAssets(void) {}
/* The graphics are baked into data/*.bin: report the original PNGs as mounted so the game does
 * not take its "custom asset" branches (one-way tile recolouring etc.). */
bool FILESYSTEM_isAssetMounted(const char* filename) { return strncmp(filename, "graphics/", 9) == 0; }
bool FILESYSTEM_areAssetsInSameRealDir(const char*, const char*) { return true; }
bool FILESYSTEM_saveFile(const char* name, const unsigned char* data, size_t len) { return vvvFsSave(name, data, len); }
void FILESYSTEM_loadFileToMemory(const char* name, unsigned char** mem, size_t* len)
{
    unsigned long l = 0;
    *mem = vvvFsLoad(name, &l);
    if (len) *len = l;
}
SDL_IOStream* FILESYSTEM_loadAssetRWops(const char*) { return NULL; }
void FILESYSTEM_loadAssetToMemory(const char*, unsigned char** mem, size_t* len) { *mem = NULL; if (len) *len = 0; }
bool FILESYSTEM_loadBinaryBlob(binaryBlob*, const char*) { return false; }
bool FILESYSTEM_saveTiXml2Document(const char*, tinyxml2::XMLDocument&, bool) { return false; }
bool FILESYSTEM_loadTiXml2Document(const char*, tinyxml2::XMLDocument&) { return false; }
bool FILESYSTEM_loadAssetTiXml2Document(const char*, tinyxml2::XMLDocument&) { return false; }
void FILESYSTEM_enumerateLevelDirFileNames(void (*)(const char*)) {}
const char* FILESYSTEM_enumerate(const char*, EnumHandle*) { return NULL; }
const char* FILESYSTEM_enumerateAssets(const char*, EnumHandle*) { return NULL; }
const char* FILESYSTEM_enumerateLanguageCodes(EnumHandle*) { return NULL; }
void FILESYSTEM_freeEnumerate(EnumHandle*) {}
bool FILESYSTEM_levelDirHasError(void) { return s_levelerr; }
void FILESYSTEM_clearLevelDirError(void) { s_levelerr = false; }
const char* FILESYSTEM_getLevelDirError(void) { return s_levelerrtext; }
void FILESYSTEM_setLevelDirError(const char* text, const char*, ...) { s_levelerr = true; snprintf(s_levelerrtext, sizeof s_levelerrtext, "%s", text); }
bool FILESYSTEM_openDirectoryEnabled(void) { return false; }
bool FILESYSTEM_openDirectory(const char*) { return false; }
bool FILESYSTEM_delete(const char* name) { return vvvFsDelete(name) || !vvvFsExists(name); }
void FILESYSTEM_deleteLevelSaves(void) {}
