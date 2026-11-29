// Runs fragmented MP4 files through Media::Fmp4Demuxer on the Mac and checks what comes out:
//
//   fmp4-test [--chunk N] [--h264 FILE] [--adts FILE] init.mp4 segment...
//
// The files go in as one stream, N bytes at a time when --chunk is given. Each track's samples
// have to follow on from each other with no gap in decode time, and every video keyframe has to
// start with its SPS and PPS. --h264 and --adts write the video as an Annex B stream and the
// audio with ADTS headers, which any decoder on the Mac can play back. Exits 1 on any failure.

#include "Fmp4Demuxer.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <vector>

namespace {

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

struct Counts {
    unsigned samples { 0 };
    unsigned keyframes { 0 };
    size_t largestKeyframe { 0 };
    size_t bytes { 0 };
    int64_t firstDecode { -1 };
    int64_t lastDecode { 0 };
};

// The 7-byte header that lets a raw AAC frame stand on its own.
void writeAdts(FILE* file, const Media::Track& track, const std::vector<uint8_t>& frame)
{
    static const uint32_t rates[] = { 96000, 88200, 64000, 48000, 44100, 32000, 24000, 22050, 16000, 12000, 11025, 8000, 7350 };
    uint32_t rateIndex = 0;
    while (rateIndex < 12 && rates[rateIndex] != track.sampleRate)
        ++rateIndex;
    size_t length = frame.size() + 7;
    uint8_t header[7];
    header[0] = 0xff;
    header[1] = 0xf1;
    header[2] = static_cast<uint8_t>(((track.audioObjectType - 1) & 3) << 6 | rateIndex << 2 | (track.channels >> 2 & 1));
    header[3] = static_cast<uint8_t>((track.channels & 3) << 6 | (length >> 11 & 3));
    header[4] = static_cast<uint8_t>(length >> 3);
    header[5] = static_cast<uint8_t>((length & 7) << 5 | 0x1f);
    header[6] = 0xfc;
    fwrite(header, 1, 7, file);
    fwrite(frame.data(), 1, frame.size(), file);
}

bool startsWithParameterSets(const std::vector<uint8_t>& data)
{
    return data.size() > 4 && !data[0] && !data[1] && !data[2] && data[3] == 1 && (data[4] & 0x1f) == 7;
}

} // namespace

int main(int argc, char** argv)
{
    size_t chunk = 0;
    const char* h264Path = nullptr;
    const char* adtsPath = nullptr;
    std::vector<const char*> inputs;
    for (int index = 1; index < argc; ++index) {
        if (!strcmp(argv[index], "--chunk") && index + 1 < argc)
            chunk = strtoul(argv[++index], nullptr, 10);
        else if (!strcmp(argv[index], "--h264") && index + 1 < argc)
            h264Path = argv[++index];
        else if (!strcmp(argv[index], "--adts") && index + 1 < argc)
            adtsPath = argv[++index];
        else
            inputs.push_back(argv[index]);
    }
    if (inputs.size() < 2) {
        fprintf(stderr, "usage: fmp4-test [--chunk N] [--h264 FILE] [--adts FILE] init.mp4 segment...\n");
        return 2;
    }
    FILE* h264 = h264Path ? fopen(h264Path, "wb") : nullptr;
    FILE* adts = adtsPath ? fopen(adtsPath, "wb") : nullptr;

    bool ok = true;
    std::map<uint32_t, Counts> counts;
    std::map<uint32_t, int64_t> expectedDecode;
    Media::Fmp4Demuxer* demuxerPointer = nullptr;
    Media::Fmp4Demuxer demuxer([&](Media::Sample&& sample) {
        const Media::Track* track = demuxerPointer->track(sample.trackId);
        auto& count = counts[sample.trackId];
        auto expected = expectedDecode.find(sample.trackId);
        if (expected != expectedDecode.end() && expected->second != sample.decodeTime) {
            printf("  track %u: a sample at %lld follows one that ended at %lld\n", sample.trackId,
                static_cast<long long>(sample.decodeTime), static_cast<long long>(expected->second));
            ok = false;
        }
        expectedDecode[sample.trackId] = sample.decodeTime + sample.duration;
        if (count.firstDecode < 0)
            count.firstDecode = sample.decodeTime;
        count.lastDecode = sample.decodeTime + sample.duration;
        ++count.samples;
        count.bytes += sample.data.size();
        if (track && track->kind == Media::TrackKind::Video) {
            if (sample.keyframe) {
                ++count.keyframes;
                count.largestKeyframe = std::max(count.largestKeyframe, sample.data.size());
                if (!startsWithParameterSets(sample.data)) {
                    printf("  a keyframe at %lld doesn't start with an SPS\n", static_cast<long long>(sample.decodeTime));
                    ok = false;
                }
            }
            if (h264)
                fwrite(sample.data.data(), 1, sample.data.size(), h264);
        } else if (track && track->kind == Media::TrackKind::Audio && adts)
            writeAdts(adts, *track, sample.data);
    });
    demuxerPointer = &demuxer;

    for (size_t input = 0; input < inputs.size(); ++input) {
        auto bytes = readFile(inputs[input]);
        if (bytes.empty()) {
            printf("can't read %s\n", inputs[input]);
            return 1;
        }
        auto before = counts;
        size_t step = chunk ? chunk : bytes.size();
        for (size_t at = 0; at < bytes.size(); at += step) {
            if (!demuxer.append(bytes.data() + at, std::min(step, bytes.size() - at))) {
                printf("%s: %s\n", inputs[input], demuxer.error().c_str());
                return 1;
            }
        }
        if (!input) {
            for (auto& track : demuxer.tracks()) {
                if (track.kind == Media::TrackKind::Video) {
                    printf("track %u: video %ux%u, timescale %u, %u-byte NAL lengths, %zu bytes of SPS and PPS\n", track.id,
                        track.width, track.height, track.timescale, track.nalLengthSize, track.parameterSets.size());
                } else if (track.kind == Media::TrackKind::Audio) {
                    printf("track %u: audio, object type %u, %u Hz, %u channels, timescale %u, %zu-byte config\n", track.id,
                        track.audioObjectType, track.sampleRate, track.channels, track.timescale, track.audioConfig.size());
                } else
                    printf("track %u: neither video nor audio\n", track.id);
            }
            continue;
        }
        printf("%s:\n", inputs[input]);
        for (auto& [id, count] : counts) {
            const Media::Track* track = demuxer.track(id);
            Counts previous = before.count(id) ? before[id] : Counts { };
            unsigned samples = count.samples - previous.samples;
            double seconds = track ? static_cast<double>(count.lastDecode - (previous.samples ? previous.lastDecode : count.firstDecode)) / track->timescale : 0;
            if (track && track->kind == Media::TrackKind::Video) {
                printf("  video: %u frames, %u keyframes (largest %zu bytes), %zu bytes, %.3f s, ends at %.3f s\n", samples,
                    count.keyframes - previous.keyframes, count.largestKeyframe, count.bytes - previous.bytes, seconds,
                    static_cast<double>(count.lastDecode) / track->timescale);
            } else if (track) {
                printf("  audio: %u frames, %zu bytes, %.3f s, ends at %.3f s\n", samples, count.bytes - previous.bytes, seconds,
                    static_cast<double>(count.lastDecode) / track->timescale);
            }
        }
    }
    if (h264)
        fclose(h264);
    if (adts)
        fclose(adts);
    printf(ok ? "ok\n" : "FAILED\n");
    return ok ? 0 : 1;
}
