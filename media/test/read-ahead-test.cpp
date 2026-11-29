// Mac and Linux checks for the byte cap on HlsStream's read-ahead, with no network and no FFmpeg. A
// made-up 40 Mbit/s VOD of 2 s segments (10 MB each) plays through a client that holds its units the
// way the players do and counts them with ReadAhead.h. Its clock runs four times real time and only
// moves while something is held ahead of it.
//   read-ahead-test

#include "Fetcher.h"
#include "HlsStream.h"
#include "ReadAhead.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <deque>
#include <mutex>
#include <string>
#include <thread>

using namespace Media;

namespace {

int failures = 0;

void check(bool ok, const std::string& what)
{
    printf("%s %s\n", ok ? "  ok  " : "  FAIL", what.c_str());
    if (!ok)
        ++failures;
}

const std::string kHost = "https://cdn.example";
constexpr double kSegment = 2;
constexpr int kSegments = 20;
constexpr double kSpeed = 4;
constexpr double kMB = 1024 * 1024;

class Server final : public Fetcher {
public:
    explicit Server(size_t segmentBytes)
        : m_segmentBytes(segmentBytes)
    {
    }

    Response get(const std::string& url, const std::atomic<bool>&) override
    {
        Response response;
        response.status = 200;
        if (url.find(".m3u8") != std::string::npos) {
            std::string body = "#EXTM3U\n#EXT-X-VERSION:3\n#EXT-X-TARGETDURATION:2\n#EXT-X-PLAYLIST-TYPE:VOD\n";
            for (int index = 0; index < kSegments; ++index)
                body += "#EXTINF:2.0,\nseg" + std::to_string(index) + ".ts\n";
            body += "#EXT-X-ENDLIST\n";
            response.body.assign(body.begin(), body.end());
        } else
            response.body.assign(m_segmentBytes, 0x47);
        return response;
    }

private:
    size_t m_segmentBytes;
};

struct Unit {
    double end { 0 };
    std::vector<uint8_t> data;
};

// Splits each segment into ten units, holds them until the clock passes their end, and plays only
// while it holds something ahead.
class Player final : public HlsStream::Client {
public:
    std::mutex lock;
    std::deque<Unit> units;
    double clock { 0 };
    double demuxedEnd { -1 };
    unsigned seekNumber { 0 };
    bool seekLanded { true };
    double seekStart { -1 };
    uint64_t mostHeld { 0 };
    double stalled { 0 };
    int chunks { 0 };
    bool done { false };
    std::string failure;

    void variants(const std::vector<Hls::Variant>&) override { }
    void playlist(bool, double) override { }
    bool chunk(const HlsStream::Chunk& chunk) override
    {
        std::lock_guard<std::mutex> locker(lock);
        if (chunk.seek != seekNumber || chunk.init)
            return true;
        if (!seekLanded) {
            seekLanded = true;
            seekStart = chunk.start;
            clock = chunk.start;
            units.clear();
        }
        ++chunks;
        size_t piece = chunk.size / 10;
        for (int index = 0; index < 10; ++index) {
            Unit unit;
            unit.end = chunk.start + kSegment * (index + 1) / 10;
            unit.data.assign(chunk.data + index * piece, chunk.data + (index + 1) * piece);
            units.push_back(std::move(unit));
        }
        demuxedEnd = chunk.start + kSegment;
        mostHeld = std::max(mostHeld, heldBytes(units));
        return true;
    }
    double ahead() override
    {
        std::lock_guard<std::mutex> locker(lock);
        return demuxedEnd < 0 ? 0 : demuxedEnd - clock;
    }
    uint64_t aheadBytes() override
    {
        std::lock_guard<std::mutex> locker(lock);
        return heldBytes(units);
    }
    void failed(int, const std::string&, const std::string&, const std::string& message) override
    {
        std::lock_guard<std::mutex> locker(lock);
        failure = message;
    }
    void ended() override
    {
        std::lock_guard<std::mutex> locker(lock);
        done = true;
    }

