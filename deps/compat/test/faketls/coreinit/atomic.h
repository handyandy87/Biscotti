// coreinit's compare and swap for threadkeys.c on the Mac. fakeKeyPublished runs after a swap that stores 1,
// fakeKeySnapshot between cleanup's reads of a key.
#pragma once

#include <stdint.h>

typedef int BOOL;

extern void (*fakeKeyPublished)(volatile uint32_t* at);
extern void (*fakeKeySnapshot)(uint32_t key);

#define KEY_SNAPSHOT_SEAM(key)       \
    do {                             \
        if (fakeKeySnapshot)         \
            fakeKeySnapshot(key);    \
    } while (0)

static inline BOOL OSCompareAndSwapAtomic(volatile uint32_t* at, uint32_t expected, uint32_t value)
{
    if (!__atomic_compare_exchange_n(at, &expected, value, 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST))
        return 0;
    if (value == 1 && fakeKeyPublished)
        fakeKeyPublished(at);
    return 1;
}
