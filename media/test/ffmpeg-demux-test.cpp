// Runs fragmented MP4 through Media::FfmpegDemuxer on the Mac and checks every sample against what
// Media::Fmp4Demuxer makes of the same bytes:
//
//   ffmpeg-demux-test init.mp4 segment...
//
// FfmpegDemuxer reads the segments three ways: with the init in front of each one, with the init
// only in front of the first, and as one file through a ReadAt that hands back at most 997 bytes
// a read. Each way has to give the same tracks and, track by track, the same samples in the same
// order: data, decode and presentation time, duration and keyframe flag. The file is then sought
// to a keyframe in its second half, and the next video sample has to be that keyframe. An
// audio-only one, such as media/test/eac3-five-one-*.mp4, skips the seek. Exits 1 on any failure.
//
//   ffmpeg-demux-test --sets-on-keyframes file.ts
//
// checks that every H.264 keyframe read from a TS file comes with an SPS and a PPS, also when the
// file has them only on its first one, as media/test/fixtures/annexb/sets-on-first-keyframe.ts does.

#include "FfmpegDemuxer.h"
#include "Fmp4Demuxer.h"

extern "C" {
#include <libavutil/log.h>
}

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <vector>

namespace {

using Samples = std::map<uint32_t, std::vector<Media::Sample>>;

std::vector<uint8_t> readFile(const char* path)
{
    std::vector<uint8_t> bytes;
    FILE* file = fopen(path, "rb");
    if (!file)
        return bytes;
    uint8_t buffer[65536];
    size_t read;
    while ((read = fread(buffer, 1, sizeof(buffer), file)))
        bytes.insert(bytes.end(), buffer, buffer + read);
    fclose(file);
    return bytes;
}

const char* kindName(Media::TrackKind kind)
{
    return kind == Media::TrackKind::Video ? "video" : kind == Media::TrackKind::Audio ? "audio" : "other";
}

bool sameTracks(const char* way, const std::vector<Media::Track>& expected, const std::vector<Media::Track>& got)
{
    if (expected.size() != got.size()) {
        printf("  %s: %zu tracks, not %zu\n", way, got.size(), expected.size());
        return false;
    }
    bool same = true;
    for (auto& want : expected) {
        auto found = std::find_if(got.begin(), got.end(), [&](const Media::Track& track) { return track.id == want.id; });
        if (found == got.end()) {
            printf("  %s: no track %u\n", way, want.id);
            same = false;
            continue;
        }
        auto& track = *found;
        if (track.kind != want.kind || track.timescale != want.timescale || track.width != want.width || track.height != want.height
            || track.nalLengthSize != want.nalLengthSize || track.parameterSets != want.parameterSets
            || track.audioCodec != want.audioCodec || track.audioConfig != want.audioConfig
            || track.audioObjectType != want.audioObjectType || track.sampleRate != want.sampleRate
            || track.channels != want.channels) {
            printf("  %s: track %u differs: %s timescale %u %ux%u nal %u ps %zu %s config %zu aot %u %u Hz %u ch\n", way,
                want.id, kindName(track.kind), track.timescale, track.width, track.height, track.nalLengthSize,
                track.parameterSets.size(), Media::codecName(track.audioCodec), track.audioConfig.size(), track.audioObjectType,
                track.sampleRate, track.channels);
            same = false;
        }
    }
    return same;
}

bool sameSamples(const char* way, const Samples& expected, const Samples& got)
{
    bool same = true;
    for (auto& [id, want] : expected) {
        auto found = got.find(id);
        size_t count = found != got.end() ? found->second.size() : 0;
        if (count != want.size()) {
            printf("  %s: track %u has %zu samples, not %zu\n", way, id, count, want.size());
            same = false;
            continue;
        }
        size_t differ = 0;
        for (size_t index = 0; index < want.size(); ++index) {
            auto& a = want[index];
            auto& b = found->second[index];
            const char* what = a.data != b.data ? "data"
                : a.decodeTime != b.decodeTime ? "decode time"
                : a.presentationTime != b.presentationTime ? "presentation time"
                : a.duration != b.duration ? "duration"
                : a.keyframe != b.keyframe ? "keyframe flag"
                : nullptr;
            if (!what)
                continue;
            if (!differ++) {
                printf("  %s: track %u sample %zu differs first in its %s (%zu bytes, dts %lld pts %lld dur %u key %d; wanted %zu, %lld %lld %u %d)\n",
                    way, id, index, what, b.data.size(), static_cast<long long>(b.decodeTime), static_cast<long long>(b.presentationTime),
                    b.duration, b.keyframe, a.data.size(), static_cast<long long>(a.decodeTime),
                    static_cast<long long>(a.presentationTime), a.duration, a.keyframe);
            }
        }
        if (differ) {
            printf("  %s: track %u: %zu of %zu samples differ\n", way, id, differ, want.size());
            same = false;
        } else
            printf("  %s: track %u: all %zu samples match\n", way, id, want.size());
    }
    for (auto& [id, samples] : got) {
        if (!expected.count(id)) {
            printf("  %s: %zu samples on track %u, which Fmp4Demuxer has none on\n", way, samples.size(), id);
            same = false;
        }
    }
    return same;
}

// The NAL unit types in an Annex B sample.
std::vector<uint8_t> nalTypes(const std::vector<uint8_t>& data)
{
    std::vector<uint8_t> types;
    for (size_t at = 0; at + 3 < data.size(); ++at) {
        if (data[at] == 0 && data[at + 1] == 0 && data[at + 2] == 1) {
            types.push_back(data[at + 3] & 0x1f);
            at += 2;
        }
    }
    return types;
}

// Opens a TS file whose SPS and PPS come only with its first keyframe, and checks every video
// keyframe the demuxer hands out starts with both.
int setsOnKeyframes(const char* path)
{
    std::vector<uint8_t> whole = readFile(path);
    if (whole.empty()) {
        printf("can't read %s\n", path);
        return 1;
    }
    auto readAt = [&](int64_t offset, uint8_t* buffer, size_t size) -> int64_t {
        if (offset >= static_cast<int64_t>(whole.size()))
            return 0;
        size_t count = std::min(size, whole.size() - static_cast<size_t>(offset));
        memcpy(buffer, whole.data() + offset, count);
        return static_cast<int64_t>(count);
    };
    std::vector<Media::Sample> video;
    Media::FfmpegDemuxer file([&](Media::Sample&& sample) { video.push_back(std::move(sample)); }, readAt,
        static_cast<int64_t>(whole.size()), "mpegts");
    if (!file.open()) {
        printf("  %s: %s\n", path, file.error().c_str());
        return 1;
    }
    while (file.next()) { }
    if (!file.error().empty()) {
        printf("  %s: %s\n", path, file.error().c_str());
        return 1;
    }
    size_t keyframes = 0;
    size_t without = 0;
    for (auto& sample : video) {
        if (!sample.keyframe)
            continue;
        ++keyframes;
        auto types = nalTypes(sample.data);
        bool sps = std::find(types.begin(), types.end(), 7) != types.end();
        bool pps = std::find(types.begin(), types.end(), 8) != types.end();
        if (!sps || !pps)
            ++without;
    }
    printf("  %s: %zu samples, %zu keyframes, %zu without SPS and PPS\n", path, video.size(), keyframes, without);
    bool ok = keyframes > 1 && !without;
    printf(ok ? "ok\n" : "FAILED\n");
    return ok ? 0 : 1;
}

} // namespace

