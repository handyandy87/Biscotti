// Plays a real MPEG-TS clip through FfmpegBackend on the Mac, with the fake decoder taking the
// console's time over each picture by its type, and a screen asking for a picture at 60 Hz. Says
// for each vsync which picture is up, by its time, and from that the cadence, pictures that went
// up out of time order, how far each new picture was behind the audio clock, and jumps:
//
//   cadence-test [options] <clip.ts> <seconds of media in it>
//
//   --decode I,P,B      milliseconds the decoder takes over a keyframe, a P and a B picture (2,2,2)
//   --reorder N         pictures the decoder holds back to reorder, 0 for none (2)
//   --software          decode with FakeCodec through the software picture path instead
//   --play S            seconds to play from the start (8)
//   --seek T            after 2 s of playing, seek to T and play on from there instead
//   --trace A,B         print every vsync between A and B seconds of playing
//   --rate R            play at playbackRate R
//   --no-pixel-cap      no cap from the video's size, so only the decoder's keeping up caps the rate
//   --expect K=V,...    fail unless: lag=<average ms>, worst=<ms>, order=<max out of order>,
//                       jumps=<max jumps>, skips=<max pictures never shown>, seek=<ms to a picture>,
//                       bdrops=<least B pictures left out to catch up>, rate=<the rate playing at
//                       the end>, speed=<the clock's speed over the last second, within 10%>
//
// The clip is served as a one-segment VOD playlist. Nothing is decoded: the fake decoder sleeps
// and hands back each unit's time with its texture, or FakeCodec sleeps and draws the time into
// the picture. Playing runs in real time, and the clock is
// the fake AX's. Exits 1 when an expectation fails.

#include "FakeDecoder.h"
#include "FakeVideo.h"
#include "FfmpegBackend.h"
#include "H264.h"
#include "TsDemuxer.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace {

using Clock = std::chrono::steady_clock;
using State = Biscotti::Player::State;

constexpr double kVsync = 1.0 / 60;
const char kPlaylistUrl[] = "http://clip.test/clip.m3u8";
const char kSegmentUrl[] = "http://clip.test/0.ts";

std::vector<uint8_t> readFile(const std::string& path)
{
    std::ifstream file(path, std::ios::binary);
    return std::vector<uint8_t>(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
}

class ClipFetcher final : public Media::Fetcher {
public:
    ClipFetcher(std::vector<uint8_t> clip, double seconds)
        : m_clip(std::move(clip))
    {
        char playlist[256];
        snprintf(playlist, sizeof(playlist),
            "#EXTM3U\n#EXT-X-VERSION:3\n#EXT-X-TARGETDURATION:%d\n#EXT-X-PLAYLIST-TYPE:VOD\n#EXT-X-MEDIA-SEQUENCE:0\n"
            "#EXTINF:%.3f,\n0.ts\n#EXT-X-ENDLIST\n",
            static_cast<int>(std::ceil(seconds)), seconds);
        m_playlist = playlist;
    }

    Media::Response get(const std::string& url, const std::atomic<bool>&) override
    {
        Media::Response response;
        response.status = 200;
        if (url == kPlaylistUrl)
            response.body.assign(m_playlist.begin(), m_playlist.end());
        else if (url == kSegmentUrl)
            response.body = m_clip;
        else
            response.status = 404;
        return response;
    }

private:
    std::vector<uint8_t> m_clip;
    std::string m_playlist;
};

class NoRanges final : public Media::RangeFetcher {
public:
    Media::RangeResponse getRange(const std::string&, int64_t, size_t, const std::atomic<bool>&) override
    {
        Media::RangeResponse response;
        response.status = 404;
        return response;
    }
};

// sleep_for runs over by a third on a busy Mac, so the last stretch yields instead.
void waitUntil(Clock::time_point deadline)
{
    for (;;) {
        auto left = deadline - Clock::now();
        if (left <= Clock::duration::zero())
            return;
        if (left > std::chrono::microseconds(1500))
            std::this_thread::sleep_for(left / 3);
        else
            std::this_thread::yield();
    }
}

// One vsync: the time of the picture up, -1 for none, and the clock then.
struct Vsync {
    double at { 0 };
    double picture { -1 };
    double clock { 0 };
    bool running { false };
};

// Asks for a picture every 1/60 s on a steady schedule, the way the TV's vsync comes.
class Screen {
public:
    Screen(Media::FfmpegBackend& backend, double offset, bool software)
        : m_backend(backend)
        , m_offset(offset)
        , m_software(software)
        , m_start(Clock::now())
        , m_thread([this] { run(); })
    {
    }

    ~Screen()
    {
        m_stop = true;
        m_thread.join();
    }

    // Pictures handed over that weren't the software path's.
    unsigned notSoftware() const { return m_notSoftware; }

    std::vector<Vsync> take()
    {
        std::lock_guard<std::mutex> locker(m_lock);
        std::vector<Vsync> taken;
        taken.swap(m_vsyncs);
        return taken;
    }

private:
    void run()
    {
        for (long count = 1; !m_stop; ++count) {
            waitUntil(m_start + std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(count * kVsync)));
            Vsync vsync;
            vsync.at = count * kVsync;
            Present::VideoFrame frame;
            if (m_backend.videoFrame(frame)) {
                if (m_software && frame.format != Present::PictureFormat::Yuv420p)
                    ++m_notSoftware;
                else if (m_software)
                    vsync.picture = Media::FakeCodec::timeIn(static_cast<const uint8_t*>(frame.luma->surface.image)) - m_offset;
                else
                    vsync.picture = FakeDecoder::time(FakeDecoder::index(frame.luma)) - m_offset;
            }
            auto status = m_backend.status();
            vsync.clock = status.currentTime;
            vsync.running = status.state == State::Playing;
            std::lock_guard<std::mutex> locker(m_lock);
            m_vsyncs.push_back(vsync);
        }
    }

    Media::FfmpegBackend& m_backend;
    double m_offset;
    bool m_software;
    std::atomic<unsigned> m_notSoftware { 0 };
    Clock::time_point m_start;
    std::atomic<bool> m_stop { false };
    std::mutex m_lock;
    std::vector<Vsync> m_vsyncs;
    std::thread m_thread;
};

