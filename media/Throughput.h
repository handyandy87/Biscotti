// How fast a connection brings segments in, for picking a variant it can carry. Each segment's
// rate after its first byte goes into two moving averages, weighted by the seconds of media it
// held: a quick one with a half-life of one 2 s segment and a slow one of five. The estimate is
// the lower of the two, so it drops within a segment or two of the connection slowing down and
// takes a few to climb back. A segment that took longer to come than it lasts brings the quick
// one straight down to its own rate, since the connection isn't keeping up right then. The wait
// for a first byte gets an average of its own, since it adds the same to every fetch, big or small.

#pragma once

#include "Fetcher.h"

#include <algorithm>
#include <cmath>

namespace Media {

class Throughput {
public:
    // A segment holding seconds of media came in.
    void add(const Response& response, double seconds)
    {
        if (response.body.empty() || seconds <= 0 || response.total <= 0)
            return;
        // A body that comes all at once would otherwise count as next to no time.
        double transfer = std::max(response.total - response.firstByte, kShortestTransfer);
        double rate = response.body.size() * 8 / transfer;
        // A new connection's first byte waits for its handshakes too, which later fetches skip.
        double handshakes = response.newConnection ? std::max(response.connect, response.tls) : 0;
        double wait = std::max(response.firstByte - handshakes, 0.0);
        if (!m_known) {
            m_quick = m_slow = rate;
            m_wait = wait;
            m_known = true;
        } else {
            m_quick = mix(m_quick, rate, seconds, kQuickHalfLife);
            m_slow = mix(m_slow, rate, seconds, kSlowHalfLife);
            m_wait = mix(m_wait, wait, seconds, kQuickHalfLife);
        }
        if (response.total - handshakes > seconds)
            m_quick = std::min(m_quick, rate);
        m_seconds = seconds;
    }

    bool known() const { return m_known; }
    // Bits a second, 0 before any segment came.
    double estimate() const { return std::min(m_quick, m_slow); }
    // The wait for a first byte, in seconds.
    double wait() const { return m_wait; }

    // Whether a variant of bandwidth bits a second would bring each segment in, first byte and
    // all, within share of the segment's length, going by the last segment's length.
    bool carries(double bandwidth, double share) const
    {
        if (!m_known || estimate() <= 0)
            return false;
        return m_wait + bandwidth * m_seconds / estimate() <= share * m_seconds;
    }

private:
    static constexpr double kShortestTransfer = 0.05;
    static constexpr double kQuickHalfLife = 2;
    static constexpr double kSlowHalfLife = 10;

    // An average of old and a new sample, which counts for weight seconds of media.
    static double mix(double old, double sample, double weight, double halfLife)
    {
        double keep = std::pow(0.5, weight / halfLife);
        return sample * (1 - keep) + old * keep;
    }

    bool m_known { false };
    double m_quick { 0 };
    double m_slow { 0 };
    double m_wait { 0 };
    // The last segment's length.
    double m_seconds { 2 };
};

} // namespace Media