int main(int argc, char** argv)
{
    if (argc == 3 && !strcmp(argv[1], "--sets-on-keyframes"))
        return setsOnKeyframes(argv[2]);
    if (argc < 3) {
        fprintf(stderr, "usage: ffmpeg-demux-test init.mp4 segment...\n");
        return 2;
    }
    std::vector<std::vector<uint8_t>> files;
    for (int index = 1; index < argc; ++index) {
        files.push_back(readFile(argv[index]));
        if (files.back().empty()) {
            printf("can't read %s\n", argv[index]);
            return 1;
        }
    }
    auto& init = files[0];
    bool ok = true;
    // avformat tells at info level that a custom AVIOContext has no protocol name.
    av_log_set_level(AV_LOG_WARNING);

    Samples expected;
    Media::Fmp4Demuxer reference([&](Media::Sample&& sample) { expected[sample.trackId].push_back(std::move(sample)); });
    for (auto& file : files) {
        if (!reference.append(file.data(), file.size())) {
            printf("Fmp4Demuxer: %s\n", reference.error().c_str());
            return 1;
        }
    }
    for (auto& [id, samples] : expected) {
        const Media::Track* track = reference.track(id);
        printf("track %u: %s, %zu samples from Fmp4Demuxer\n", id, track ? kindName(track->kind) : "unknown", samples.size());
    }

    for (bool initEachTime : { true, false }) {
        const char* way = initEachTime ? "init before each segment" : "init once";
        Samples got;
        Media::FfmpegDemuxer demuxer([&](Media::Sample&& sample) { got[sample.trackId].push_back(std::move(sample)); });
        for (size_t index = 1; index < files.size(); ++index) {
            if ((initEachTime || index == 1) && !demuxer.append(init.data(), init.size()))
                break;
            if (!demuxer.append(files[index].data(), files[index].size()))
                break;
            demuxer.flush();
        }
        if (!demuxer.error().empty()) {
            printf("  %s: %s\n", way, demuxer.error().c_str());
            ok = false;
            continue;
        }
        ok &= sameTracks(way, reference.tracks(), demuxer.tracks());
        ok &= sameSamples(way, expected, got);
    }

    std::vector<uint8_t> whole;
    for (auto& file : files)
        whole.insert(whole.end(), file.begin(), file.end());
    auto readAt = [&](int64_t offset, uint8_t* buffer, size_t size) -> int64_t {
        if (offset >= static_cast<int64_t>(whole.size()))
            return 0;
        size_t count = std::min({ size, static_cast<size_t>(997), whole.size() - static_cast<size_t>(offset) });
        memcpy(buffer, whole.data() + offset, count);
        return static_cast<int64_t>(count);
    };
    Samples got;
    Media::Sample last;
    Media::FfmpegDemuxer file([&](Media::Sample&& sample) {
        last = sample;
        got[sample.trackId].push_back(std::move(sample));
    }, readAt, static_cast<int64_t>(whole.size()));
    if (!file.open()) {
        printf("  as a file: %s\n", file.error().c_str());
        return 1;
    }
    while (file.next()) { }
    if (!file.error().empty()) {
        printf("  as a file: %s\n", file.error().c_str());
        ok = false;
    } else {
        ok &= sameTracks("as a file", reference.tracks(), file.tracks());
        ok &= sameSamples("as a file", expected, got);
    }

    // The last keyframe, looked for a little after it, has to be where the seek lands.
    const Media::Track* video = nullptr;
    for (auto& track : reference.tracks()) {
        if (track.kind == Media::TrackKind::Video)
            video = &track;
    }
    if (video && file.error().empty()) {
        const Media::Sample* target = nullptr;
        for (auto& sample : expected[video->id]) {
            if (sample.keyframe)
                target = &sample;
        }
        if (target && file.seek(video->id, target->decodeTime + 1)) {
            bool landed = false;
            while (file.next()) {
                if (last.trackId == video->id) {
                    landed = last.decodeTime == target->decodeTime && last.keyframe && last.data == target->data;
                    break;
                }
            }
            printf("  seek to %lld: %s\n", static_cast<long long>(target->decodeTime + 1),
                landed ? "lands on the keyframe before it" : "misses the keyframe before it");
            ok &= landed;
        } else {
            printf("  seek: %s\n", target ? file.error().c_str() : "no keyframe to seek to");
            ok = false;
        }
    }

    printf(ok ? "ok\n" : "FAILED\n");
    return ok ? 0 : 1;
}
