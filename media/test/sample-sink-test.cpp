// Checks FfmpegBackend's pushed source on stand-ins: the samples Fmp4Demuxer reads from captured
// fragmented MP4 go through SampleSink one moof and mdat at a time, the way a page's SourceBuffer
// hands them over, and every unit that reaches media/test/fakes' decoder has to match, byte for
// byte, the unit VodReader makes of the same captures for the HLS and file path. Playing runs in
// real time.
//
//   sample-sink-test <vod-init.mp4> <vod-segment.mp4> <live-init.mp4> <live-segment.mp4>...
//
// The VOD plays through with a short pushAhead, so the pushing waits on readyForMore, then again
// with a small pushBytes. Then a seek partway, a flush of the video partway, and part of the VOD
// followed by the live capture's init at another size. Each one ends with end of track, which has
// to end playing.

#include "FakeDecoder.h"
#include "FfmpegBackend.h"
#include "Fmp4Demuxer.h"
#include "VodReader.h"

extern "C" {
#include <libavutil/log.h>
}

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <functional>
#include <iterator>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace {

using Clock = std::chrono::steady_clock;
using State = Biscotti::Player::State;

constexpr double kClose = 0.1;
constexpr double kSameTime = 0.001;

int failures = 0;

void check(bool ok, const char* what)
{
    if (!ok) {
        printf("FAIL: %s\n", what);
        ++failures;
    }
}

const char* stateName(State state)
{
    switch (state) {
    case State::Idle:
        return "idle";
    case State::Loading:
        return "loading";
    case State::Ready:
        return "ready";
    case State::Playing:
        return "playing";
    case State::Paused:
        return "paused";
    case State::Buffering:
        return "buffering";
    case State::Ended:
        return "ended";
    case State::Error:
        return "error";
    }
    return "?";
}

