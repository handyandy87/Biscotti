// What an app with one fixed page does when its page runs out of memory. mark() is the handler for
// Biscotti::setMemoryExhaustedHandler, which the engine calls from Biscotti::iterate on the engine
// thread once the memory guard stopped the page's script (or a hard release left the app over its
// limit). The app's loop asks take() after iterate and, when it says so, puts its error page up,
// where A loads the start page again, so the viewer has a way back instead of a page that stopped
// working. Both run on the engine thread.
//
// Provisional.

#pragma once

#include "wiiucompat.h"

#include <atomic>

namespace Present::OutOfMemory {

inline std::atomic<unsigned> marks { 0 };
inline unsigned taken = 0;

// The text for the app's error page.
inline const char* const kText = "The page ran out of memory, so it was stopped.";

inline void mark()
{
    marks.store(marks.load() + 1);
}

// True once after each mark(), with a line in log.txt: "memory: the page ran out (N this run), its
// script was stopped; malloc in use X KiB of Y KiB; the error page is up, A loads the start page
// again". The engine's own memory lines come before it.
inline bool take(const char* wayBack = "the error page is up, A loads the start page again")
{
    unsigned now = marks.load();
    if (now == taken)
        return false;
    taken = now;
    wiiu_diag_line(WIIU_LOG_ERROR, "memory: the page ran out (%u this run), its script was stopped; malloc in use %u KiB of %u KiB; %s", now,
        static_cast<unsigned>(wiiu_malloc_in_use() / 1024), static_cast<unsigned>(wiiu_malloc_arena() / 1024), wayBack);
    return true;
}

}
