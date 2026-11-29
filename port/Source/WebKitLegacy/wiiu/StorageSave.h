// The HOME release's save of the cookie jar and web storage. Both live on the engine thread, so
// ProcUI's release asks for the save and waits with a bound, and the engine thread runs it at the
// start of its next Biscotti::iterate() and answers. A save still asked for when the bound runs out
// runs whenever the engine thread gets to it. Plain C++ with the clock and the sleep handed in, so
// the Mac can test it.
//
// Provisional.

#pragma once

#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <mutex>
#include <string>

namespace Biscotti {

class StorageSave {
public:
    struct Result {
        // false when no engine thread serves saves, and nothing was asked.
        bool asked { false };
        // The engine thread answered inside the bound.
        bool done { false };
        // What the save says it did, when done.
        std::string what;
    };

    // The engine thread, once its stores are up, and again before they close. A release only asks
    // while one is attached.
    void attach() { m_attached = true; }
    void detach() { m_attached = false; }
    bool attached() const { return m_attached.load(); }

    // Any thread but the engine thread. Asks for a save and waits up to ms for the answer.
    template<typename Now, typename Sleep>
    Result requestWithin(unsigned ms, Now now, Sleep sleepOneMs)
    {
        Result result;
        if (!m_attached.load())
            return result;
        result.asked = true;
        uint64_t asked = ++m_asked;
        uint64_t start = now();
        while (m_answered.load() < asked && m_attached.load() && now() - start < ms)
            sleepOneMs();
        result.done = m_answered.load() >= asked;
        if (result.done) {
            std::lock_guard<std::mutex> locker(m_lock);
            result.what = m_what;
        }
        return result;
    }

    // The engine thread, each iterate. Runs save(), which returns a line for the log, once for every
    // ask since the last; true when it ran.
    template<typename Save>
    bool serve(Save save)
    {
        uint64_t asked = m_asked.load();
        if (asked == m_answered.load())
            return false;
        std::string what = save();
        {
            std::lock_guard<std::mutex> locker(m_lock);
            m_what = std::move(what);
        }
        m_answered = asked;
        return true;
    }

private:
    std::atomic<bool> m_attached { false };
    std::atomic<uint64_t> m_asked { 0 };
    std::atomic<uint64_t> m_answered { 0 };
    std::mutex m_lock;
    std::string m_what;
};

// The process's one, shared by the engine and the app's release.
inline StorageSave& storageSaveRequests()
{
    static StorageSave* shared = new StorageSave;
    return *shared;
}

// BISCOTTI_APP_SAVE_MS's default and the most it can hold a release for.
constexpr unsigned kSaveDefaultMs = 250;
constexpr unsigned kSaveLimitMs = 1000;

// BISCOTTI_APP_SAVE_MS: kSaveDefaultMs when unset, 0 for no save at release, up to kSaveLimitMs.
inline unsigned appSaveMs(const char* value)
{
    if (!value || !*value)
        return kSaveDefaultMs;
    // Anything but digits is a typo, which keeps the default and not 0, which would turn the save off.
    char* end = nullptr;
    unsigned long ms = strtoul(value, &end, 10);
    if (end == value || *end || *value < '0' || *value > '9')
        return kSaveDefaultMs;
    return ms > kSaveLimitMs ? kSaveLimitMs : static_cast<unsigned>(ms);
}

// The release's log line for a request that took tookMs.
inline std::string storageSaveLine(const StorageSave::Result& result, uint64_t tookMs)
{
    std::string took = std::to_string(tookMs) + " ms";
    if (!result.asked)
        return "app: release: no storage save, no engine thread serves it";
    if (result.done)
        return "app: release: storage saved in " + took + ", " + result.what;
    return "app: release: storage save gave up after " + took + ", the engine thread didn't answer; it saves when it gets to it";
}

} // namespace Biscotti
