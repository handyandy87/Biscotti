// What each WebSocket stream on the curl stream thread has done, as lines for the syslog. A stream
// is the socket under one WebSocket. The stream thread owns them and calls in here as it works:
// the connect, the first data, every send and receive, the close. Every call returns the line to
// print, or an empty string when there's nothing to say.
//
// takeSummary() gives one line per open stream every ten seconds: bytes queued, sent and received,
// how long since data last arrived, the reads and sends that found the socket not ready, the longest
// the engine thread took to pick up a read, the longest gap between two passes of the thread's loop
// and how many passes it made. That tells a stream whose server stayed quiet from one whose data the thread
// never read.
//
// The first twelve sends and reads of each stream get a line of their own with the time since the
// connect, so a login that went out and a reply that came in show up in order. again() counts the
// reads and sends that found the socket not ready, and delivered() times how long the engine
// thread took to pick up a read the stream thread handed it. Those show in the summary and the end.
//
// openCount() can be read from any thread, which is how the HTTP curl thread's line says how many
// streams are open. Plain C++, so the Mac test checks it.

#pragma once

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <map>
#include <mutex>
#include <string>

namespace WebCore {

class CurlStreamStats {
public:
    using Clock = std::chrono::steady_clock;

    // The seconds between summaries. The test shortens it.
    explicit CurlStreamStats(double summarySeconds = 10)
        : m_summarySeconds(summarySeconds)
    {
    }

    unsigned openCount() const { return m_open; }

    std::string connecting(unsigned id, const std::string& host)
    {
        std::lock_guard<std::mutex> locker(m_lock);
        if (m_streams.empty())
            m_lastPass = Clock::time_point();
        if (!m_streams.count(id))
            ++m_open;
        Stream& stream = m_streams[id];
        stream = Stream();
        stream.host = host;
        stream.began = Clock::now();
        char line[200];
        std::snprintf(line, sizeof line, "websocket: stream %u to %s: connecting\n", id, host.c_str());
        return line;
    }

    std::string connected(unsigned id)
    {
        std::lock_guard<std::mutex> locker(m_lock);
        Stream* stream = find(id);
        if (!stream)
            return std::string();
        stream->opened = Clock::now();
        stream->isOpen = true;
        char line[200];
        std::snprintf(line, sizeof line, "websocket: stream %u: connected in %.0f ms\n", id, millis(stream->began, stream->opened));
        return line;
    }

    // The connect or a later transfer failed. The stream is over.
    std::string failed(unsigned id, int code, const std::string& text)
    {
        char why[160];
        std::snprintf(why, sizeof why, "curl error %d, %s", code, text.c_str());
        return finish(id, why);
    }

    // The server closed it, or the page did.
    std::string closed(unsigned id, const char* why) { return finish(id, why); }

    void queued(unsigned id, size_t bytes)
    {
        std::lock_guard<std::mutex> locker(m_lock);
        if (Stream* stream = find(id))
            stream->queuedBytes += bytes;
    }

    std::string sent(unsigned id, size_t bytes)
    {
        std::lock_guard<std::mutex> locker(m_lock);
        Stream* stream = find(id);
        if (!stream)
            return std::string();
        stream->sentBytes += bytes;
        ++stream->sends;
        return event(id, *stream, "sent", bytes);
    }

    // A read or a send that found the socket not ready. A read does after the last of its data.
    void again(unsigned id, bool reading)
    {
        std::lock_guard<std::mutex> locker(m_lock);
        if (Stream* stream = find(id))
            ++(reading ? stream->readWaits : stream->sendWaits);
    }

    // The engine thread, when it takes a read that the stream thread handed it at posted. Says so
    // when that took half a second or more, three times for a stream at most.
    std::string delivered(unsigned id, Clock::time_point posted)
    {
        std::lock_guard<std::mutex> locker(m_lock);
        Stream* stream = find(id);
        if (!stream)
            return std::string();
        double waited = millis(posted, Clock::now());
        stream->slowestDelivery = std::max(stream->slowestDelivery, waited);
        if (waited < 500 || stream->slowDeliveries++ >= 3)
            return std::string();
        char line[200];
        std::snprintf(line, sizeof line, "websocket: stream %u: data waited %.0f ms for the engine thread\n", id, waited);
        return line;
    }

    std::string received(unsigned id, size_t bytes)
    {
        std::lock_guard<std::mutex> locker(m_lock);
        Stream* stream = find(id);
        if (!stream || !bytes)
            return std::string();
        auto now = Clock::now();
        stream->lastData = now;
        stream->receivedBytes += bytes;
        if (stream->reads++)
            return event(id, *stream, "read", bytes);
        ++stream->events;
        char line[200];
        std::snprintf(line, sizeof line, "websocket: stream %u: first data %.0f ms after connecting, %lu B\n", id, millis(stream->opened, now), static_cast<unsigned long>(bytes));
        return line;
    }

    // The stream thread, once for each pass of its loop.
    void pass()
    {
        std::lock_guard<std::mutex> locker(m_lock);
        auto now = Clock::now();
        if (m_lastPass != Clock::time_point() && !m_streams.empty())
            m_longestGap = std::max(m_longestGap, millis(m_lastPass, now));
        m_lastPass = now;
        ++m_passes;
    }

