// What a player's decoding thread is doing, one word set with the time it changed, for the line a
// release that gave up writes from ProcUI's thread. Only plain loads and stores, so reading it never
// waits on the decoding thread. A reader can catch a word and a time from two different sets, which
// a log line can live with.

#pragma once

#include <coreinit/time.h>

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <string>

namespace Media {

class DecodePhase {
public:
    enum What {
        Starting,
        Working,
        WaitingForUnit,
        WaitingForTexture,
        WaitingForForeground,
        WaitingForClock,
        WaitingForLease,
        SettingUp,
        Decoding,
        Flushing,
        Closing,
        GivingBack,
        Stopped,
    };

    // The time only moves when the word does, so a wait that loops keeps the time it started.
    void set(What what)
    {
        if (m_word.what.load(std::memory_order_relaxed) == what)
            return;
        m_word.since.store(milliseconds(), std::memory_order_relaxed);
        m_word.what.store(what, std::memory_order_relaxed);
    }

    What what() const { return static_cast<What>(m_word.what.load(std::memory_order_relaxed)); }

    // "waiting for a texture for 1203 ms".
    std::string describe() const
    {
        int what = m_word.what.load(std::memory_order_relaxed);
        uint32_t since = m_word.since.load(std::memory_order_relaxed);
        char text[64];
        snprintf(text, sizeof(text), "%s for %u ms", name(what), static_cast<unsigned>(milliseconds() - since));
        return text;
    }

    static const char* name(int what)
    {
        switch (what) {
        case Starting:
            return "starting";
        case Working:
            return "working";
        case WaitingForUnit:
            return "waiting for a unit";
        case WaitingForTexture:
            return "waiting for a texture";
        case WaitingForForeground:
            return "waiting for the foreground";
        case WaitingForClock:
            return "waiting for the clock";
        case WaitingForLease:
            return "waiting for the lease";
        case SettingUp:
            return "setting up";
        case Decoding:
            return "decoding";
        case Flushing:
            return "flushing";
        case Closing:
            return "closing";
        case GivingBack:
            return "giving the lease back";
        case Stopped:
            return "stopped";
        default:
            return "?";
        }
    }

    // The system clock in milliseconds, which wraps after 49 days, far past any phase.
    static uint32_t milliseconds() { return static_cast<uint32_t>(OSTicksToMicroseconds(OSGetSystemTime()) / 1000); }

private:
    struct Word {
        std::atomic<int> what { Starting };
        std::atomic<uint32_t> since { 0 };
    };
    Word m_word;
};

} // namespace Media
