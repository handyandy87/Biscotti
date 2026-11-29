// AX's protection calls, tried again while AX is in a frame. AXUserBegin, AXUserEnd, AXVoiceBegin
// and AXVoiceEnd answer -2 while a frame is being mixed and then take or drop nothing, so an End
// that lands in a frame leaves its section or voice held, and AX doesn't hand a held voice's
// changes to the DSP. A voice set up then stays where it was set, playing at offset 0, and a
// thread whose user section stayed open holds every voice it touches after. A frame is well under a
// millisecond, so a call waits 100 us between tries, kTries at most. Safe from any thread but AX's
// frame callback, which never calls these.
//
// Internal.

#pragma once

#include "Imports.h"

#include <coreinit/debug.h>
#include <sndcore2/voice.h>
#ifdef __WIIU__
#include <coreinit/thread.h>
#include <coreinit/time.h>
#else
#include <chrono>
#include <thread>
#endif

#include <atomic>
#include <cstdint>

namespace Media::Audio::Protect {

// AX's answer while it mixes a frame.
constexpr int32_t kInFrame = -2;
constexpr unsigned kTries = 40;
// Lines logged for calls that needed a second try or never got through, so a bad stretch doesn't
// fill the log.
constexpr unsigned kLogged = 5;

struct Counts {
    std::atomic<unsigned> retried { 0 };
    std::atomic<unsigned> failed { 0 };
};

inline Counts& counts()
{
    static Counts shared;
    return shared;
}

inline void pause()
{
#ifdef __WIIU__
    OSSleepTicks(OSMicrosecondsToTicks(100));
#else
    std::this_thread::sleep_for(std::chrono::microseconds(100));
#endif
}

// call() until it answers something other than kInFrame, and that answer. name goes in the log.
template<typename Call>
int32_t retry(const char* name, Call call)
{
    int32_t result = call();
    unsigned tries = 1;
    while (result == kInFrame && tries < kTries) {
        pause();
        result = call();
        ++tries;
    }
    if (tries == 1)
        return result;
    Counts& total = counts();
    if (result == kInFrame) {
        if (++total.failed <= kLogged)
            OSReport("audio: %s answered -2 (in an AX frame) %u times running, so it's left as it is\n", name, tries);
    } else if (++total.retried <= kLogged)
        OSReport("audio: %s answered -2 (in an AX frame), got through on try %u\n", name, tries);
    return result;
}

inline int32_t userBegin()
{
    return retry("AXUserBegin", [] { return AXUserBegin(); });
}

inline int32_t userEnd()
{
    return retry("AXUserEnd", [] { return AXUserEnd(); });
}

inline int32_t voiceBegin(AXVoice* voice)
{
    return retry("AXVoiceBegin", [voice] { return AXVoiceBegin(voice); });
}

inline int32_t voiceEnd(AXVoice* voice)
{
    return retry("AXVoiceEnd", [voice] { return AXVoiceEnd(voice); });
}

// Closes the user sections an End that never got through left open on this thread, ending them
// till AXUserEnd answers 0 or less, kMostLeftOpen at most. Only with no section of the caller's
// own open, and only when AX says some thread has one. How many it closed.
constexpr unsigned kMostLeftOpen = 8;

inline unsigned closeLeftOpen()
{
    if (!AXUserIsProtected())
        return 0;
    unsigned closed = 0;
    while (closed < kMostLeftOpen) {
        int32_t left = userEnd();
        if (left < 0)
            break;
        ++closed;
        if (!left)
            break;
    }
    return closed;
}

} // namespace Media::Audio::Protect
