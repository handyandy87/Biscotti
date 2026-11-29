// Whether a call into the hardware decoder has stopped answering. look() is called every pass of
// the player's clock thread with the call running now, if any, and when it began in milliseconds,
// and says Stuck once a call has run for the bound with the app holding the foreground, once per
// call, then Back when that call ends. A release makes calls hang by design and has its own bound,
// so no foreground resets the watch. A bound of 0 never says Stuck. Plain numbers, so the Mac
// checks it.

#pragma once

#include <algorithm>
#include <cstdint>
#include <cstdlib>

namespace Media {

class DecoderWatch {
public:
    // The release's own wait, which no working call has come near.
    static constexpr double kBound = 2;

    enum class Act { Wait, Stuck, Back };

    // PLAYER_DECODE_WAIT=<seconds>, 0 for no limit.
    static double boundFromEnvironment()
    {
        const char* value = getenv("PLAYER_DECODE_WAIT");
        return value ? std::max(0.0, atof(value)) : kBound;
    }

    // started is the call's start on the same clock as now. A call that began over again since the
    // last pass is a new one.
    Act look(bool inCall, bool foreground, uint32_t started, uint32_t now, double bound)
    {
        if (!inCall || !foreground) {
            bool back = m_said && inCall == false;
            m_said = false;
            return back ? Act::Back : Act::Wait;
        }
        if (m_said) {
            if (started == m_started)
                return Act::Wait;
            m_said = false;
            return Act::Back;
        }
        if (bound <= 0 || static_cast<uint32_t>(now - started) < static_cast<uint32_t>(bound * 1000))
            return Act::Wait;
        m_said = true;
        m_started = started;
        return Act::Stuck;
    }

    // When the call last said to be stuck began, for the Back line.
    uint32_t started() const { return m_started; }

private:
    bool m_said { false };
    uint32_t m_started { 0 };
};

} // namespace Media
