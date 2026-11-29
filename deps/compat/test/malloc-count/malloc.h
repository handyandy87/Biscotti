// newlib's struct mallinfo, for malloc.c on the Mac, and the arena malloc.c's dlmalloc grows into.
#pragma once
#include <stddef.h>
struct mallinfo {
    size_t arena, ordblks, smblks, hblks, hblkhd, usmblks, fsmblks, uordblks, fordblks, keepcost;
};
void* fake_morecore(ptrdiff_t bytes);
