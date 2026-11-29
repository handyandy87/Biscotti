/*
 * access.c on the Mac, with a counting stand-in for access(). Replays the font file checks cairo
 * makes on a page that keeps falling back to other fonts, and counts how many reach the card with
 * every check going to access() and with wiiu_access_kept.
 */

#include "wiiucompat.h"

#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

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

// The card, as far as the checks go: the console's four fonts are there, nothing else is.
static const char* const fonts[] = {
    "fs:/vol/external01/wiiu/biscottiweb/data/fonts/CafeStd.ttf",
    "fs:/vol/external01/wiiu/biscottiweb/data/fonts/CafeCn.ttf",
    "fs:/vol/external01/wiiu/biscottiweb/data/fonts/CafeKr.ttf",
    "fs:/vol/external01/wiiu/biscottiweb/data/fonts/CafeTw.ttf",
};
static const char* const missing = "fs:/vol/external01/wiiu/biscottiweb/data/fonts/gone.ttf";

static pthread_mutex_t countLock = PTHREAD_MUTEX_INITIALIZER;
static unsigned cardChecks;

static int onTheCard(const char* path, int mode)
{
    (void)mode;
    pthread_mutex_lock(&countLock);
    ++cardChecks;
    pthread_mutex_unlock(&countLock);
    for (size_t i = 0; i < sizeof(fonts) / sizeof(fonts[0]); ++i) {
        if (!strcmp(path, fonts[i]))
            return 0;
    }
    errno = ENOENT;
    return -1;
}

static int cardError(const char* path, int mode)
{
    (void)path;
    (void)mode;
    errno = EIO;
    return -1;
}

// A page's face lookups: mostly the standard font, with runs of Chinese and Korean characters that
// fall back to the others, and the odd pattern naming a file that isn't there.
static const char* lookup(unsigned i)
{
    if (i % 97 == 0)
        return missing;
    if (i % 7 == 0)
        return fonts[1 + (i / 7) % 3];
    return fonts[0];
}

#define LOOKUPS 5000

static unsigned replay(int (*check)(const char*, int))
{
    unsigned before = cardChecks;
    for (unsigned i = 0; i < LOOKUPS; ++i) {
        const char* path = lookup(i);
        int expected = path == missing ? -1 : 0;
        errno = 0;
        int result = check(path, R_OK);
        CHECK(result == expected, "%s gave %d", path, result);
        CHECK(result == 0 || errno == ENOENT, "%s gave errno %d", path, errno);
    }
    return cardChecks - before;
}

static void* replayOnThread(void* unused)
{
    (void)unused;
    replay(wiiu_access_kept);
    return NULL;
}

int main(void)
{
    wiiu_access_hook(onTheCard);

    unsigned direct = replay(onTheCard);
    CHECK(direct == LOOKUPS, "direct checks counted %u", direct);

    // The engine puts the standard font in at startup, having just written or found it.
    wiiu_access_keep(fonts[0], R_OK, 0);
    unsigned kept = replay(wiiu_access_kept);
    // The three other fonts and the missing file, once each.
    CHECK(kept == 4, "kept checks went to the card %u times", kept);

    // Four threads at once, the way the engine and paint workers make faces: nothing new reaches the
    // card.
    pthread_t threads[4];
    for (int i = 0; i < 4; ++i)
        pthread_create(&threads[i], NULL, replayOnThread, NULL);
    for (int i = 0; i < 4; ++i)
        pthread_join(threads[i], NULL);
    CHECK(cardChecks == LOOKUPS + 4, "threads sent %u more checks to the card", cardChecks - LOOKUPS - 4);

    // Another mode is another answer.
    CHECK(wiiu_access_kept(fonts[0], W_OK) == 0 && cardChecks == LOOKUPS + 5, "a new mode didn't go to the card");

    uint32_t asked = 0, checked = 0;
    wiiu_access_counts(&asked, &checked);
    CHECK(asked == 5 * LOOKUPS + 1 && checked == 5, "counts say %u asked, %u checked", (unsigned)asked, (unsigned)checked);

    // A card error on the first check isn't kept: the next check goes to the card and gets the font.
    wiiu_access_hook(cardError);
    CHECK(wiiu_access_kept(fonts[1], W_OK) == -1 && errno == EIO, "the card error didn't come back as EIO");
    wiiu_access_hook(onTheCard);
    unsigned before = cardChecks;
    CHECK(wiiu_access_kept(fonts[1], W_OK) == 0, "a card error was kept");
    CHECK(wiiu_access_kept(fonts[1], W_OK) == 0 && cardChecks == before + 1, "the answer after a card error wasn't kept");

    printf("font file checks for %u face lookups: %u to the card each time, %u with answers kept\n", LOOKUPS, direct, kept);
    if (failures) {
        fprintf(stderr, "%d failures\n", failures);
        return 1;
    }
    printf("access-test passed\n");
    return 0;
}
