/* Port replacement: no Steam/GOG. */
#include "Network.h"
int32_t NETWORK_init(void) { return 1; }
void NETWORK_shutdown(void) {}
void NETWORK_update(void) {}
void NETWORK_unlockAchievement(const char *name) { (void)name; }
int32_t NETWORK_getAchievementProgress(const char *name) { (void)name; return 0; }
void NETWORK_setAchievementProgress(const char *name, int32_t stat) { (void)name; (void)stat; }
