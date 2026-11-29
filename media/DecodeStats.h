// The decoder's own numbers for its log line, every few seconds while it decodes: the units that
// went in by picture type, with the average and worst decode call for each, how long a picture took
// from its unit going in to coming out, in units that went in meanwhile and in seconds, and pictures
// that came out earlier in time than the one before them, which a decoder that reorders never puts
// out. Each unit's time comes back with its picture, which is how the two get matched. The player's
// units left out before they went in count by type too, with no call time.

#pragma once

#include "PictureKind.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>

namespace Media {

class DecodeStats {
public:
    static constexpr double kPeriod = 5;

    // A unit went in at now with the picture kind its first slice gave, and the decode call took
    // call seconds.
    void decoded(const PictureKind& kind, double time, double call, double now)
    {
        if (m_since < 0)
            m_since = now;
        Type& type = typeOf(kind);
        ++type.count;
        type.nonReference += !kind.reference;
        type.total += call;
        type.worst = std::max(type.worst, call);
        Waiting& slot = m_waiting[m_in % kWaiting];
        if (slot.used)
            ++m_neverOut;
        slot = { true, time, now, m_in };
        ++m_in;
    }

    // A unit of this kind was left out of the decoder at now.
    void leftOut(const PictureKind& kind, double now)
    {
        if (m_since < 0)
            m_since = now;
        ++typeOf(kind).leftOut;
    }

    // A picture came out at now.
    void out(double time, double now)
    {
        if (m_haveLast && time < m_lastOut)
            ++m_outOfOrder;
        m_lastOut = time;
        m_haveLast = true;
        for (unsigned back = 1; back <= kWaiting && back <= m_in; ++back) {
            Waiting& slot = m_waiting[(m_in - back) % kWaiting];
            if (!slot.used || std::fabs(slot.time - time) > 1e-6)
                continue;
            slot.used = false;
            unsigned units = m_in - slot.in - 1;
            double seconds = now - slot.at;
            ++m_outs;
            m_unitsTotal += units;
            m_unitsWorst = std::max(m_unitsWorst, units);
            m_secondsTotal += seconds;
            m_secondsWorst = std::max(m_secondsWorst, seconds);
            return;
        }
    }

    // The line for the time since the last one once kPeriod has passed, and the counts start over.
    bool line(double now, std::string& text)
    {
        if (m_since < 0 || now - m_since < kPeriod)
            return false;
        char buffer[400];
        int length = snprintf(buffer, sizeof(buffer), "%.1f s:", now - m_since);
        static const char* const kNames[] = { "I", "P", "B", "other" };
        for (int index = 0; index < 4; ++index) {
            const Type& type = m_types[index];
            if ((!type.count && !type.leftOut) || length >= static_cast<int>(sizeof(buffer)))
                continue;
            length += snprintf(buffer + length, sizeof(buffer) - length, " %s %u at %.1f ms, %.1f worst, %u non-reference",
                kNames[index], type.count, type.count ? type.total / type.count * 1000 : 0.0, type.worst * 1000, type.nonReference);
            if (type.leftOut && length < static_cast<int>(sizeof(buffer)))
                length += snprintf(buffer + length, sizeof(buffer) - length, ", %u left out", type.leftOut);
            if (length < static_cast<int>(sizeof(buffer)))
                length += snprintf(buffer + length, sizeof(buffer) - length, ";");
        }
        if (length < static_cast<int>(sizeof(buffer)))
            snprintf(buffer + length, sizeof(buffer) - length,
                " out %.1f units and %.1f ms after going in on average, %u and %.1f at worst; %u out of order, %u never out",
                m_outs ? static_cast<double>(m_unitsTotal) / m_outs : 0.0, m_outs ? m_secondsTotal / m_outs * 1000 : 0.0,
                m_unitsWorst, m_secondsWorst * 1000, m_outOfOrder, m_neverOut);
        text = buffer;
        startOver(now);
        return true;
    }

    // A new setup: nothing from before counts.
    void reset()
    {
        *this = DecodeStats();
    }

private:
    // Units in the decoder the matching looks back over, more than any decoder holds back.
    static constexpr unsigned kWaiting = 32;

    struct Type {
        unsigned count { 0 };
        unsigned nonReference { 0 };
        unsigned leftOut { 0 };
        double total { 0 };
        double worst { 0 };
    };

    struct Waiting {
        bool used { false };
        double time { 0 };
        double at { 0 };
        unsigned in { 0 };
    };

    Type& typeOf(const PictureKind& kind)
    {
        return m_types[!kind.found ? 3 : kind.type == 'I' ? 0 : kind.type == 'P' ? 1 : kind.type == 'B' ? 2 : 3];
    }

    void startOver(double now)
    {
        for (Type& type : m_types)
            type = Type();
        m_outs = m_unitsTotal = m_unitsWorst = m_outOfOrder = m_neverOut = 0;
        m_secondsTotal = m_secondsWorst = 0;
        m_since = now;
    }

    Type m_types[4];
    Waiting m_waiting[kWaiting];
    unsigned m_in { 0 };
    double m_since { -1 };
    unsigned m_outs { 0 };
    unsigned m_unitsTotal { 0 };
    unsigned m_unitsWorst { 0 };
    double m_secondsTotal { 0 };
    double m_secondsWorst { 0 };
    unsigned m_outOfOrder { 0 };
    unsigned m_neverOut { 0 };
    double m_lastOut { 0 };
    bool m_haveLast { false };
};

} // namespace Media