struct Summary {
    unsigned vsyncs { 0 };
    unsigned shown { 0 };
    unsigned repeats { 0 };
    unsigned outOfOrder { 0 };
    unsigned jumps { 0 };
    // Pictures between the first and the last that went up that never did.
    unsigned neverShown { 0 };
    // How many vsyncs each picture stayed up, and how many pictures stayed that long.
    std::map<unsigned, unsigned> stays;
    unsigned longest { 0 };
    double lagTotal { 0 };
    double lagWorst { 0 };
    unsigned lags { 0 };
};

// From the vsyncs while playing. times is every picture's time in the clip.
Summary summarize(const std::vector<Vsync>& vsyncs, const std::vector<double>& times)
{
    Summary summary;
    double previous = -1;
    unsigned stay = 0;
    std::vector<double> shown;
    for (auto& vsync : vsyncs) {
        if (!vsync.running || vsync.picture < 0)
            continue;
        ++summary.vsyncs;
        if (vsync.picture == previous) {
            ++summary.repeats;
            ++stay;
            continue;
        }
        if (stay) {
            ++summary.stays[stay];
            summary.longest = std::max(summary.longest, stay);
        }
        stay = 1;
        ++summary.shown;
        shown.push_back(vsync.picture);
        if (previous >= 0 && vsync.picture < previous)
            ++summary.outOfOrder;
        if (previous >= 0 && vsync.picture - previous > 0.1)
            ++summary.jumps;
        double lag = vsync.clock - vsync.picture;
        summary.lagTotal += std::fabs(lag);
        summary.lagWorst = std::max(summary.lagWorst, std::fabs(lag));
        ++summary.lags;
        previous = vsync.picture;
    }
    std::sort(shown.begin(), shown.end());
    for (double time : times) {
        if (!shown.empty() && time > shown.front() && time < shown.back() && !std::binary_search(shown.begin(), shown.end(), time))
            ++summary.neverShown;
    }
    return summary;
}

