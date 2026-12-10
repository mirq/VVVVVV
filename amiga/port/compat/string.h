/* C library header wrapper: the Amiga mini_std / Bartman sys-include headers have no extern "C"
 * guards, so C++ code would see C++-mangled memset/strlen/... Include the real header inside one. */
#ifdef __cplusplus
extern "C" {
#endif
#include_next <string.h>
#ifdef __cplusplus
}
#endif
