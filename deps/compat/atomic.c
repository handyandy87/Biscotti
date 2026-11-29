/*
 * The libatomic entry points GCC calls for atomics wider than 4 bytes on 32-bit PowerPC.
 * devkitPPC ships no libatomic. The 8-byte ones go through coreinit's 64-bit atomics, and
 * anything bigger takes one global spinlock, the way libatomic's fallback does.
 *
 * Only 8-byte and generic sizes live here; GCC inlines 1, 2 and 4 bytes itself.
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include <coreinit/atomic64.h>
#include <coreinit/spinlock.h>

typedef unsigned long long u64;

u64 wiiu_atomic_load_8(const volatile void*, int) __asm__("__atomic_load_8");
void wiiu_atomic_store_8(volatile void*, u64, int) __asm__("__atomic_store_8");
u64 wiiu_atomic_exchange_8(volatile void*, u64, int) __asm__("__atomic_exchange_8");
bool wiiu_atomic_compare_exchange_8(volatile void*, void*, u64, bool, int, int) __asm__("__atomic_compare_exchange_8");
u64 wiiu_atomic_fetch_add_8(volatile void*, u64, int) __asm__("__atomic_fetch_add_8");
u64 wiiu_atomic_fetch_sub_8(volatile void*, u64, int) __asm__("__atomic_fetch_sub_8");
u64 wiiu_atomic_fetch_and_8(volatile void*, u64, int) __asm__("__atomic_fetch_and_8");
u64 wiiu_atomic_fetch_or_8(volatile void*, u64, int) __asm__("__atomic_fetch_or_8");
u64 wiiu_atomic_fetch_xor_8(volatile void*, u64, int) __asm__("__atomic_fetch_xor_8");
u64 wiiu_atomic_add_fetch_8(volatile void*, u64, int) __asm__("__atomic_add_fetch_8");
u64 wiiu_atomic_sub_fetch_8(volatile void*, u64, int) __asm__("__atomic_sub_fetch_8");
u64 wiiu_atomic_and_fetch_8(volatile void*, u64, int) __asm__("__atomic_and_fetch_8");
u64 wiiu_atomic_or_fetch_8(volatile void*, u64, int) __asm__("__atomic_or_fetch_8");
u64 wiiu_atomic_xor_fetch_8(volatile void*, u64, int) __asm__("__atomic_xor_fetch_8");
void wiiu_atomic_load(size_t, const volatile void*, void*, int) __asm__("__atomic_load");
void wiiu_atomic_store(size_t, volatile void*, void*, int) __asm__("__atomic_store");
void wiiu_atomic_exchange(size_t, volatile void*, void*, void*, int) __asm__("__atomic_exchange");
bool wiiu_atomic_compare_exchange(size_t, volatile void*, void*, void*, int, int) __asm__("__atomic_compare_exchange");
bool wiiu_atomic_is_lock_free(size_t, const volatile void*) __asm__("__atomic_is_lock_free");

static volatile uint64_t* word(const volatile void* mem)
{
    return (volatile uint64_t*)(uintptr_t)mem;
}

u64 wiiu_atomic_load_8(const volatile void* mem, int model)
{
    (void)model;
    return OSGetAtomic64(word(mem));
}

void wiiu_atomic_store_8(volatile void* mem, u64 value, int model)
{
    (void)model;
    OSSetAtomic64(word(mem), value);
}

u64 wiiu_atomic_exchange_8(volatile void* mem, u64 value, int model)
{
    (void)model;
    return OSSwapAtomic64(word(mem), value);
}

bool wiiu_atomic_compare_exchange_8(volatile void* mem, void* expected, u64 desired, bool weak, int success, int failure)
{
    (void)weak;
    (void)success;
    (void)failure;
    uint64_t old;
    uint64_t want;
    memcpy(&want, expected, sizeof(want));
    if (OSCompareAndSwapAtomicEx64(word(mem), want, desired, &old))
        return true;
    memcpy(expected, &old, sizeof(old));
    return false;
}

#define WIIU_FETCH_OP(name, op) \
    u64 wiiu_atomic_fetch_##name##_8(volatile void* mem, u64 value, int model) \
    { \
        (void)model; \
        uint64_t old = OSGetAtomic64(word(mem)); \
        while (!OSCompareAndSwapAtomicEx64(word(mem), old, old op value, &old)) { } \
        return old; \
    } \
    u64 wiiu_atomic_##name##_fetch_8(volatile void* mem, u64 value, int model) \
    { \
        return wiiu_atomic_fetch_##name##_8(mem, value, model) op value; \
    }

WIIU_FETCH_OP(add, +)
WIIU_FETCH_OP(sub, -)
WIIU_FETCH_OP(and, &)
WIIU_FETCH_OP(or, |)
WIIU_FETCH_OP(xor, ^)

static OSSpinLock genericLock;

__attribute__((constructor)) static void initGenericLock(void)
{
    OSInitSpinLock(&genericLock);
}

static void lockGeneric(void)
{
    OSUninterruptibleSpinLock_Acquire(&genericLock);
}

static void unlockGeneric(void)
{
    OSUninterruptibleSpinLock_Release(&genericLock);
}

void wiiu_atomic_load(size_t size, const volatile void* mem, void* ret, int model)
{
    (void)model;
    lockGeneric();
    memcpy(ret, (const void*)(uintptr_t)mem, size);
    unlockGeneric();
}

void wiiu_atomic_store(size_t size, volatile void* mem, void* value, int model)
{
    (void)model;
    lockGeneric();
    memcpy((void*)(uintptr_t)mem, value, size);
    unlockGeneric();
}

void wiiu_atomic_exchange(size_t size, volatile void* mem, void* value, void* ret, int model)
{
    (void)model;
    lockGeneric();
    memcpy(ret, (const void*)(uintptr_t)mem, size);
    memcpy((void*)(uintptr_t)mem, value, size);
    unlockGeneric();
}

bool wiiu_atomic_compare_exchange(size_t size, volatile void* mem, void* expected, void* desired, int success, int failure)
{
    (void)success;
    (void)failure;
    bool equal;
    lockGeneric();
    equal = !memcmp((const void*)(uintptr_t)mem, expected, size);
    if (equal)
        memcpy((void*)(uintptr_t)mem, desired, size);
    else
        memcpy(expected, (const void*)(uintptr_t)mem, size);
    unlockGeneric();
    return equal;
}

// Up to 4 bytes GCC uses lwarx and stwcx. itself. Everything here takes coreinit's lock or the
// spinlock above.
bool wiiu_atomic_is_lock_free(size_t size, const volatile void* mem)
{
    (void)mem;
    return size <= 4;
}
