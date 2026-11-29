// The resource loads of one page since its main document started, to name what held a slow load:
// the ones still running, the latest to finish and the longest, each by host and path only.
//
// Internal.
#pragma once

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <string>
#include <unordered_map>
#include <vector>

namespace Biscotti {

class LoadWatch {
public:
    static constexpr size_t kKept = 3;
    static constexpr size_t kWhereChars = 120;

    // A new main document, at now in ms.
    void reset(double now)
    {
        m_start = now;
        m_open.clear();
        m_last.clear();
        m_longest.clear();
        m_count = m_failed = 0;
    }

    void started(uint64_t id, const std::string& where, double now)
    {
        if (m_start < 0)
            m_start = now;
        m_open[id] = { where.substr(0, kWhereChars), now, -1, false };
    }

    void finished(uint64_t id, bool failed, double now)
    {
        auto found = m_open.find(id);
        if (found == m_open.end())
            return;
        Load load = found->second;
        m_open.erase(found);
        load.end = now;
        load.failed = failed;
        ++m_count;
        m_failed += failed;
        m_last.push_back(load);
        if (m_last.size() > kKept)
            m_last.pop_front();
        m_longest.push_back(load);
        std::sort(m_longest.begin(), m_longest.end(), [](const Load& a, const Load& b) { return a.end - a.start > b.end - b.start; });
        if (m_longest.size() > kKept)
            m_longest.pop_back();
    }

    // The log lines: the counts, then the loads still running, the longest and the last to finish,
    // with when each started and ended in ms from the document's start.
    std::vector<std::string> report(double now) const
    {
        std::vector<std::string> lines;
        char line[256];
        snprintf(line, sizeof(line), "%u loads finished, %u failed, %u still running after %.0f ms", m_count, m_failed,
            static_cast<unsigned>(m_open.size()), now - m_start);
        lines.push_back(line);
        std::vector<Load> open;
        for (auto& [id, load] : m_open)
            open.push_back(load);
        std::sort(open.begin(), open.end(), [](const Load& a, const Load& b) { return a.start < b.start; });
        if (open.size() > kKept)
            open.resize(kKept);
        for (auto& load : open)
            lines.push_back(describe("running", load, now));
        for (auto& load : m_longest)
            lines.push_back(describe("longest", load, now));
        for (auto& load : m_last)
            lines.push_back(describe("last", load, now));
        return lines;
    }

private:
    struct Load {
        std::string where;
        double start;
        double end;
        bool failed;
    };

    std::string describe(const char* kind, const Load& load, double now) const
    {
        char line[256];
        double end = load.end >= 0 ? load.end : now;
        snprintf(line, sizeof(line), "%s: %.0f ms, %.0f to %.0f%s: %s", kind, end - load.start, load.start - m_start, end - m_start,
            load.failed ? ", failed" : "", load.where.c_str());
        return line;
    }

    double m_start { -1 };
    std::unordered_map<uint64_t, Load> m_open;
    std::deque<Load> m_last;
    std::vector<Load> m_longest;
    unsigned m_count { 0 };
    unsigned m_failed { 0 };
};

} // namespace Biscotti
