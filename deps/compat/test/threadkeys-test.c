// libwiiucompat's pthread key hooks on the Mac: values per key, delete and reuse, destructors at exit.

#include <coreinit/atomic.h>
#include <coreinit/thread.h>

#include <stdio.h>
#include <stdlib.h>

int __syscall_tls_create(uint32_t* key, void (*destructor)(void*));
int __syscall_tls_set(uint32_t key, const void* value);
void* __syscall_tls_get(uint32_t key);
int __syscall_tls_delete(uint32_t key);

void (*fakeKeyPublished)(volatile uint32_t* at);
void (*fakeKeySnapshot)(uint32_t key);
void* fakeThreadSpecific[16];
OSThreadCleanupCallbackFn fakeThreadCleanup;

static int failures;

#define CHECK(condition, ...)                          \
    do {                                               \
        if (!(condition)) {                            \
            fprintf(stderr, "FAIL %s:%d: ", __FILE__, __LINE__); \
            fprintf(stderr, __VA_ARGS__);              \
            fputc('\n', stderr);                       \
            ++failures;                                \
        }                                              \
    } while (0)

static int oldValue = 1;
static int newValue = 2;
static void* destroyed;
static int destroyedCount;
static uint32_t watchedKey;
static void* readAtPublish;
static int published;

static void destroy(void* value)
{
    destroyed = value;
    ++destroyedCount;
}

static void readWhenPublished(volatile uint32_t* at)
{
    (void)at;
    readAtPublish = __syscall_tls_get(watchedKey);
    published = 1;
}

static void testReuse(void)
{
    uint32_t key = 0;
    CHECK(__syscall_tls_create(&key, destroy) == 0, "create failed");
    CHECK(__syscall_tls_get(key) == NULL, "a new key isn't null");
    CHECK(__syscall_tls_set(key, &oldValue) == 0 && __syscall_tls_get(key) == &oldValue, "set didn't stick");
    CHECK(__syscall_tls_delete(key) == 0, "delete failed");
    CHECK(__syscall_tls_set(key, &oldValue) != 0, "set on a deleted key worked");

    watchedKey = key;
    fakeKeyPublished = readWhenPublished;
    uint32_t again = 99;
    CHECK(__syscall_tls_create(&again, destroy) == 0 && again == key, "the deleted index wasn't reused: %u", again);
    fakeKeyPublished = NULL;
    CHECK(published && readAtPublish == NULL, "the reused key read the old value when it went live");
    CHECK(__syscall_tls_get(key) == NULL, "the reused key reads the old value");

    CHECK(__syscall_tls_set(key, &newValue) == 0, "set on the reused key failed");
    CHECK(fakeThreadCleanup != NULL, "no cleanup callback");
    fakeThreadCleanup((OSThread*)fakeThreadSpecific, NULL);
    CHECK(destroyedCount == 1 && destroyed == &newValue, "exit ran %d destructors, last on %p", destroyedCount, destroyed);
    CHECK(fakeThreadSpecific[OS_THREAD_SPECIFIC_13] == NULL, "the thread's values weren't dropped");
    printf("threadkeys: a reused key reads null from the moment it's live, destructors run at exit\n");
}

static int reusedOnce;
static int newDestructorOnOld;

static void destroyNew(void* value)
{
    if (value == &oldValue)
        ++newDestructorOnOld;
}

// Another thread deletes the key and makes a new one on its index while this one exits.
static void reuseDuringSnapshot(uint32_t key)
{
    if (reusedOnce || key != watchedKey)
        return;
    reusedOnce = 1;
    uint32_t again = 99;
    CHECK(__syscall_tls_delete(key) == 0, "delete during exit failed");
    CHECK(__syscall_tls_create(&again, destroyNew) == 0 && again == key, "the index wasn't reused: %u", again);
}

static void testReuseDuringExit(void)
{
    uint32_t key = 0;
    destroyedCount = 0;
    CHECK(__syscall_tls_create(&key, destroy) == 0, "create failed");
    CHECK(__syscall_tls_set(key, &oldValue) == 0, "set failed");
    watchedKey = key;
    fakeKeySnapshot = reuseDuringSnapshot;
    fakeThreadCleanup((OSThread*)fakeThreadSpecific, NULL);
    fakeKeySnapshot = NULL;
    CHECK(reusedOnce, "the key wasn't reused during exit");
    CHECK(!newDestructorOnOld, "the reused key's destructor ran on the old key's value");
    CHECK(fakeThreadSpecific[OS_THREAD_SPECIFIC_13] == NULL, "the thread's values weren't dropped");
    __syscall_tls_delete(key);
    printf("threadkeys: a key reused while a thread exits never gets the old value\n");
}

int main(void)
{
    testReuse();
    testReuseDuringExit();
    if (failures) {
        fprintf(stderr, "%d failed\n", failures);
        return 1;
    }
    printf("threadkeys-test passed\n");
    return 0;
}
