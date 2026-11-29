// How a media request that nothing answered or the server failed gets tried again, and the network
// link check that follows its last try.
//
// The waits climb 0.5, 2 and 5 s while the player holds at least that much media that hasn't
// played, so a Wi-Fi drop shorter than what's buffered passes without a stall. With less buffered
// the wait stays at 0.5 s and the caller's count of tries holds, as at the start of a stream.

#pragma once

#include <cstdio>
#include <functional>
#include <string>
#include <utility>

namespace Media {

constexpr double kRetryWaits[] = { 0.5, 2, 5 };

// Seconds to wait before the next try after failed tries in a row, or a negative when none is
// left. tries is the most there are with nothing buffered, ahead the seconds buffered now.
inline double retryWait(int failed, int tries, double ahead)
{
    constexpr int steps = sizeof(kRetryWaits) / sizeof(kRetryWaits[0]);
    if (failed >= 1 && failed <= steps && ahead >= kRetryWaits[failed - 1])
        return kRetryWaits[failed - 1];
    if (failed < tries)
        return kRetryWaits[0];
    return -1;
}

// What the link check found: up all along, down and up again after a connect, or still down.
enum class Link { Up, Back, Down };
using LinkCheck = std::function<Link()>;

inline LinkCheck& linkCheckSlot()
{
    static LinkCheck check;
    return check;
}

// The engine sets it on the console before any stream starts. It may block while the console
// connects.
inline void setLinkCheck(LinkCheck check)
{
    linkCheckSlot() = std::move(check);
}

// Up with no check set, as on the Mac.
inline Link checkLink()
{
    auto& check = linkCheckSlot();
    return check ? check() : Link::Up;
}

// The log's line for a retry of what, a segment, a playlist or the like: "segment try 3 in 2.0 s,
// 8.3 s buffered", or "segment once more, the network link came back".
inline std::string retryNote(const char* what, int failed, double wait, double ahead, bool linkBack)
{
    char line[96];
    if (linkBack)
        snprintf(line, sizeof(line), "%s once more, the network link came back", what);
    else
        snprintf(line, sizeof(line), "%s try %d in %.1f s, %.1f s buffered", what, failed + 1, wait, ahead);
    return line;
}

} // namespace Media