    // The stream thread. One line for each open stream once ten seconds have gone by since the last
    // ones, with the gap counted over those ten seconds, and nothing while none is open.
    std::string takeSummary()
    {
        std::lock_guard<std::mutex> locker(m_lock);
        auto now = Clock::now();
        if (m_streams.empty()) {
            m_summaryAt = Clock::time_point();
            m_longestGap = 0;
            m_passes = 0;
            return std::string();
        }
        if (m_summaryAt == Clock::time_point())
            m_summaryAt = now;
        if (millis(m_summaryAt, now) < m_summarySeconds * 1000)
            return std::string();
        std::string lines;
        for (auto& entry : m_streams) {
            const Stream& stream = entry.second;
            char line[360];
            char heard[40];
            if (stream.reads)
                std::snprintf(heard, sizeof heard, "%.1f s ago", millis(stream.lastData, now) / 1000);
            else
                std::snprintf(heard, sizeof heard, "never");
            std::snprintf(line, sizeof line, "websocket: stream %u %s up %.1f s: %lu B queued, %lu B sent, %lu B in over %u reads, last data %s, %u read waits, %u send waits, engine thread took up to %.0f ms, longest gap between passes %.0f ms, %u passes\n",
                entry.first, stream.host.c_str(), millis(stream.began, now) / 1000, static_cast<unsigned long>(stream.queuedBytes), static_cast<unsigned long>(stream.sentBytes), static_cast<unsigned long>(stream.receivedBytes), stream.reads, heard, stream.readWaits, stream.sendWaits, stream.slowestDelivery, m_longestGap, m_passes);
            lines += line;
        }
        m_summaryAt = now;
        m_longestGap = 0;
        m_passes = 0;
        return lines;
    }

private:
    struct Stream {
        std::string host;
        Clock::time_point began;
        Clock::time_point opened;
        Clock::time_point lastData;
        bool isOpen { false };
        size_t queuedBytes { 0 };
        size_t sentBytes { 0 };
        size_t receivedBytes { 0 };
        unsigned reads { 0 };
        unsigned sends { 0 };
        unsigned events { 0 };
        unsigned readWaits { 0 };
        unsigned sendWaits { 0 };
        unsigned slowDeliveries { 0 };
        double slowestDelivery { 0 };
    };

    static constexpr unsigned maxEvents = 12;

    // A line for one of the first sends and reads, with the time since the connect finished. The
    // one after the last says the rest are only counted.
    std::string event(unsigned id, Stream& stream, const char* what, size_t bytes)
    {
        if (stream.events > maxEvents)
            return std::string();
        char line[200];
        if (stream.events++ == maxEvents) {
            std::snprintf(line, sizeof line, "websocket: stream %u: later sends and reads are only counted\n", id);
            return line;
        }
        std::snprintf(line, sizeof line, "websocket: stream %u: +%.0f ms %s %lu B\n", id, millis(stream.isOpen ? stream.opened : stream.began, Clock::now()), what, static_cast<unsigned long>(bytes));
        return line;
    }

    static double millis(Clock::time_point from, Clock::time_point to)
    {
        return std::chrono::duration<double, std::milli>(to - from).count();
    }

    Stream* find(unsigned id)
    {
        auto it = m_streams.find(id);
        return it == m_streams.end() ? nullptr : &it->second;
    }

    // The first call for a stream says why it ended, and later ones say nothing.
    std::string finish(unsigned id, const char* why)
    {
        std::lock_guard<std::mutex> locker(m_lock);
        auto it = m_streams.find(id);
        if (it == m_streams.end())
            return std::string();
        const Stream& stream = it->second;
        char line[360];
        std::snprintf(line, sizeof line, "websocket: stream %u ended after %.1f s%s: %s, %lu B in over %u reads, %lu B queued, %lu B sent over %u sends, %u read waits, %u send waits, engine thread took up to %.0f ms\n",
            id, millis(stream.began, Clock::now()) / 1000, stream.isOpen ? "" : " without opening", why, static_cast<unsigned long>(stream.receivedBytes), stream.reads, static_cast<unsigned long>(stream.queuedBytes), static_cast<unsigned long>(stream.sentBytes), stream.sends, stream.readWaits, stream.sendWaits, stream.slowestDelivery);
        m_streams.erase(it);
        --m_open;
        return line;
    }

    std::mutex m_lock;
    std::map<unsigned, Stream> m_streams;
    std::atomic<unsigned> m_open { 0 };
    Clock::time_point m_lastPass;
    Clock::time_point m_summaryAt;
    double m_summarySeconds;
    double m_longestGap { 0 };
    unsigned m_passes { 0 };
};

// The one set of counts the stream thread and the curl thread's line share. Never destroyed, so a
// thread that outlives main() can still call in.
inline CurlStreamStats& curlStreamStats()
{
    static CurlStreamStats* stats = new CurlStreamStats;
    return *stats;
}

} // namespace WebCore
