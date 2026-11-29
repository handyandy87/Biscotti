// Bookkeeping for WEBKIT_SCRIPT_TIMING: one line per script evaluation and a running total every
// 10 s. Times come in as milliseconds on any steady clock, so the Mac can test it. An evaluation
// can start another (document.write running an inline script), so open ones sit on a stack and the
// outer one's numbers include the inner one. One thread only.

#pragma once

#include <cstdio>
#include <string>
#include <vector>

namespace Biscotti {

class ScriptTimer {
public:
    static constexpr double kWindowMs = 10000;

    // Opens an evaluation.
    void begin(const char* kind, std::string url, unsigned bytes, double now)
    {
        if (m_windowStart < 0)
            m_windowStart = now;
        m_open.push_back({ kind, std::move(url), bytes, now, -1 });
    }

    // The evaluation on top has its bytecode, so what's left is running it. Does nothing when one
    // never gets that far: JSON fast path, syntax error.
    void parsed(double now)
    {
        if (!m_open.empty() && m_open.back().parsedAt < 0)
            m_open.back().parsedAt = now;
    }

    // Closes the evaluation on top and returns its line.
    std::string end(double now)
    {
        if (m_open.empty())
            return { };
        Open o = std::move(m_open.back());
        m_open.pop_back();
        double total = now - o.start;
        ++m_count;
        m_bytes += o.bytes;
        m_totalMs += total;
        char buffer[64];
        if (o.parsedAt >= 0) {
            m_parseMs += o.parsedAt - o.start;
            snprintf(buffer, sizeof(buffer), "parsed at %.1f ms", o.parsedAt - o.start);
        } else
            snprintf(buffer, sizeof(buffer), "no parse");
        char line[160];
        snprintf(line, sizeof(line), "%s %u B, %s, done at %.1f ms, ", o.kind, o.bytes, buffer, total);
        return std::string("script: ") + line + o.url + "\n";
    }

    // The total line once 10 s have passed since the last one, else empty. The window restarts
    // when it prints.
    std::string takeTotal(double now)
    {
        if (m_windowStart < 0 || now - m_windowStart < kWindowMs)
            return { };
        char line[200];
        snprintf(line, sizeof(line), "scripts: %u in %.0f s, %llu B, parse %.0f ms, whole %.0f ms\n", m_count,
            (now - m_windowStart) / 1000, static_cast<unsigned long long>(m_bytes), m_parseMs, m_totalMs);
        m_windowStart = now;
        m_count = 0;
        m_bytes = 0;
        m_parseMs = 0;
        m_totalMs = 0;
        return line;
    }

    size_t depth() const { return m_open.size(); }

private:
    struct Open {
        const char* kind;
        std::string url;
        unsigned bytes;
        double start;
        double parsedAt;
    };
    std::vector<Open> m_open;
    double m_windowStart { -1 };
    unsigned m_count { 0 };
    unsigned long long m_bytes { 0 };
    double m_parseMs { 0 };
    double m_totalMs { 0 };
};

} // namespace Biscotti
