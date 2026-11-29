/*
 * Put in front of sdwrite.c for sdwrite-order-test, so the test can make its allocations fail.
 */

#include <stddef.h>

void* failalloc_calloc(size_t count, size_t size);
int failalloc_posix_memalign(void** memory, size_t alignment, size_t size);

#define calloc failalloc_calloc
#define posix_memalign failalloc_posix_memalign