void printSummary(const char* what, const Summary& summary)
{
    printf("  %s: %u vsyncs, %u pictures went up, %u repeats, %u out of order, %u jumps, %u never shown\n", what,
        summary.vsyncs, summary.shown, summary.repeats, summary.outOfOrder, summary.jumps, summary.neverShown);
    printf("    stays:");
    for (auto& [vsyncs, count] : summary.stays)
        printf(" %u vsync%s x%u", vsyncs, vsyncs == 1 ? "" : "s", count);
    double stayed = 0;
    unsigned counted = 0;
    for (auto& [vsyncs, count] : summary.stays) {
        stayed += static_cast<double>(vsyncs) * count;
        counted += count;
    }
    printf(", %.2f on average, %u at longest\n", counted ? stayed / counted : 0.0, summary.longest);
    printf("    behind the clock when it went up: %.1f ms on average, %.1f at worst\n",
        summary.lags ? summary.lagTotal / summary.lags * 1000 : 0.0, summary.lagWorst * 1000);
}

struct Expect {
    double lag { -1 };
    double worst { -1 };
    int order { -1 };
    int jumps { -1 };
    int skips { -1 };
    double seek { -1 };
    int bDrops { -1 };
    double rate { -1 };
    double speed { -1 };
};

int failures = 0;

void expect(bool ok, const char* what)
{
    printf("  %s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok)
        ++failures;
}

} // namespace

