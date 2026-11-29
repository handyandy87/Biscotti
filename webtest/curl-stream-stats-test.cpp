// Checks the WebSocket stream counts and the lines they give: the connect, the first data once, the
// end once, the ten second summary, and the open count the curl thread's line reads.
//
//   curl-stream-stats-test
//
// Exits 1 on any failure.

#include "CurlStreamStatsWiiU.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <string>
#include <thread>

using namespace WebCore;

namespace {

unsigned failures = 0;

void check(bool ok, const char* what)
{
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", what);
        ++failures;
    }
}

bool has(const std::string& text, const char* part)
{
    return text.find(part) != std::string::npos;
}

void sleepMs(int ms)
{
    std::this_thread::sleep_for(std::chrono::milliseconds(ms));
}

} // namespace

int main()
{
    {
        CurlStreamStats stats(0);
        check(stats.openCount() == 0, "none open at the start");
        check(stats.takeSummary().empty(), "no summary with none open");
        check(has(stats.connecting(3, "irc-ws.chat.twitch.tv"), "stream 3 to irc-ws.chat.twitch.tv: connecting"), "connecting names the host");
        check(stats.openCount() == 1, "one open after connecting");
        sleepMs(5);
        check(has(stats.connected(3), "stream 3: connected in "), "connected says how long it took");
        stats.queued(3, 400);
        std::string sentLine = stats.sent(3, 400);
        check(has(sentLine, "stream 3: +") && has(sentLine, " ms sent 400 B"), "a send gets a line with the time since the connect");
        check(has(stats.received(3, 0), "first data") == false, "no data line for an empty read");
        std::string first = stats.received(3, 700);
        check(has(first, "stream 3: first data ") && has(first, " ms after connecting, 700 B"), "the first data is said once, with its size");
        std::string second = stats.received(3, 300);
        check(has(second, "stream 3: +") && has(second, " ms read 300 B") && !has(second, "first data"), "later reads get a line, not the first-data one");
        stats.pass();
        sleepMs(30);
        stats.pass();
        std::string summary = stats.takeSummary();
        check(has(summary, "stream 3 irc-ws.chat.twitch.tv up "), "the summary names the stream");
        check(has(summary, "400 B queued, 400 B sent, 1000 B in over 2 reads"), "and its counts");
        double gap = 0;
        size_t at = summary.find("longest gap between passes ");
        if (at != std::string::npos)
            std::sscanf(summary.c_str() + at, "longest gap between passes %lf ms", &gap);
        check(gap >= 25 && gap < 2000, "and the gap between passes");
        std::string end = stats.closed(3, "the server closed it");
        check(has(end, "stream 3 ended after ") && has(end, "the server closed it, 1000 B in over 2 reads, 400 B queued, 400 B sent"), "the end says why and the counts");
        check(!has(end, "without opening"), "an opened stream isn't said to have failed to open");
        check(stats.closed(3, "the page closed it").empty(), "the end is said once");
        check(stats.openCount() == 0, "none open at the end");
        check(stats.takeSummary().empty(), "no summary after the last closes");
    }
    {
        CurlStreamStats stats;
        stats.connecting(1, "example.com");
        std::string end = stats.failed(1, 7, "Couldn't connect");
        check(has(end, "ended after ") && has(end, " without opening: curl error 7, Couldn't connect"), "a failed connect says so");
        check(stats.openCount() == 0, "and isn't open");
        check(stats.received(1, 10).empty() && stats.connected(1).empty(), "calls for an ended stream say nothing");
    }
    {
        // Two streams: one line each, and the ten seconds hold the summary back.
        CurlStreamStats held;
        held.connecting(1, "a.example");
        held.connected(1);
        check(held.takeSummary().empty() && held.takeSummary().empty(), "no summary inside its window");
        CurlStreamStats stats(0);
        stats.connecting(1, "a.example");
        stats.connecting(2, "b.example");
        stats.connected(1);
        stats.connected(2);
        stats.takeSummary();
        std::string both = stats.takeSummary();
        check(has(both, "stream 1 a.example") && has(both, "stream 2 b.example") && has(both, "last data never"), "a line for each stream, and never heard from");
        check(stats.openCount() == 2, "two open");
    }
    {
        // The open count is read from another thread while the stream thread changes it.
        CurlStreamStats stats;
        std::atomic<bool> done { false };
        std::atomic<unsigned> highest { 0 };
        std::thread reader([&] {
            while (!done)
                highest = std::max(highest.load(), stats.openCount());
        });
        for (unsigned id = 1; id <= 200; ++id) {
            stats.connecting(id, "h");
            stats.closed(id, "done");
        }
        done = true;
        reader.join();
        check(stats.openCount() == 0 && highest <= 1, "the count never goes past the one open");
    }
    {
        // Twelve lines for a stream, then one that says the rest are only counted, then none.
        CurlStreamStats stats(0);
        stats.connecting(1, "h");
        stats.connected(1);
        unsigned lines = 0;
        bool marker = false;
        for (unsigned n = 0; n < 40; ++n) {
            std::string line = n % 2 ? stats.received(1, 10) : stats.sent(1, 10);
            if (!line.empty())
                ++lines;
            if (has(line, "later sends and reads are only counted"))
                marker = true;
        }
        check(lines == 13 && marker, "twelve event lines and the marker, then nothing");
        std::string summary = stats.takeSummary();
        check(has(summary, "200 B in over 20 reads"), "the reads past the lines are still counted");
    }
    {
        // Waits are counted, and a slow pickup by the engine thread is said, three times at most.
        CurlStreamStats stats(0);
        stats.connecting(5, "h");
        stats.connected(5);
        stats.again(5, true);
        stats.again(5, true);
        stats.again(5, false);
        check(stats.delivered(5, CurlStreamStats::Clock::now()).empty(), "a quick pickup says nothing");
        unsigned said = 0;
        for (int n = 0; n < 5; ++n) {
            std::string line = stats.delivered(5, CurlStreamStats::Clock::now() - std::chrono::milliseconds(800));
            if (has(line, "stream 5: data waited ") && has(line, " ms for the engine thread"))
                ++said;
        }
        check(said == 3, "a slow pickup is said three times and then left to the summary");
        check(stats.delivered(99, CurlStreamStats::Clock::now()).empty(), "an unknown stream says nothing");
        stats.takeSummary();
        std::string summary = stats.takeSummary();
        check(has(summary, "2 read waits, 1 send waits, engine thread took up to 8"), "the summary has the waits and the slowest pickup");
        std::string end = stats.closed(5, "the page closed it");
        check(has(end, "2 read waits, 1 send waits, engine thread took up to 8"), "so does the end");
    }
    if (failures) {
        std::fprintf(stderr, "%u failed\n", failures);
        return 1;
    }
    std::printf("curl-stream-stats-test: ok\n");
    return 0;
}