std::vector<uint8_t> readFile(const std::string& path)
{
    std::ifstream file(path, std::ios::binary);
    return std::vector<uint8_t>(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
}

uint32_t read32(const uint8_t* at)
{
    return (uint32_t(at[0]) << 24) | (uint32_t(at[1]) << 16) | (uint32_t(at[2]) << 8) | at[3];
}

// The segment cut in front of each moof after the first, so each piece holds one moof and its mdat.
std::vector<std::vector<uint8_t>> fragments(const std::vector<uint8_t>& segment)
{
    std::vector<size_t> starts { 0 };
    size_t at = 0;
    bool seenMoof = false;
    while (at + 8 <= segment.size()) {
        uint32_t size = read32(segment.data() + at);
        if (size < 8 || at + size > segment.size())
            break;
        if (!memcmp(segment.data() + at + 4, "moof", 4)) {
            if (seenMoof)
                starts.push_back(at);
            seenMoof = true;
        }
        at += size;
    }
    starts.push_back(segment.size());
    std::vector<std::vector<uint8_t>> cut;
    for (size_t index = 0; index + 1 < starts.size(); ++index)
        cut.emplace_back(segment.begin() + starts[index], segment.begin() + starts[index + 1]);
    return cut;
}

struct Fragment {
    std::vector<Media::Sample> video;
    std::vector<Media::Sample> audio;
};

// One capture's tracks and samples, moved in time so its first picture is at 0, and the video
// units VodReader makes of the same bytes, with their times moved the same way.
struct Capture {
    Media::Track video;
    Media::Track audio;
    std::vector<Fragment> fragments;
    std::vector<Media::VodReader::Unit> units;
    double duration { 0 };
};

bool readCapture(const std::string& initPath, const std::vector<std::string>& segmentPaths, Capture& capture)
{
    auto init = readFile(initPath);
    std::vector<std::vector<uint8_t>> segments;
    for (auto& path : segmentPaths)
        segments.push_back(readFile(path));
    if (init.empty() || segments.empty() || segments[0].empty())
        return false;

    Fragment* current = nullptr;
    Media::Fmp4Demuxer demuxer([&](Media::Sample&& sample) {
        const Media::Track* track = demuxer.track(sample.trackId);
        if (!current || !track)
            return;
        if (track->kind == Media::TrackKind::Video)
            current->video.push_back(std::move(sample));
        else if (track->kind == Media::TrackKind::Audio)
            current->audio.push_back(std::move(sample));
    });
    if (!demuxer.append(init.data(), init.size()))
        return false;
    for (auto& track : demuxer.tracks()) {
        if (track.kind == Media::TrackKind::Video)
            capture.video = track;
        else if (track.kind == Media::TrackKind::Audio)
            capture.audio = track;
    }
    if (!capture.video.timescale || !capture.audio.timescale)
        return false;
    for (auto& segment : segments) {
        for (auto& piece : fragments(segment)) {
            capture.fragments.emplace_back();
            current = &capture.fragments.back();
            if (!demuxer.append(piece.data(), piece.size())) {
                printf("  the demuxer stopped: %s\n", demuxer.error().c_str());
                return false;
            }
        }
    }

    // Moved so the first picture is at 0, the way a page's timestampOffset would.
    int64_t first = INT64_MAX;
    for (auto& fragment : capture.fragments) {
        for (auto& sample : fragment.video)
            first = std::min(first, sample.presentationTime);
    }
    double start = static_cast<double>(first) / capture.video.timescale;
    int64_t videoShift = first;
    int64_t audioShift = std::llround(start * capture.audio.timescale);
    for (auto& fragment : capture.fragments) {
        for (auto& sample : fragment.video) {
            sample.decodeTime -= videoShift;
            sample.presentationTime -= videoShift;
            capture.duration = std::max(capture.duration, double(sample.presentationTime + sample.duration) / capture.video.timescale);
        }
        for (auto& sample : fragment.audio) {
            sample.decodeTime -= audioShift;
            sample.presentationTime -= audioShift;
        }
    }

    Media::VodReader reader([&](Media::VodReader::Unit&& unit) {
        if (!unit.video)
            return;
        unit.time -= start;
        capture.units.push_back(std::move(unit));
    });
    if (!reader.segment(init.data(), init.size(), true, false))
        return false;
    for (auto& segment : segments) {
        if (!reader.segment(segment.data(), segment.size(), false, false)) {
            printf("  VodReader stopped: %s\n", reader.error().c_str());
            return false;
        }
    }
    return true;
}

size_t videoSamples(const Capture& capture, size_t fragmentsFrom, size_t fragmentsTo)
{
    size_t count = 0;
    for (size_t index = fragmentsFrom; index < fragmentsTo; ++index)
        count += capture.fragments[index].video.size();
    return count;
}

// The fragment that starts with the last keyframe at or before seconds.
size_t keyframeFragment(const Capture& capture, double seconds)
{
    size_t found = 0;
    for (size_t index = 0; index < capture.fragments.size(); ++index) {
        auto& video = capture.fragments[index].video;
        if (video.empty() || !video.front().keyframe)
            continue;
        if (double(video.front().presentationTime) / capture.video.timescale <= seconds + kSameTime)
            found = index;
    }
    return found;
}

// The first fragment that starts with a keyframe after seconds.
size_t keyframeFragmentAfter(const Capture& capture, double seconds)
{
    for (size_t index = 0; index < capture.fragments.size(); ++index) {
        auto& video = capture.fragments[index].video;
        if (!video.empty() && video.front().keyframe && double(video.front().presentationTime) / capture.video.timescale > seconds)
            return index;
    }
    return capture.fragments.size();
}

// Whether got[gotFrom, gotFrom + count) are the capture's units from unitFrom on, moved by shift,
// byte for byte and at the same times.
bool sameUnits(const char* what, const std::vector<FakeDecoder::Unit>& got, size_t gotFrom, const Capture& capture,
    size_t unitFrom, size_t count, double shift = 0)
{
    if (gotFrom + count > got.size() || unitFrom + count > capture.units.size()) {
        printf("  %s: %zu units wanted from %zu, the decoder got %zu and the capture has %zu\n", what, count, gotFrom, got.size(),
            capture.units.size());
        return false;
    }
    for (size_t index = 0; index < count; ++index) {
        auto& unit = got[gotFrom + index];
        auto& wanted = capture.units[unitFrom + index];
        if (unit.data != wanted.data || std::fabs(unit.time - (wanted.time + shift)) > kSameTime) {
            printf("  %s: unit %zu differs: %zu bytes at %.3f s, wanted %zu bytes at %.3f s\n", what, index, unit.data.size(), unit.time,
                wanted.data.size(), wanted.time + shift);
            return false;
        }
    }
    return true;
}

// Where the capture's unit number unitIndex shows up in got, from its bytes, or got.size().
size_t findUnit(const std::vector<FakeDecoder::Unit>& got, const Capture& capture, size_t unitIndex)
{
    for (size_t index = 0; index < got.size(); ++index) {
        if (got[index].data == capture.units[unitIndex].data)
            return index;
    }
    return got.size();
}

// The screen's thread, asking for a picture every 16 ms the way the compositor does.
class Screen {
public:
    explicit Screen(Media::FfmpegBackend& backend)
        : m_backend(backend)
        , m_thread([this] { run(); })
    {
    }

    ~Screen()
    {
        m_stop = true;
        m_thread.join();
    }

    unsigned pictures() const { return m_pictures; }

private:
    void run()
    {
        int shown = -1;
        unsigned generation = 0;
        while (!m_stop) {
            Present::VideoFrame frame;
            if (m_backend.videoFrame(frame)) {
                int texture = FakeDecoder::index(frame.luma);
                unsigned now = FakeDecoder::generation(texture);
                if (texture != shown || now != generation)
                    ++m_pictures;
                shown = texture;
                generation = now;
            } else
                shown = -1;
            std::this_thread::sleep_for(std::chrono::milliseconds(16));
        }
    }

    Media::FfmpegBackend& m_backend;
    std::atomic<bool> m_stop { false };
    std::atomic<unsigned> m_pictures { 0 };
    std::thread m_thread;
};

// A SourceBuffer's side of the sink, on this thread, which stands in for the View's: each track
// takes whole fragments while readyForMore says so, and waits on whenReadyForMore when it doesn't.
// A track is configured with its first sample, after readyForMore, the order WebCore's
// provideMediaData and SourceBufferPrivateWiiU go in. Times go in moved by shift, and track ids are
// the pusher's own.
class Pusher {
public:
    Pusher(Media::SampleSink& sink, const Capture& capture, double shift = 0, uint32_t videoId = 1, uint32_t audioId = 2)
        : m_sink(sink)
        , m_capture(capture)
        , m_shift(shift)
    {
        m_tracks[0] = capture.video;
        m_tracks[0].id = videoId;
        m_tracks[1] = capture.audio;
        m_tracks[1].id = audioId;
        m_last = capture.fragments.size();
    }

    // Stops pushing before fragment last, and ends the tracks there when endThere.
    void stopAt(size_t last, bool endThere)
    {
        m_last = last;
        m_endThere = endThere;
    }
    // Pushing goes on from fragment, and the tracks end again at the last.
    void moveTo(int track, size_t fragment)
    {
        m_next[track] = fragment;
        m_ended = false;
    }
    size_t next(int track) const { return m_next[track]; }
    unsigned waits() const { return m_waits; }
    unsigned callbacks() const { return m_callbacks; }
    bool done() const { return m_next[0] >= m_last && m_next[1] >= m_last; }

    void pump()
    {
        for (int track = 0; track < 2; ++track) {
            while (m_next[track] < m_last && !m_waiting[track]) {
                if (!m_sink.readyForMore(m_tracks[track].id)) {
                    m_waiting[track] = true;
                    ++m_waits;
                    m_sink.whenReadyForMore(m_tracks[track].id, [this, track] {
                        m_waiting[track] = false;
                        ++m_callbacks;
                    });
                    break;
                }
                if (!m_configured[track]) {
                    m_sink.configure(m_tracks[track]);
                    m_configured[track] = true;
                }
                auto& fragment = m_capture.fragments[m_next[track]++];
                for (auto& sample : track ? fragment.audio : fragment.video) {
                    Media::Sample moved = sample;
                    int64_t by = std::llround(m_shift * m_tracks[track].timescale);
                    moved.decodeTime += by;
                    moved.presentationTime += by;
                    moved.trackId = m_tracks[track].id;
                    m_sink.enqueue(m_tracks[track].id, moved, m_tracks[track].timescale);
                }
            }
        }
        if (m_endThere && done() && !m_ended) {
            m_ended = true;
            for (auto& track : m_tracks)
                m_sink.endOfTrack(track.id);
        }
    }

private:
    Media::SampleSink& m_sink;
    const Capture& m_capture;
    double m_shift;
    Media::Track m_tracks[2];
    size_t m_next[2] { 0, 0 };
    bool m_waiting[2] { false, false };
    bool m_configured[2] { false, false };
    size_t m_last;
    bool m_endThere { true };
    bool m_ended { false };
    unsigned m_waits { 0 };
    unsigned m_callbacks { 0 };
};

// Pumps and polls status() the way the page does until done says so or the time's up.
bool runUntil(Media::FfmpegBackend& backend, Pusher& pusher, const std::function<bool(const Biscotti::Player::Status&)>& done,
    double seconds)
{
    auto deadline = Clock::now() + std::chrono::duration<double>(seconds);
    while (Clock::now() < deadline) {
        pusher.pump();
        auto status = backend.status();
        if (done(status))
            return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return false;
}

bool ended(const Biscotti::Player::Status& status)
{
    return status.state == State::Ended || status.state == State::Error;
}

Media::FfmpegBackend::Options quietOptions()
{
    Media::FfmpegBackend::Options options;
    options.log = [](const std::string& line) {
        if (getenv("VOD_TEST_LOG"))
            printf("    backend: %s\n", line.c_str());
    };
    return options;
}

// Nothing pushed gets fetched, so every request is a failure.
class NoFetcher final : public Media::Fetcher {
public:
    Media::Response get(const std::string&, const std::atomic<bool>&) override
    {
        ++requests;
        Media::Response response;
        response.status = 404;
        return response;
    }
    static std::atomic<unsigned> requests;
};

std::atomic<unsigned> NoFetcher::requests { 0 };

class NoRangeFetcher final : public Media::RangeFetcher {
public:
    Media::RangeResponse getRange(const std::string&, int64_t, size_t, const std::atomic<bool>&) override
    {
        ++NoFetcher::requests;
        Media::RangeResponse response;
        response.status = 404;
        return response;
    }
};

std::unique_ptr<Media::FfmpegBackend> makeBackend(Media::FfmpegBackend::Options options)
{
    return std::make_unique<Media::FfmpegBackend>(std::move(options), std::make_unique<NoFetcher>(), std::make_unique<NoRangeFetcher>());
}

void endedAt(Media::FfmpegBackend& backend, double duration)
{
    auto status = backend.status();
    printf("  %s at %.3f s of %.3f s\n", stateName(status.state), status.currentTime, status.duration);
    check(status.state == State::Ended, "end of track ends playing");
    check(std::fabs(status.currentTime - duration) < kSameTime, "the position is the duration at the end");
}

// The whole VOD, pushed while less than 4 s is queued.
void straight(const Capture& vod)
{
    printf("Pushed: the VOD straight through\n");
    auto options = quietOptions();
    options.pushAhead = 4;
    auto backend = makeBackend(options);
    Screen screen(*backend);
    unsigned failed = FakeDecoder::failures();
    FakeDecoder::takeRecorded();
    FakeDecoder::setRecording(true);

    Media::SampleSink* sink = backend->loadSamples("blob:test/straight");
    check(sink, "the backend takes pushed samples");
    if (!sink)
        return;
    Pusher pusher(*sink, vod);
    check(sink->readyForMore(1) && sink->readyForMore(2), "a track not configured yet is ready for its first sample");
    sink->setDuration(vod.duration);
    pusher.pump();
    size_t first = pusher.next(0);
    double firstEnd = first ? double(vod.fragments[first - 1].video.back().presentationTime) / vod.video.timescale : 0;
    printf("  %zu fragments, %zu taken before playing, to %.3f s\n", vod.fragments.size(), first, firstEnd);
    check(first > 0 && first < vod.fragments.size(), "pushing holds before the whole VOD");
    check(firstEnd >= 4 - 0.2 && firstEnd < 4.2, "pushing holds at pushAhead");
    backend->play();
    bool done = runUntil(*backend, pusher, ended, vod.duration + 10);
    auto got = FakeDecoder::takeRecorded();
    FakeDecoder::setRecording(false);
    printf("  %u waits on readyForMore, %u callbacks, %zu units decoded of %zu, %u pictures\n", pusher.waits(), pusher.callbacks(),
        got.size(), vod.units.size(), screen.pictures());
    check(done, "the pushed VOD ends");
    endedAt(*backend, vod.duration);
    check(pusher.waits() > 0 && pusher.callbacks() == pusher.waits(), "each wait for more gets its callback");
    check(got.size() == vod.units.size() && sameUnits("straight", got, 0, vod, 0, vod.units.size()),
        "the decoder gets the file path's units byte for byte");
    check(FakeDecoder::failures() == failed, "the decoder's contract held");
}

// Paused with a small pushBytes: pushing holds once that much is queued.
void byteLimit(const Capture& vod)
{
    printf("Pushed: the byte limit\n");
    auto options = quietOptions();
    options.pushBytes = 256 * 1024;
    auto backend = makeBackend(options);
    FakeDecoder::takeRecorded();
    FakeDecoder::setRecording(true);
    Media::SampleSink* sink = backend->loadSamples("blob:test/bytes");
    Pusher pusher(*sink, vod);
    // Paused, the decoder still takes a unit off the queue for each texture it has, whenever its
    // thread gets to them, and that makes room for more. The limit is checked once it has.
    size_t decoded = 0;
    bool settled = runUntil(*backend, pusher, [&](const Biscotti::Player::Status&) {
        decoded += FakeDecoder::takeRecorded().size();
        return decoded >= size_t(Media::HardwareH264::kTextures);
    }, 10);
    FakeDecoder::setRecording(false);
    backend->status();
    pusher.pump();
    check(settled, "paused, the decoder fills its textures");
    size_t bytes = 0;
    for (size_t index = 0; index < pusher.next(0); ++index) {
        for (auto& sample : vod.fragments[index].video)
            bytes += sample.data.size();
    }
    double end = double(vod.fragments[pusher.next(0) - 1].video.back().presentationTime) / vod.video.timescale;
    printf("  video held after %zu bytes, to %.3f s, audio after %zu fragments\n", bytes, end, pusher.next(1));
    check(bytes >= options.pushBytes && end < options.pushAhead, "video holds at pushBytes");
    check(!sink->readyForMore(1), "readyForMore says no");
}

// Plays 2 s, seeks to 6.5 s, and the pushing starts again at the keyframe before it.
void seekPartway(const Capture& vod)
{
    printf("Pushed: a seek partway\n");
    auto backend = makeBackend(quietOptions());
    Screen screen(*backend);
    unsigned failed = FakeDecoder::failures();
    Media::SampleSink* sink = backend->loadSamples("blob:test/seek");
    Pusher pusher(*sink, vod);
    sink->setDuration(vod.duration);
    backend->play();
    runUntil(*backend, pusher, [](const Biscotti::Player::Status& status) { return status.currentTime >= 2; }, 10);

    const double target = 6.5;
    FakeDecoder::setRecording(true);
    sink->seekTo(target);
    FakeDecoder::takeRecorded();
    size_t fragment = keyframeFragment(vod, target);
    pusher.moveTo(0, fragment);
    pusher.moveTo(1, fragment);
    Biscotti::Player::Status status;
    bool playing = runUntil(*backend, pusher,
        [&](const Biscotti::Player::Status& now) {
            status = now;
            return now.state == State::Playing || now.state == State::Error;
        },
        10);
    printf("  playing again at %.3f s, %s\n", status.currentTime, stateName(status.state));
    check(playing && status.state == State::Playing && std::fabs(status.currentTime - target) <= kClose, "the seek lands within 0.1 s");
    bool done = runUntil(*backend, pusher, ended, vod.duration + 5);
    auto got = FakeDecoder::takeRecorded();
    FakeDecoder::setRecording(false);
    check(done, "the VOD ends after the seek");
    endedAt(*backend, vod.duration);

    // A unit the decoder had in hand at the seek can land after it.
    size_t keyframe = videoSamples(vod, 0, fragment);
    size_t from = 0;
    if (!got.empty() && got[0].time < vod.units[keyframe].time - kSameTime)
        from = 1;
    printf("  %zu units decoded after the seek, %zu from before it, first at %.3f s\n", got.size(), from,
        got.size() > from ? got[from].time : -1);
    check(got.size() - from == vod.units.size() - keyframe && sameUnits("seek", got, from, vod, keyframe, vod.units.size() - keyframe),
        "after the seek the decoder gets the file path's units from the keyframe before it on");
    check(FakeDecoder::failures() == failed, "the decoder's contract held");
}

// Everything pushed, then at 1.5 s the video queued gets flushed and pushed again from a keyframe a
// second or more ahead.
void flushPartway(const Capture& vod)
{
    printf("Pushed: a flush partway\n");
    auto backend = makeBackend(quietOptions());
    Screen screen(*backend);
    unsigned failed = FakeDecoder::failures();
    FakeDecoder::takeRecorded();
    FakeDecoder::setRecording(true);
    Media::SampleSink* sink = backend->loadSamples("blob:test/flush");
    Pusher pusher(*sink, vod);
    sink->setDuration(vod.duration);
    backend->play();
    double at = 0;
    runUntil(*backend, pusher,
        [&](const Biscotti::Player::Status& status) {
            at = status.currentTime;
            return status.currentTime >= 1.5;
        },
        10);
    bool queuedAll = pusher.done();
    sink->flush(1);
    bool ready = sink->readyForMore(1);
    size_t fragment = keyframeFragmentAfter(vod, at + 1);
    pusher.moveTo(0, fragment);
    bool done = runUntil(*backend, pusher, ended, vod.duration + 5);
    auto got = FakeDecoder::takeRecorded();
    FakeDecoder::setRecording(false);

    size_t keyframe = videoSamples(vod, 0, fragment);
    size_t after = findUnit(got, vod, keyframe);
    printf("  flushed at %.3f s, pushed again from %.3f s: %zu units before, %zu after\n", at, vod.units[keyframe].time, after,
        got.size() - after);
    check(queuedAll, "the whole VOD was queued before the flush");
    check(ready, "readyForMore says yes after a flush");
    check(done, "the VOD ends after the flush");
    endedAt(*backend, vod.duration);
    check(after < keyframe && sameUnits("before the flush", got, 0, vod, 0, after), "before the flush, the units in order from the start");
    check(after < got.size() && got.size() - after == vod.units.size() - keyframe
            && sameUnits("after the flush", got, after, vod, keyframe, vod.units.size() - keyframe),
        "after the flush, the units pushed again from their keyframe on");
    check(FakeDecoder::failures() == failed, "the decoder's contract held");
}

// Four seconds of the VOD, then the live capture's init and all of it after, on the same track ids,
// the way a page's quality switch goes.
void secondInit(const Capture& vod, const Capture& live)
{
    printf("Pushed: a second init at another size\n");
    auto backend = makeBackend(quietOptions());
    Screen screen(*backend);
    unsigned failed = FakeDecoder::failures();
    unsigned setups = FakeDecoder::setups();
    FakeDecoder::takeRecorded();
    FakeDecoder::setRecording(true);
    Media::SampleSink* sink = backend->loadSamples("blob:test/switch");
    size_t switchAt = keyframeFragment(vod, 4);
    double shift = double(vod.fragments[switchAt].video.front().presentationTime) / vod.video.timescale;
    double duration = shift + live.duration;
    Pusher first(*sink, vod);
    first.stopAt(switchAt, false);
    sink->setDuration(duration);
    backend->play();
    std::vector<uint32_t> widths;
    auto sizes = [&](const Biscotti::Player::Status& status) {
        if (status.videoWidth && (widths.empty() || widths.back() != status.videoWidth))
            widths.push_back(status.videoWidth);
    };
    runUntil(*backend, first,
        [&](const Biscotti::Player::Status& status) {
            sizes(status);
            return first.done();
        },
        10);

    Pusher second(*sink, live, shift);
    bool done = runUntil(*backend, second,
        [&](const Biscotti::Player::Status& status) {
            sizes(status);
            return ended(status);
        },
        duration + 10);
    auto got = FakeDecoder::takeRecorded();
    FakeDecoder::setRecording(false);

    size_t before = videoSamples(vod, 0, switchAt);
    printf("  switched at %.3f s: %zu units decoded, %zu then %zu wanted, picture widths", shift, got.size(), before, live.units.size());
    for (auto width : widths)
        printf(" %u", width);
    printf(", %u setups\n", FakeDecoder::setups() - setups);
    check(done, "the switched stream ends");
    endedAt(*backend, duration);
    check(got.size() == before + live.units.size() && sameUnits("before the switch", got, 0, vod, 0, before)
            && sameUnits("after the switch", got, before, live, 0, live.units.size(), shift),
        "the decoder gets both captures' units byte for byte");
    check(widths.size() == 2 && widths[0] == vod.video.width && widths[1] == live.video.width, "the picture takes the new size");
    check(FakeDecoder::setups() - setups == 2, "the decoder sets up again at the new size");
    check(FakeDecoder::failures() == failed, "the decoder's contract held");
}

} // namespace

// Audio whose samples never decode never starts the clock, so the load fails instead of loading.
void audioNeverDecodes(Capture vod)
{
    printf("Pushed: audio that never decodes\n");
    for (auto& fragment : vod.fragments) {
        for (auto& sample : fragment.audio)
            std::fill(sample.data.begin(), sample.data.end(), 0xa5);
    }
    auto backend = makeBackend(quietOptions());
    Screen screen(*backend);
    Media::SampleSink* sink = backend->loadSamples("blob:test/silent");
    check(sink, "the backend takes pushed samples");
    if (!sink)
        return;
    // The audio track comes first, so the clock waits on it.
    Media::Track audio = vod.audio;
    audio.id = 2;
    sink->configure(audio);
    Pusher pusher(*sink, vod);
    sink->setDuration(vod.duration);
    backend->play();
    bool done = runUntil(*backend, pusher, ended, 10);
    auto status = backend->status();
    printf("  %s: \"%s\"\n", stateName(status.state), status.error.message.c_str());
    check(done && status.state == State::Error && status.error.message == "the audio didn't decode", "the load fails");
}

int main(int argc, char** argv)
{
    if (argc < 5) {
        fprintf(stderr, "usage: %s <vod-init.mp4> <vod-segment.mp4> <live-init.mp4> <live-segment.mp4>...\n", argv[0]);
        return 2;
    }
    // avformat warns about reading from memory with no protocol, for every segment.
    av_log_set_level(AV_LOG_ERROR);
    Capture vod;
    Capture live;
    if (!readCapture(argv[1], { argv[2] }, vod) || !readCapture(argv[3], std::vector<std::string>(argv + 4, argv + argc), live)) {
        fprintf(stderr, "a capture didn't read\n");
        return 2;
    }
    size_t vodSamples = videoSamples(vod, 0, vod.fragments.size());
    size_t liveSamples = videoSamples(live, 0, live.fragments.size());
    printf("VOD %ux%u, %.3f s, %zu fragments, %zu pictures; live %ux%u, %.3f s, %zu fragments, %zu pictures\n", vod.video.width,
        vod.video.height, vod.duration, vod.fragments.size(), vodSamples, live.video.width, live.video.height, live.duration,
        live.fragments.size(), liveSamples);
    check(vodSamples == vod.units.size() && liveSamples == live.units.size(), "VodReader makes a unit of every picture");
    check(vod.video.width != live.video.width, "the captures differ in size");

    straight(vod);
    byteLimit(vod);
    seekPartway(vod);
    flushPartway(vod);
    secondInit(vod, live);
    audioNeverDecodes(vod);
    check(!NoFetcher::requests, "nothing pushed gets fetched");

    if (failures) {
        printf("%d checks failed\n", failures);
        return 1;
    }
    printf("all SampleSink checks passed\n");
    return 0;
}
