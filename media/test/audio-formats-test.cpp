// Opus, FLAC and Vorbis from files through FfmpegDemuxer and AudioDecoder, with the switch off and on.
//
//   audio-formats-test <folder made by make-codec-fixtures.sh>
//
// Off, no decoder answers yes and a demuxer reports their tracks as ones that aren't played. On, each
// file has one audio track of the right codec, rate and channels, decodes to 2 s of a 440 Hz tone,
// and seeks to about the middle.

#include "AudioDecoder.h"
#include "FfmpegDemuxer.h"
#include "SupportAnswer.h"

extern "C" {
#include <libavutil/log.h>
}

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

namespace {

int failures = 0;

void check(bool ok, const std::string& what)
{
    if (!ok) {
        printf("FAIL: %s\n", what.c_str());
        ++failures;
    }
}

std::vector<uint8_t> readFile(const std::string& path)
{
    std::vector<uint8_t> bytes;
    if (FILE* file = fopen(path.c_str(), "rb")) {
        uint8_t buffer[65536];
        size_t count;
        while ((count = fread(buffer, 1, sizeof(buffer), file)))
            bytes.insert(bytes.end(), buffer, buffer + count);
        fclose(file);
    }
    return bytes;
}

struct Case {
    const char* file;
    Media::AudioCodec codec;
    uint32_t rate;
    uint32_t channels;
};

const Case kCases[] = {
    { "tone-opus.ogg", Media::AudioCodec::Opus, 48000, 1 },
    { "tone-vorbis.ogg", Media::AudioCodec::Vorbis, 16000, 2 },
    { "tone.flac", Media::AudioCodec::Flac, 16000, 1 },
    { "tone-opus.mp4", Media::AudioCodec::Opus, 48000, 1 },
    { "tone-flac.mp4", Media::AudioCodec::Flac, 16000, 1 },
};

// Opens the file through a ReadAt that hands out short reads, the way a Range fetcher can.
struct Opened {
    std::vector<uint8_t> bytes;
    std::vector<Media::Sample> samples;
    std::unique_ptr<Media::FfmpegDemuxer> demuxer;
};

bool open(Opened& opened, const std::string& path)
{
    opened.bytes = readFile(path);
    if (opened.bytes.empty())
        return false;
    auto readAt = [&opened](int64_t offset, uint8_t* buffer, size_t size) -> int64_t {
        if (offset >= static_cast<int64_t>(opened.bytes.size()))
            return 0;
        size_t count = std::min({ size, static_cast<size_t>(1021), opened.bytes.size() - static_cast<size_t>(offset) });
        memcpy(buffer, opened.bytes.data() + offset, count);
        return static_cast<int64_t>(count);
    };
    opened.demuxer = std::make_unique<Media::FfmpegDemuxer>([&opened](Media::Sample&& sample) { opened.samples.push_back(std::move(sample)); },
        readAt, static_cast<int64_t>(opened.bytes.size()), nullptr);
    return opened.demuxer->open();
}

void off(const std::string& folder)
{
    unsetenv("PLAYER_AUDIO_FORMATS");
    check(!Media::hasDecoder(Media::AudioCodec::Opus) && !Media::hasDecoder(Media::AudioCodec::Flac)
            && !Media::hasDecoder(Media::AudioCodec::Vorbis),
        "off: no decoder answers");
    check(Media::hasDecoder(Media::AudioCodec::Aac) && Media::hasDecoder(Media::AudioCodec::Mp3), "off: the old decoders still answer");
    for (auto& each : kCases) {
        Opened opened;
        if (!open(opened, folder + "/" + each.file)) {
            check(false, std::string("off: ") + each.file + " opens");
            continue;
        }
        bool played = false;
        for (auto& track : opened.demuxer->tracks())
            played |= track.kind == Media::TrackKind::Audio;
        check(!played, std::string("off: ") + each.file + " has no played track");
        auto notes = opened.demuxer->takeNotes();
        check(!notes.empty() && notes[0].find("isn't played") != std::string::npos, std::string("off: ") + each.file + " says it isn't played");
    }
}

void on(const std::string& folder)
{
    setenv("PLAYER_AUDIO_FORMATS", "1", 1);
    check(Media::hasDecoder(Media::AudioCodec::Opus) && Media::hasDecoder(Media::AudioCodec::Flac)
            && Media::hasDecoder(Media::AudioCodec::Vorbis),
        "on: every decoder answers");
    for (auto& each : kCases) {
        std::string name = each.file;
        Opened opened;
        if (!open(opened, folder + "/" + name)) {
            check(false, "on: " + name + " opens: " + (opened.demuxer ? opened.demuxer->error() : "no file"));
            continue;
        }
        auto& tracks = opened.demuxer->tracks();
        check(tracks.size() == 1 && tracks[0].kind == Media::TrackKind::Audio, "on: " + name + " has one audio track");
        if (tracks.empty())
            continue;
        const Media::Track track = tracks[0];
        check(track.audioCodec == each.codec, "on: " + name + " is " + Media::codecName(each.codec));
        check(track.sampleRate == each.rate && track.channels == each.channels, "on: " + name + " rate and channels");
        check(!track.audioConfig.empty(), "on: " + name + " has a config");
        double length = opened.demuxer->duration();
        check(name.find(".mp4") != std::string::npos || std::fabs(length - 2.0) < 0.1, "on: " + name + " is 2 s long");

        Media::AudioDecoder decoder;
        check(decoder.open(track.audioCodec, track.audioConfig, track.sampleRate, track.channels), "on: " + name + " decoder opens: " + decoder.error());
        std::vector<Media::AudioFrame> frames;
        while (opened.demuxer->next()) { }
        check(opened.demuxer->error().empty(), "on: " + name + " reads to the end: " + opened.demuxer->error());
        for (auto& sample : opened.samples)
            check(decoder.decode(sample.data.data(), sample.data.size(), sample.presentationTime, frames, sample.skipStart, sample.skipEnd),
                "on: " + name + " decodes a sample: " + decoder.error());
        decoder.flush(frames);
        size_t count = 0;
        size_t crossings = 0;
        float previous = 0;
        for (auto& frame : frames) {
            for (uint32_t at = 0; at < frame.samples; ++at, ++count) {
                float value = frame.channel(0)[at];
                crossings += previous < 0 && value >= 0;
                previous = value;
            }
        }
        double seconds = static_cast<double>(count) / decoder.sampleRate();
        double hertz = crossings / seconds;
        printf("%s: %zu samples, %.3f s, %.1f Hz\n", name.c_str(), opened.samples.size(), seconds, hertz);
        check(seconds > 1.95 && seconds < 2.05, "on: " + name + " decodes 2 s");
        check(hertz > 425 && hertz < 455, "on: " + name + " decodes 440 Hz");

        // A seek to 1 s lands at or a little before it.
        Opened again;
        if (!open(again, folder + "/" + name))
            continue;
        int64_t middle = static_cast<int64_t>(1.0 * track.timescale);
        check(again.demuxer->seek(track.id, middle), "on: " + name + " seeks: " + again.demuxer->error());
        check(again.demuxer->next() && !again.samples.empty(), "on: " + name + " reads after the seek");
        if (!again.samples.empty()) {
            double at = static_cast<double>(again.samples[0].presentationTime) / track.timescale;
            check(at > 0.5 && at <= 1.05, "on: " + name + " seeks to about 1 s, got " + std::to_string(at));
        }
    }
}

} // namespace

int main(int argc, char** argv)
{
    if (argc != 2) {
        fprintf(stderr, "usage: %s <codec fixtures folder>\n", argv[0]);
        return 2;
    }
    av_log_set_level(AV_LOG_ERROR);
    off(argv[1]);
    on(argv[1]);
    if (failures) {
        printf("%d checks failed\n", failures);
        return 1;
    }
    printf("all Opus, FLAC and Vorbis checks passed\n");
    return 0;
}
