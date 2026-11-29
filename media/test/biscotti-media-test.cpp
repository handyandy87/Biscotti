// Biscotti::Media over real files: tracks, samples, seeks, AAC and AC-3 to PCM, a file through a
// Fetcher, and with the live samples, H.264 through the fake console decoder with a foreground
// release in the middle.
//   biscotti-media-test <five-one.m4a> <ac3-tone.m4a> <scratch dir> [<init.mp4> <segment.mp4> <segment.ts>]
#include "BiscottiMedia.h"

#include "FakeDecoder.h"
#include "Fetcher.h"
#include "HardwareH264.h"
#include "Screen.h"

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <thread>
#include <vector>

namespace {

int failures = 0;

void check(bool ok, const std::string& what)
{
    printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
    if (!ok)
        failures++;
}

std::vector<uint8_t> readAll(const std::string& path)
{
    std::ifstream in(path, std::ios::binary);
    return std::vector<uint8_t>(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

// Whole answers out of memory, with no ranges of its own, so Fetcher's default cuts them.
class MemoryFetcher final : public Media::Fetcher {
public:
    explicit MemoryFetcher(std::vector<uint8_t> bytes)
        : m_bytes(std::move(bytes))
    {
    }

    Media::Response get(const std::string&, const std::atomic<bool>&) override
    {
        requests++;
        Media::Response response;
        response.status = 200;
        response.body = m_bytes;
        return response;
    }

    int requests { 0 };

private:
    std::vector<uint8_t> m_bytes;
};

struct AudioRun {
    unsigned samples { 0 };
    unsigned pcmFrames { 0 };
    uint32_t sampleRate { 0 };
    uint32_t channels { 0 };
    unsigned skipped { 0 };
    double firstTime { -1 };
    double peak { 0 };
    uint32_t checksum { 0 };
    bool decoded { true };
};

// keepPadding clears each sample's skip counts before it decodes.
AudioRun decodeAudio(Biscotti::Media::File& file, unsigned most = 0, bool keepPadding = false)
{
    AudioRun run;
    Biscotti::Media::AudioDecoder decoder;
    Biscotti::Media::Sample sample;
    std::vector<Biscotti::Media::Pcm> pcm;
    while (file.read(sample)) {
        if (sample.kind != Biscotti::Media::Kind::Audio)
            continue;
        if (run.firstTime < 0)
            run.firstTime = sample.time;
        run.samples++;
        run.skipped += sample.skipStart + sample.skipEnd;
        if (keepPadding)
            sample.skipStart = sample.skipEnd = 0;
        if (!decoder.decode(sample, pcm)) {
            printf("     decode: %s\n", decoder.error().c_str());
            run.decoded = false;
        }
        if (most && run.samples >= most)
            break;
    }
    decoder.flush(pcm);
    for (auto& out : pcm) {
        run.pcmFrames += out.frames;
        run.sampleRate = out.sampleRate;
        run.channels = out.channels;
        for (int16_t value : out.samples) {
            run.peak = std::max(run.peak, std::fabs(value / 32768.0));
            run.checksum = run.checksum * 31 + static_cast<uint16_t>(value);
        }
    }
    return run;
}

void audioFile(const std::string& path, Biscotti::Media::Codec codec, const char* name, unsigned channels = 2)
{
    Biscotti::Media::File file;
    check(file.open(path), std::string(name) + ": opens (" + file.error() + ")");
    printf("     %s\n", file.describe().c_str());
    auto& tracks = file.tracks();
    check(tracks.size() == 1 && tracks[0].kind == Biscotti::Media::Kind::Audio && tracks[0].codec == codec && tracks[0].chosen,
        std::string(name) + ": one chosen audio track of its codec");
    check(file.duration() > 0.5, std::string(name) + ": has a duration");

    AudioRun run = decodeAudio(file);
    check(file.error().empty(), std::string(name) + ": reads to the end (" + file.error() + ")");
    printf("     %u samples, %u PCM frames at %u Hz, %u ch, peak %.3f, checksum %08x\n", run.samples, run.pcmFrames,
        run.sampleRate, run.channels, run.peak, run.checksum);
    check(run.decoded && run.samples > 10, std::string(name) + ": every sample decodes");
    check(run.channels == channels, std::string(name) + ": PCM comes out with " + std::to_string(channels) + " channels");
    double seconds = run.sampleRate ? static_cast<double>(run.pcmFrames) / run.sampleRate : 0;
    check(std::fabs(seconds - file.duration()) < 0.2, std::string(name) + ": PCM covers the duration");
    check(run.peak > 0.01, std::string(name) + ": PCM isn't silent");
    printf("     %u priming and padding samples dropped\n", run.skipped);
    check(file.seek(0), std::string(name) + ": seeks back for the untrimmed decode");
    AudioRun untrimmed = decodeAudio(file, 0, true);
    check(untrimmed.pcmFrames == run.pcmFrames + run.skipped, std::string(name) + ": decode drops exactly the samples' priming and padding");

    double middle = file.duration() / 2;
    check(file.seek(middle), std::string(name) + ": seeks to the middle");
    Biscotti::Media::Sample sample;
    check(file.read(sample) && std::fabs(sample.time - middle) < 0.5, std::string(name) + ": reads from near the middle after the seek");
    check(file.seek(0) && file.read(sample) && sample.time < 0.1, std::string(name) + ": seeks back to the start");
    check(file.seek(middle) && file.seek(std::nan("")) && file.read(sample) && sample.time < 0.1, std::string(name) + ": a NaN seek reads as the start");
}

void fetcherFile(const std::string& path)
{
    Biscotti::Media::File byPath;
    byPath.open(path);
    AudioRun local = decodeAudio(byPath);

    MemoryFetcher fetcher(readAll(path));
    Biscotti::Media::File file;
    check(file.open(fetcher, "http://example.invalid/five-one.m4a"), "fetcher: opens (" + file.error() + ")");
    AudioRun fetched = decodeAudio(file);
    check(file.error().empty(), "fetcher: reads to the end (" + file.error() + ")");
    check(fetched.samples == local.samples && fetched.checksum == local.checksum,
        "fetcher: the same samples and PCM as the path, in " + std::to_string(fetcher.requests) + " requests");
}

bool writeJoined(const std::string& out, const std::string& a, const std::string& b)
{
    std::vector<uint8_t> bytes = readAll(a);
    std::vector<uint8_t> more = readAll(b);
    bytes.insert(bytes.end(), more.begin(), more.end());
    std::ofstream file(out, std::ios::binary);
    file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    return file.good() && !more.empty();
}

// splitUnits: how many units the file's demuxer is known to cut at the wrong place, each of which
// the fake decoder flags once.
void videoFile(const std::string& path, const char* name, unsigned splitUnits)
{
    unsigned fakeFailures = FakeDecoder::failures();
    Biscotti::Media::File file;
    check(file.open(path), std::string(name) + ": opens (" + file.error() + ")");
    printf("     %s\n", file.describe().c_str());
    const Biscotti::Media::Track* video = nullptr;
    bool audio = false;
    for (auto& track : file.tracks()) {
        if (track.kind == Biscotti::Media::Kind::Video && !video)
            video = &track;
        audio |= track.kind == Biscotti::Media::Kind::Audio;
    }
    check(video && video->codec == Biscotti::Media::Codec::H264 && video->width == 1280 && video->height == 720,
        std::string(name) + ": an H.264 1280x720 track");
    check(audio, std::string(name) + ": an audio track");

    Biscotti::Media::VideoDecoder decoder;
    Biscotti::Media::AudioDecoder audioDecoder;
    std::vector<Biscotti::Media::Pcm> pcm;
    Biscotti::Media::Sample sample;
    unsigned videoSamples = 0, audioSamples = 0, full = 0, notNow = 0, failed = 0, frames = 0, changes = 0;
    bool released = false, keyframeAfter = false;
    double lastTime = 0;
    while (file.read(sample)) {
        if (sample.kind == Biscotti::Media::Kind::Audio) {
            audioSamples++;
            if (!audioDecoder.decode(sample, pcm))
                failed++;
            continue;
        }
        videoSamples++;
        lastTime = sample.time;
        // Halfway through, the app gives up the foreground for a moment, the way HOME does.
        if (videoSamples == 40 && !released) {
            Media::HardwareH264::shared().foregroundReleased();
            auto result = decoder.decode(sample);
            notNow += result == Biscotti::Media::VideoDecoder::Result::NotNow;
            Media::HardwareH264::shared().foregroundAcquired();
            released = true;
            continue;
        }
        if (released && !keyframeAfter && sample.keyframe)
            keyframeAfter = true;
        for (int tries = 0; tries < 3; tries++) {
            auto result = decoder.decode(sample);
            if (result == Biscotti::Media::VideoDecoder::Result::Full) {
                full++;
                changes += decoder.present(sample.time);
                Present::VideoFrame frame;
                frames += decoder.source().videoFrame(frame);
                continue;
            }
            failed += result == Biscotti::Media::VideoDecoder::Result::Failed;
            if (result == Biscotti::Media::VideoDecoder::Result::Failed)
                printf("     video: %s\n", decoder.error().c_str());
            break;
        }
        changes += decoder.present(sample.time - 0.1);
        Present::VideoFrame frame;
        frames += decoder.source().videoFrame(frame);
    }
    decoder.drain();
    while (decoder.waiting()) {
        changes += decoder.present(lastTime + 1);
        Present::VideoFrame frame;
        frames += decoder.source().videoFrame(frame);
    }
    printf("     %u video and %u audio samples, %u pictures shown, %u present changes, %u full, %u not now\n", videoSamples,
        audioSamples, decoder.shown(), changes, full, notNow);
    check(file.error().empty(), std::string(name) + ": reads to the end (" + file.error() + ")");
    check(videoSamples > 60 && audioSamples > 20, std::string(name) + ": video and audio samples");
    check(failed == 0, std::string(name) + ": no sample fails");
    check(decoder.hardware(), std::string(name) + ": H.264 goes to the console's decoder");
    check(notNow == 1, std::string(name) + ": a decode during the release is turned down");
    check(decoder.shown() > 20 && frames >= decoder.shown(), std::string(name) + ": pictures reach the screen");
    unsigned flagged = FakeDecoder::failures() - fakeFailures;
    printf("     the fake decoder flagged %u units, %u known to be cut wrong\n", flagged, splitUnits);
    check(flagged == splitUnits, std::string(name) + ": the fake decoder flagged only the units known to be cut wrong");
    decoder.close();
}

// A setup the console's decoder turns down while the app has the foreground, as for a picture past
// the block it set aside, fails the sample, so the caller doesn't try again holding the lease.
void refusedSetup(const std::string& path)
{
    Biscotti::Media::File file;
    Biscotti::Media::Sample sample;
    bool found = file.open(path);
    while (found && (found = file.read(sample)) && (sample.kind != Biscotti::Media::Kind::Video || !sample.keyframe)) { }
    check(found, "refused setup: a keyframe to decode");
    if (!found)
        return;
    Biscotti::Media::VideoDecoder decoder;
    FakeDecoder::setRefuseSetup(true);
    auto result = decoder.decode(sample);
    FakeDecoder::setRefuseSetup(false);
    printf("     refused setup: %s\n", decoder.error().c_str());
    check(result == Biscotti::Media::VideoDecoder::Result::Failed, "refused setup: a setup turned down with the foreground fails");
    decoder.close();
}

// The screen's thread asks for frames while the decode side sets up, decodes, shows and closes
// over and over, so some asks find the lock held and take the picture the screen had. Under
// ThreadSanitizer a read of that picture's slot unlocked against a close is a race.
void framesDuringClose(const std::string& path)
{
    std::vector<Biscotti::Media::Sample> samples;
    Biscotti::Media::File file;
    Biscotti::Media::Sample sample;
    if (file.open(path)) {
        while (samples.size() < 30 && file.read(sample)) {
            if (sample.kind == Biscotti::Media::Kind::Video)
                samples.push_back(sample);
        }
    }
    check(!samples.empty() && samples[0].keyframe, "frames during close: samples from a keyframe on");
    if (samples.empty())
        return;
    Biscotti::Media::VideoDecoder decoder;
    std::atomic<bool> done { false };
    std::atomic<unsigned> asked { 0 };
    std::thread screen([&] {
        while (!done) {
            Present::VideoFrame frame;
            decoder.source().videoFrame(frame);
            asked.fetch_add(1);
            std::this_thread::sleep_for(std::chrono::microseconds(100));
        }
    });
    for (int round = 0; round < 20; round++) {
        for (auto& unit : samples) {
            decoder.decode(unit);
            decoder.present(unit.time);
        }
        decoder.close();
    }
    done = true;
    screen.join();
    printf("     frames during close: %u asks over 20 rounds\n", asked.load());
    check(asked > 0, "frames during close: the screen asked through every round");
}

// MPEG-2 decodes in software into a pool its cleanup gives back. After a reset, the next keyframe
// sets the decoder up again at the same size, and the screen gets nothing until a picture from the
// new pool is shown.
void softwareReset(const std::string& path)
{
    std::vector<Biscotti::Media::Sample> samples;
    Biscotti::Media::File file;
    Biscotti::Media::Sample sample;
    if (file.open(path)) {
        while (samples.size() < 12 && file.read(sample)) {
            if (sample.kind == Biscotti::Media::Kind::Video && (sample.keyframe || !samples.empty()))
                samples.push_back(sample);
        }
    }
    check(!samples.empty() && samples[0].codec == Biscotti::Media::Codec::Mpeg2, "software reset: MPEG-2 samples from a keyframe on");
    if (samples.empty())
        return;
    Biscotti::Media::VideoDecoder decoder;
    Present::VideoFrame frame;
    for (auto& unit : samples) {
        decoder.decode(unit);
        decoder.present(unit.time);
    }
    check(!decoder.hardware() && decoder.source().videoFrame(frame), "software reset: a software picture is on screen");
    decoder.reset();
    auto result = decoder.decode(samples[0]);
    check(result == Biscotti::Media::VideoDecoder::Result::Decoded, "software reset: the keyframe sets the decoder up again");
    check(!decoder.source().videoFrame(frame), "software reset: the picture from the old pool is gone");
    decoder.close();
}

} // namespace

int main(int argc, char** argv)
{
    // --codecs <folder> at the end names make-codec-fixtures.sh's folder, for Opus, Vorbis and FLAC.
    std::string codecs;
    // --mpeg2 <file> after it names make-mpeg2-clips.py's sizes.ts.
    std::string mpeg2;
    if (argc > 3 && !strcmp(argv[argc - 2], "--mpeg2")) {
        mpeg2 = argv[argc - 1];
        argc -= 2;
    }
    if (argc > 3 && !strcmp(argv[argc - 2], "--codecs")) {
        codecs = argv[argc - 1];
        argc -= 2;
    }
    if (argc != 4 && argc != 7) {
        fprintf(stderr, "usage: biscotti-media-test five-one.m4a ac3-tone.m4a scratch-dir [init.mp4 segment.mp4 segment.ts] [--codecs folder]\n");
        return 2;
    }
    std::string scratch = argv[3];
    audioFile(argv[1], Biscotti::Media::Codec::Aac, "aac 5.1");
    audioFile(argv[2], Biscotti::Media::Codec::Ac3, "ac3");
    fetcherFile(argv[1]);
    if (!codecs.empty()) {
        // Off, a file's Opus, Vorbis or FLAC track is one that isn't played.
        unsetenv("PLAYER_AUDIO_FORMATS");
        Biscotti::Media::File off;
        check(!off.open(codecs + "/tone-opus.ogg") || off.tracks().empty() || off.tracks()[0].kind != Biscotti::Media::Kind::Audio,
            "opus: no audio track with PLAYER_AUDIO_FORMATS off");
        setenv("PLAYER_AUDIO_FORMATS", "1", 1);
        audioFile(codecs + "/tone-opus.ogg", Biscotti::Media::Codec::Opus, "opus in ogg", 1);
        audioFile(codecs + "/tone-vorbis.ogg", Biscotti::Media::Codec::Vorbis, "vorbis in ogg");
        audioFile(codecs + "/tone.flac", Biscotti::Media::Codec::Flac, "flac", 1);
        audioFile(codecs + "/tone-opus.mp4", Biscotti::Media::Codec::Opus, "opus in mp4", 1);
        audioFile(codecs + "/tone-flac.mp4", Biscotti::Media::Codec::Flac, "flac in mp4", 1);
    }

    Biscotti::Media::File missing;
    check(!missing.open(scratch + "/no-such-file.mp4") && !missing.error().empty(), "a missing file fails with a reason");

    if (argc == 7) {
        std::string joined = scratch + "/biscotti-media-fmp4.mp4";
        check(writeJoined(joined, argv[4], argv[5]), "fragmented MP4 written");
        videoFile(joined, "fmp4", 0);
        refusedSetup(joined);
        framesDuringClose(joined);
        // A transport stream file goes through avformat, which has no H.264 parser in the sets and cuts
        // some of Twitch's units in two.
        videoFile(argv[6], "ts", 8);
    } else
        printf("skip video: no live samples given\n");
    if (!mpeg2.empty())
        softwareReset(mpeg2);

    if (failures) {
        printf("biscotti-media-test: %d failed\n", failures);
        return 1;
    }
    printf("biscotti-media-test: all passed\n");
    return 0;
}
