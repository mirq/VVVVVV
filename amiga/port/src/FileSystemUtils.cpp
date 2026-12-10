/* Port replacement for FileSystemUtils.cpp (no PhysFS, no zip, no XML).
 * Plain stdio. Read-only assets from $VVVVVV_DATA (default ~/vvvvvv-data/data),
 * save files in $VVVVVV_SAVEDIR (default /tmp/vvvvvv_host_saves).
 * The Amiga build provides its own implementation of the same interface. */
#include "FileSystemUtils.h"
#include "BinaryBlob.h"
#include "tinyxml2.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static char s_data[512], s_save[512];
static bool s_init = false;
static bool s_levelerr = false;
static char s_levelerrtext[64] = "";

static void make_dirs(const char* path)
{
    char tmp[600];
    snprintf(tmp, sizeof(tmp), "%s", path);
    for (char* p = tmp + 1; *p; p++)
        if (*p == '/') { *p = 0; mkdir(tmp, 0755); *p = '/'; }
    mkdir(tmp, 0755);
}

int FILESYSTEM_init(char*, char*, char*, char*, char*)
{
    const char* d = getenv("VVVVVV_DATA");
    if (d) snprintf(s_data, sizeof(s_data), "%s", d);
    else snprintf(s_data, sizeof(s_data), "%s/vvvvvv-data/data", getenv("HOME") ? getenv("HOME") : ".");
    const char* s = getenv("VVVVVV_SAVEDIR");
    snprintf(s_save, sizeof(s_save), "%s", s ? s : "/tmp/vvvvvv_host_saves");
    make_dirs(s_save);
    s_init = true;
    return 1;
}
bool FILESYSTEM_isInit(void) { return s_init; }
void FILESYSTEM_deinit(void) { s_init = false; }
char* FILESYSTEM_getUserSaveDirectory(void) { return s_save; }
char* FILESYSTEM_getUserLevelDirectory(void) { return s_save; }
char* FILESYSTEM_getUserMainLangDirectory(void) { return s_save; }
bool FILESYSTEM_isMainLangDirFromRepo(void) { return false; }
bool FILESYSTEM_doesLangDirExist(void) { return false; }
bool FILESYSTEM_doesFontsDirExist(void) { return false; }
bool FILESYSTEM_setLangWriteDir(void) { return false; }
bool FILESYSTEM_restoreWriteDir(void) { return true; }

static bool fexists(const char* path) { struct stat st; return stat(path, &st) == 0; }
static void path_save(char* out, size_t n, const char* name) { snprintf(out, n, "%s/%s", s_save, name); }
static void path_asset(char* out, size_t n, const char* name) { snprintf(out, n, "%s/%s", s_data, name); }

bool FILESYSTEM_isFile(const char* filename) { char p[700]; path_save(p, sizeof p, filename); return fexists(p); }
bool FILESYSTEM_isMounted(const char*) { return false; }
void FILESYSTEM_loadZip(const char*) {}
bool FILESYSTEM_mountAssets(const char*) { return true; }
void FILESYSTEM_unmountAssets(void) {}
bool FILESYSTEM_isAssetMounted(const char* filename) { char p[700]; path_asset(p, sizeof p, filename); return fexists(p); }
bool FILESYSTEM_areAssetsInSameRealDir(const char*, const char*) { return true; }

bool FILESYSTEM_saveFile(const char* name, const unsigned char* data, size_t len)
{
    char p[700]; path_save(p, sizeof p, name);
    char dir[700]; snprintf(dir, sizeof dir, "%s", p);
    char* sl = strrchr(dir, '/'); if (sl) { *sl = 0; make_dirs(dir); }
    FILE* f = fopen(p, "wb"); if (!f) return false;
    size_t w = fwrite(data, 1, len, f); fclose(f);
    return w == len;
}

static void load_file(const char* p, unsigned char** mem, size_t* len)
{
    *mem = NULL; if (len) *len = 0;
    FILE* f = fopen(p, "rb"); if (!f) return;
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    unsigned char* b = (unsigned char*)malloc(n > 0 ? n : 1);
    if (fread(b, 1, n, f) != (size_t)n) { free(b); fclose(f); return; }
    fclose(f);
    *mem = b; if (len) *len = n;
}
void FILESYSTEM_loadFileToMemory(const char* name, unsigned char** mem, size_t* len)
{ char p[700]; path_save(p, sizeof p, name); load_file(p, mem, len); }
SDL_IOStream* FILESYSTEM_loadAssetRWops(const char*) { return NULL; }
void FILESYSTEM_loadAssetToMemory(const char* name, unsigned char** mem, size_t* len)
{ char p[700]; path_asset(p, sizeof p, name); load_file(p, mem, len); }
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
bool FILESYSTEM_delete(const char* name) { char p[700]; path_save(p, sizeof p, name); return remove(p) == 0 || !fexists(p); }
void FILESYSTEM_deleteLevelSaves(void) {}
