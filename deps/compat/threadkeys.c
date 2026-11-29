/*
 * pthread keys for wut. devkitPro's pthread_key_create, pthread_setspecific, pthread_getspecific
 * and pthread_key_delete hand off to these four hooks, which wut doesn't provide, so without them
 * every key fails with ENOSYS. WTF finds its Thread through one, and OpenSSL and libxml2 keep
 * per-thread state in them.
 *
 * A thread's values live in an array hung off one of coreinit's per-thread slots. A new key has to
 * read null in every thread, even on the index of a deleted key that still has values around, so
 * each index counts the keys created on it and a value only counts under the count it was set
 * with. When the thread exits, its cleanup callback runs the destructors, then whatever callback
 * was there before, the same way wut chains its own.
 *
 * A key can be deleted and its index reused while another thread exits. Create moves the count on
 * before it stores the new destructor, and cleanup reads the count again after the destructor, so
 * a destructor read from a reuse comes with the reuse's count and the old value is skipped.
 */

#include <errno.h>
#include <stdint.h>
#include <stdlib.h>

#include <coreinit/atomic.h>
#include <coreinit/thread.h>

#define KEY_COUNT 128
#define DESTRUCTOR_ROUNDS 4
// Slots 14 and 15 are wut's; the app gets 0 to 13, and nothing here uses 13.
#define VALUES_SLOT OS_THREAD_SPECIFIC_13

// Runs between cleanup's reads of a key, for the Mac test.
#ifndef KEY_SNAPSHOT_SEAM
#define KEY_SNAPSHOT_SEAM(key)
#endif

typedef void (*Destructor)(void*);

struct ThreadValues {
    void* values[KEY_COUNT];
    uint32_t generation[KEY_COUNT];
    OSThreadCleanupCallbackFn previousCleanup;
};

// 0 free, 2 taken and being set up, 1 live. A key goes live only after its destructor and count are set.
static volatile uint32_t keyUsed[KEY_COUNT];
static volatile uint32_t keyGeneration[KEY_COUNT];
static Destructor keyDestructor[KEY_COUNT];

int __syscall_tls_create(uint32_t* key, void (*destructor)(void*));
int __syscall_tls_set(uint32_t key, const void* value);
void* __syscall_tls_get(uint32_t key);
int __syscall_tls_delete(uint32_t key);

static void* valueOf(const struct ThreadValues* threadValues, uint32_t key)
{
    return threadValues->generation[key] == keyGeneration[key] ? threadValues->values[key] : NULL;
}

static void runDestructors(OSThread* thread, void* stack)
{
    struct ThreadValues* threadValues = (struct ThreadValues*)OSGetThreadSpecific(VALUES_SLOT);
    if (!threadValues)
        return;
    for (int round = 0; round < DESTRUCTOR_ROUNDS; ++round) {
        int ranAny = 0;
        for (uint32_t key = 0; key < KEY_COUNT; ++key) {
            if (__atomic_load_n(&keyUsed[key], __ATOMIC_ACQUIRE) != 1)
                continue;
            uint32_t generation = __atomic_load_n(&keyGeneration[key], __ATOMIC_ACQUIRE);
            void* value = threadValues->values[key];
            if (!value || threadValues->generation[key] != generation)
                continue;
            KEY_SNAPSHOT_SEAM(key);
            Destructor destructor = __atomic_load_n(&keyDestructor[key], __ATOMIC_ACQUIRE);
            if (!destructor || __atomic_load_n(&keyGeneration[key], __ATOMIC_ACQUIRE) != generation)
                continue;
            threadValues->values[key] = NULL;
            destructor(value);
            ranAny = 1;
        }
        if (!ranAny)
            break;
    }
    OSThreadCleanupCallbackFn previousCleanup = threadValues->previousCleanup;
    OSSetThreadSpecific(VALUES_SLOT, NULL);
    free(threadValues);
    if (previousCleanup)
        previousCleanup(thread, stack);
}

static struct ThreadValues* currentValues(int create)
{
    struct ThreadValues* threadValues = (struct ThreadValues*)OSGetThreadSpecific(VALUES_SLOT);
    if (threadValues || !create)
        return threadValues;
    threadValues = (struct ThreadValues*)calloc(1, sizeof(*threadValues));
    if (!threadValues)
        return NULL;
    OSSetThreadSpecific(VALUES_SLOT, threadValues);
    threadValues->previousCleanup = OSSetThreadCleanupCallback(OSGetCurrentThread(), runDestructors);
    return threadValues;
}

int __syscall_tls_create(uint32_t* key, void (*destructor)(void*))
{
    for (uint32_t index = 0; index < KEY_COUNT; ++index) {
        if (OSCompareAndSwapAtomic(&keyUsed[index], 0, 2)) {
            __atomic_store_n(&keyGeneration[index], keyGeneration[index] + 1, __ATOMIC_RELEASE);
            __atomic_store_n(&keyDestructor[index], destructor, __ATOMIC_RELEASE);
            OSCompareAndSwapAtomic(&keyUsed[index], 2, 1);
            *key = index;
            return 0;
        }
    }
    return EAGAIN;
}

int __syscall_tls_set(uint32_t key, const void* value)
{
    if (key >= KEY_COUNT || keyUsed[key] != 1)
        return EINVAL;
    struct ThreadValues* threadValues = currentValues(1);
    if (!threadValues)
        return ENOMEM;
    threadValues->values[key] = (void*)value;
    threadValues->generation[key] = keyGeneration[key];
    return 0;
}

void* __syscall_tls_get(uint32_t key)
{
    if (key >= KEY_COUNT)
        return NULL;
    struct ThreadValues* threadValues = currentValues(0);
    return threadValues ? valueOf(threadValues, key) : NULL;
}

int __syscall_tls_delete(uint32_t key)
{
    if (key >= KEY_COUNT || keyUsed[key] != 1)
        return EINVAL;
    __atomic_store_n(&keyDestructor[key], NULL, __ATOMIC_RELEASE);
    __atomic_store_n(&keyUsed[key], 0, __ATOMIC_RELEASE);
    return 0;
}
