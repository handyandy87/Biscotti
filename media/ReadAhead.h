// The byte cap on what a player holds ahead of what's playing, beside its cap in seconds. What
// counts is every demuxed unit not yet decoded: its data buffer at its capacity, plus the unit
// itself. A config or SPS beside it is tens of bytes and left out. A segment's body is parsed into
// units as it comes and the buffer it came in is reused, so the units are what stays held.

#pragma once

#include <cstdint>
#include <cstdlib>

namespace Media {

constexpr unsigned kReadAheadMB = 24;
// Seconds between two "read-ahead held" lines.
constexpr double kReadAheadLogGap = 30;

// The cap in bytes: PLAYER_READAHEAD_MB in env.txt, 24 unless set, and 0 for none.
inline uint64_t readAheadBytes(const char* value)
{
    long megabytes = value ? strtol(value, nullptr, 10) : kReadAheadMB;
    if (megabytes <= 0)
        return 0;
    return static_cast<uint64_t>(megabytes) * 1024 * 1024;
}

// Seconds ahead below which the cap holds nothing back. While a player waits to start or to play
// again it needs restartAhead seconds in, so the cap leaves that and a second more alone, or a high
// bitrate or a small cap would keep it waiting for good.
inline double readAheadFloor(double floor, bool waiting, double restartAhead)
{
    return waiting && restartAhead + 1 > floor ? restartAhead + 1 : floor;
}

// The most the units since the last keyframe hold for a resume after HOME: half the cap, or half
// the default cap with none set.
inline uint64_t backlogLimit(uint64_t cap)
{
    return (cap ? cap : static_cast<uint64_t>(kReadAheadMB) * 1024 * 1024) / 2;
}

template<typename Unit>
uint64_t unitBytes(const Unit& unit)
{
    return sizeof(Unit) + unit.data.capacity();
}

template<typename Units>
uint64_t heldBytes(const Units& units)
{
    uint64_t total = 0;
    for (auto& unit : units)
        total += unitBytes(unit);
    return total;
}

}