    // One tick of step real seconds. A tick with nothing ahead after the first chunk counts as a
    // stall unless the stream has ended or a seek hasn't landed.
    void tick(double step)
    {
        std::lock_guard<std::mutex> locker(lock);
        if (demuxedEnd < 0 || !seekLanded)
            return;
        double ahead = demuxedEnd - clock;
        if (ahead <= 0) {
            if (!done)
                stalled += step;
            return;
        }
        clock += std::min(ahead, step * kSpeed);
        while (!units.empty() && units.front().end <= clock)
            units.pop_front();
    }
    void seekTo(HlsStream& stream, double time)
    {
        // The lock stays held across seek(), so a chunk of the new seek waits for its number.
        std::lock_guard<std::mutex> locker(lock);
        unsigned number = stream.seek(time);
        seekNumber = number;
        seekLanded = false;
        done = false;
        // A seek empties what's held, the way the players do. Left full, it keeps the stream waiting
        // on a clock that doesn't move until the first chunk after the seek lands.
        units.clear();
        demuxedEnd = -1;
    }
    double played()
    {
        std::lock_guard<std::mutex> locker(lock);
        return clock;
    }
    bool finished()
    {
        std::lock_guard<std::mutex> locker(lock);
        return !failure.empty() || (done && units.empty());
    }
};

struct Run {
    uint64_t mostHeld;
    double stalled;
    int chunks;
    bool finished;
    double seekStart;
};

// Plays the VOD with cap bytes, seeking to seekTo once four seconds have played when it's positive.
Run play(size_t segmentBytes, uint64_t cap, double seekTo = -1)
{
    Server server(segmentBytes);
    Player player;
    HlsStream stream(server, player, 10, 1080);
    stream.setMaxAheadBytes(cap);
    stream.start(kHost + "/vod.m3u8", 0, 0);
    // The clock goes by real time between ticks, since a busy machine sleeps longer than asked.
    auto began = std::chrono::steady_clock::now();
    auto last = began;
    bool sought = seekTo < 0;
    while (!player.finished()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        auto time = std::chrono::steady_clock::now();
        player.tick(std::chrono::duration<double>(time - last).count());
        last = time;
        double elapsed = std::chrono::duration<double>(time - began).count();
        if (elapsed > 120)
            break;
        if (!sought && player.played() >= 4) {
            sought = true;
            player.seekTo(stream, seekTo);
        }
    }
    stream.stop();
    bool finished = player.finished();
    std::lock_guard<std::mutex> locker(player.lock);
    if (!player.failure.empty())
        printf("  stream failed: %s\n", player.failure.c_str());
    return { player.mostHeld, player.stalled, player.chunks, finished, player.seekStart };
}

void parse()
{
    check(readAheadBytes(nullptr) == 24 * kMB, "unset: 24 MB");
    check(readAheadBytes("0") == 0, "0: no cap");
    check(readAheadBytes("-5") == 0, "negative: no cap");
    check(readAheadBytes("8") == 8 * kMB, "8: 8 MB");
    check(readAheadFloor(3, false, 8) == 3, "playing: the floor stays at 3 s");
    check(readAheadFloor(3, true, 8) == 9, "waiting on 8 s ahead: the cap leaves 9 s alone");
    check(readAheadFloor(3, true, 1) == 3, "waiting on 1 s ahead: the floor stays at 3 s");
    check(backlogLimit(24 * kMB) == 12 * kMB && backlogLimit(0) == 12 * kMB, "the backlog holds half the cap, or half 24 MB");
}

void capped()
{
    size_t segment = 10 * 1024 * 1024;
    uint64_t cap = 24 * 1024 * 1024;
    Run run = play(segment, cap);
    printf("  40 Mbit/s, cap 24 MB: held at most %.1f MB, stalled %.2f s, %d chunks\n", run.mostHeld / kMB, run.stalled,
        run.chunks);
    check(run.finished && run.chunks == kSegments, "plays every segment to the end");
    check(run.mostHeld <= cap + segment + 64 * 1024, "held stays under the cap plus one segment");
    check(run.stalled == 0, "never runs dry");
}

void uncapped()
{
    size_t segment = 10 * 1024 * 1024;
    Run run = play(segment, 0);
    printf("  40 Mbit/s, no cap: held at most %.1f MB\n", run.mostHeld / kMB);
    check(run.finished, "plays to the end");
    check(run.mostHeld > 40 * kMB, "with no cap 10 s ahead holds about 50 MB");
}

void bigSegment()
{
    size_t segment = 10 * 1024 * 1024;
    uint64_t cap = 4 * 1024 * 1024;
    Run run = play(segment, cap);
    printf("  10 MB segments, cap 4 MB: held at most %.1f MB, stalled %.2f s\n", run.mostHeld / kMB, run.stalled);
    check(run.finished && run.chunks == kSegments, "a segment bigger than the cap still plays");
    double floor = HlsStream::kBytesFloor * segment / kSegment;
    check(run.mostHeld <= floor + segment + 64 * 1024, "holds no more than the floor's seconds plus one segment");
    check(run.stalled == 0, "never runs dry");
}

void seek()
{
    size_t segment = 10 * 1024 * 1024;
    uint64_t cap = 24 * 1024 * 1024;
    Run run = play(segment, cap, 30);
    printf("  seek to 30 s under the cap: landed at %.1f s, held at most %.1f MB, stalled %.2f s\n", run.seekStart,
        run.mostHeld / kMB, run.stalled);
    check(run.seekStart >= 29 && run.seekStart <= 30, "the seek lands on the segment holding 30 s");
    check(run.finished, "plays to the end after the seek");
    check(run.mostHeld <= cap + segment + 64 * 1024, "held stays under the cap plus one segment");
    check(run.stalled == 0, "never runs dry after the seek");
}

}

int main()
{
    printf("readAheadBytes\n");
    parse();
    printf("cap\n");
    capped();
    printf("no cap\n");
    uncapped();
    printf("segment bigger than the cap\n");
    bigSegment();
    printf("seek\n");
    seek();
    if (failures) {
        printf("%d failed\n", failures);
        return 1;
    }
    printf("all passed\n");
    return 0;
}
