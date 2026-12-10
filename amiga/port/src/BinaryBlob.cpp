/* Port stub: the music blob is handled by the platform audio layer. */
#include "BinaryBlob.h"
#include <string.h>
binaryBlob::binaryBlob(void) { memset(m_headers, 0, sizeof(m_headers)); memset(m_memblocks, 0, sizeof(m_memblocks)); }
bool binaryBlob::unPackBinary(const char*) { return false; }
int binaryBlob::getIndex(const char*) { return -1; }
int binaryBlob::getSize(int) { return 0; }
bool binaryBlob::nextExtra(size_t* start) { (void)start; return false; }
void binaryBlob::clear(void) {}
char* binaryBlob::getAddress(int) { return 0; }