int main(int argc, char** argv)
{
    double keyframeMs = 2, pMs = 2, bMs = 2;
    size_t reorder = 2;
    bool software = false;
    double play = 8;
    double seek = -1;
    double traceFrom = -1, traceTo = -1;
    double rate = 1;
    bool pixelCap = true;
    Expect wanted;
    std::vector<std::string> arguments;
    for (int index = 1; index < argc; ++index) {
        std::string argument = argv[index];
        bool more = index + 1 < argc;
        if (argument == "--decode" && more)
            sscanf(argv[++index], "%lf,%lf,%lf", &keyframeMs, &pMs, &bMs);
        else if (argument == "--reorder" && more)
            reorder = static_cast<size_t>(atoi(argv[++index]));
        else if (argument == "--software")
            software = true;
        else if (argument == "--play" && more)
            play = atof(argv[++index]);
        else if (argument == "--seek" && more)
            seek = atof(argv[++index]);
        else if (argument == "--trace" && more)
            sscanf(argv[++index], "%lf,%lf", &traceFrom, &traceTo);
        else if (argument == "--rate" && more)
            rate = atof(argv[++index]);
        else if (argument == "--no-pixel-cap")
            pixelCap = false;
        else if (argument == "--expect" && more) {
            std::string list = argv[++index];
            for (size_t at = 0; at < list.size();) {
                size_t end = list.find(',', at);
                std::string item = list.substr(at, end == std::string::npos ? std::string::npos : end - at);
                at = end == std::string::npos ? list.size() : end + 1;
                size_t equals = item.find('=');
                if (equals == std::string::npos)
                    continue;
                std::string key = item.substr(0, equals);
                double value = atof(item.c_str() + equals + 1);
                if (key == "lag")
                    wanted.lag = value;
                else if (key == "worst")
                    wanted.worst = value;
                else if (key == "order")
                    wanted.order = static_cast<int>(value);
                else if (key == "jumps")
                    wanted.jumps = static_cast<int>(value);
                else if (key == "skips")
                    wanted.skips = static_cast<int>(value);
                else if (key == "seek")
                    wanted.seek = value;
                else if (key == "bdrops")
                    wanted.bDrops = static_cast<int>(value);
                else if (key == "rate")
                    wanted.rate = value;
                else if (key == "speed")
                    wanted.speed = value;
            }
        } else
            arguments.push_back(argument);
    }
    if (arguments.size() != 2) {
        fprintf(stderr, "usage: %s [--decode I,P,B] [--reorder N] [--software] [--play S] [--seek T] [--trace A,B] [--rate R] [--no-pixel-cap] [--expect ...] <clip.ts> <seconds>\n",
            argv[0]);
        return 2;
    }
    std::vector<uint8_t> clip = readFile(arguments[0]);
    double seconds = atof(arguments[1].c_str());
    if (clip.empty() || seconds <= 0) {
        fprintf(stderr, "no clip at %s\n", arguments[0].c_str());
        return 2;
    }

    // Every picture's time and kind, from the clip's own units in the order they come.
    std::vector<double> times;
    unsigned kinds[3] = { 0, 0, 0 };
    unsigned references = 0;
    // The backend times the playlist from the first unit the demuxer hands over, a picture's by
    // its presentation time and a sound's by its decode time.
    double firstUnit = -1;
    std::unique_ptr<Media::TsDemuxer> demuxer;
    demuxer = std::make_unique<Media::TsDemuxer>([&](Media::Sample&& sample) {
        const Media::Track* track = demuxer->track(sample.trackId);
        if (!track || !track->timescale)
            return;
        bool video = track->kind == Media::TrackKind::Video;
        if (firstUnit < 0)
            firstUnit = static_cast<double>(video ? sample.presentationTime : sample.decodeTime) / track->timescale;
        if (!video)
            return;
        auto kind = Media::H264::pictureKind(sample.data.data(), sample.data.size());
        if (!kind.found)
            return;
        times.push_back(static_cast<double>(sample.presentationTime) / track->timescale);
        ++kinds[kind.type == 'I' ? 0 : kind.type == 'P' ? 1 : 2];
        references += kind.reference;
    });
    demuxer->append(clip.data(), clip.size());
    demuxer->flush();
    for (double& time : times)
        time -= firstUnit;
    std::sort(times.begin(), times.end());
    printf("clip %s: %zu pictures, %u I, %u P, %u B, %u of them reference pictures\n", arguments[0].c_str(), times.size(),
        kinds[0], kinds[1], kinds[2], references);
    printf("decoder: %s, I %.1f ms, P %.1f ms, B %.1f ms, holds %zu back to reorder\n", software ? "FakeCodec" : "the fake H.264 one",
        keyframeMs, pMs, bMs, reorder);

    FakeDecoder::setDecodeTimes(std::chrono::microseconds(static_cast<long>(keyframeMs * 1000)),
        std::chrono::microseconds(static_cast<long>(pMs * 1000)), std::chrono::microseconds(static_cast<long>(bMs * 1000)));
    FakeDecoder::setReorder(reorder);

    Media::FfmpegBackend::Options options;
    std::mutex logLock;
    options.log = [&logLock](const std::string& line) {
        std::lock_guard<std::mutex> locker(logLock);
        printf("    backend: %s\n", line.c_str());
    };
    if (software) {
        Media::FakeCodec::Options codec;
        codec.reorder = static_cast<int>(reorder);
        codec.decodeI = std::chrono::microseconds(static_cast<long>(keyframeMs * 1000));
        codec.decodeP = std::chrono::microseconds(static_cast<long>(pMs * 1000));
        codec.decodeB = std::chrono::microseconds(static_cast<long>(bMs * 1000));
        options.softwareCodec = [codec](Media::VideoCodec) { return std::make_unique<Media::FakeCodec>(codec); };
    }
    if (!pixelCap)
        options.maxPixelRate = 0;
    unsigned setups = FakeDecoder::setups();
    Media::FfmpegBackend backend(options, std::make_unique<ClipFetcher>(clip, seconds), std::make_unique<NoRanges>());
    Screen screen(backend, firstUnit, software);
    if (rate != 1)
        backend.setRate(rate);
    backend.load(kPlaylistUrl, 0);
    backend.play();

    auto started = Clock::now();
    auto elapsed = [&] { return std::chrono::duration<double>(Clock::now() - started).count(); };
    double seekAt = -1;
    double pictureAfterSeek = -1;
    std::vector<Vsync> vsyncs;
    Media::Status playing;
    double until = seek >= 0 ? 2 + std::max(0.0, std::min(play, seconds - seek + 1)) : play;
    while (elapsed() < until + 1) {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        auto taken = screen.take();
        for (auto& vsync : taken) {
            if (seekAt >= 0 && pictureAfterSeek < 0 && vsync.picture >= seek - 0.01 && vsync.at >= seekAt)
                pictureAfterSeek = vsync.at - seekAt;
        }
        vsyncs.insert(vsyncs.end(), taken.begin(), taken.end());
        Media::Status status = backend.mediaStatus();
        if (status.state == State::Playing)
            playing = status;
        if (seek >= 0 && seekAt < 0 && elapsed() >= 2) {
            seekAt = vsyncs.empty() ? 0 : vsyncs.back().at;
            backend.seek(seek);
            printf("  seek to %.3f s at %.2f s\n", seek, seekAt);
        }
        if (backend.status().state == State::Ended && (seek < 0 || seekAt >= 0) && elapsed() > 2.5)
            break;
    }

    for (auto& vsync : vsyncs) {
        if (vsync.at >= traceFrom && vsync.at <= traceTo)
            printf("    vsync %5.3f s: picture %s%.4f, clock %.4f, %+.1f ms\n", vsync.at, vsync.picture < 0 ? "none " : "",
                vsync.picture, vsync.clock, (vsync.clock - vsync.picture) * 1000);
    }

    // Each second on its own, then the whole run.
    std::vector<Vsync> part;
    for (size_t index = 0; index <= vsyncs.size(); ++index) {
        bool last = index == vsyncs.size();
        if (!last)
            part.push_back(vsyncs[index]);
        if (!last && part.size() < 60)
            continue;
        if (!part.empty()) {
            double from = part.front().clock;
            double to = part.back().clock;
            Summary summary = summarize(part, times);
            if (summary.vsyncs) {
                char what[64];
                snprintf(what, sizeof(what), "%.2f to %.2f s of the clip", from, to);
                printSummary(what, summary);
            }
        }
        part.clear();
    }
    std::vector<Vsync> counted;
    for (auto& vsync : vsyncs) {
        if (seekAt < 0 || vsync.at >= seekAt)
            counted.push_back(vsync);
    }
    Summary whole = summarize(counted, times);
    printSummary("the whole run", whole);
    auto counts = backend.takeCounts();
    printf("  the backend's counts: %u shown, %u dropped, %u repeated, %u out of order, %u left out to catch up, %u of them B, "
           "stays %.2f on average and %u at longest\n",
        counts.shown, counts.dropped, counts.repeated, counts.outOfOrder, counts.catchUpSkips, counts.catchUpB,
        counts.stays ? static_cast<double>(counts.stayTotal) / counts.stays : 0.0, counts.stayWorst);
    if (seekAt >= 0)
        printf("  first picture from %.3f s on: %s%.0f ms after the seek\n", seek, pictureAfterSeek < 0 ? "none, " : "",
            pictureAfterSeek * 1000);

    // The clock's speed over the last second it ran, against the wall's.
    double speed = 0;
    {
        std::vector<Vsync> running;
        for (auto& vsync : vsyncs) {
            if (vsync.running)
                running.push_back(vsync);
        }
        size_t first = running.size();
        while (first > 0 && running.back().at - running[first - 1].at < 1)
            --first;
        if (first < running.size() && running.back().at > running[first].at)
            speed = (running.back().clock - running[first].clock) / (running.back().at - running[first].at);
    }
    printf("  rate %.2f asked, %.2f playing at the last look while it played, the most %.2f, the clock's speed %.2f over the last second\n",
        rate, playing.rate, playing.maxRate, speed);

    if (wanted.rate >= 0)
        expect(std::fabs(playing.rate - wanted.rate) < 1e-6, "the rate playing");
    if (wanted.speed >= 0)
        expect(std::fabs(speed - wanted.speed) <= wanted.speed * 0.1, "the clock's speed");
    if (software) {
        expect(!screen.notSoftware(), "every picture came through the software path");
        expect(FakeDecoder::setups() == setups, "the console's decoder never set up");
    }
    if (wanted.bDrops >= 0)
        expect(static_cast<int>(counts.catchUpB) >= wanted.bDrops, "B pictures left out to catch up");
    if (wanted.lag >= 0)
        expect(whole.lags && whole.lagTotal / whole.lags * 1000 <= wanted.lag, "average lag within the limit");
    if (wanted.worst >= 0)
        expect(whole.lagWorst * 1000 <= wanted.worst, "worst lag within the limit");
    if (wanted.order >= 0)
        expect(static_cast<int>(whole.outOfOrder) <= wanted.order, "pictures out of order within the limit");
    if (wanted.jumps >= 0)
        expect(static_cast<int>(whole.jumps) <= wanted.jumps, "jumps within the limit");
    if (wanted.skips >= 0)
        expect(static_cast<int>(whole.neverShown) <= wanted.skips, "pictures never shown within the limit");
    if (wanted.seek >= 0)
        expect(pictureAfterSeek >= 0 && pictureAfterSeek * 1000 <= wanted.seek, "a picture soon enough after the seek");
    printf("%s\n", failures ? "FAILED" : "done");
    return failures ? 1 : 0;
}
