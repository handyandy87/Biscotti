// Decodes the audio of fragmented MP4 files through Media::AacDecoder on the Mac:
//
//   aac-test [--wav FILE] [--reference FILE] init.mp4 segment...
//
// Every frame has to decode to 1024 samples a channel. --wav writes what came out. --reference
// takes a 16-bit WAV of the same audio from another decoder, such as macOS's through afconvert,
// finds where the two line up, since decoders differ in how much of the start they put out, and
// fails if any sample differs by more than 1/256 of full scale. Exits 1 on any failure.

#include "AacDecoder.h"
#include "Fmp4Demuxer.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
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

uint32_t le32(const uint8_t* at)
{
    return at[0] | at[1] << 8 | at[2] << 16 | static_cast<uint32_t>(at[3]) << 24;
}

// The samples of a 16-bit WAV, plain or WAVE_FORMAT_EXTENSIBLE, and its channel count.
bool readWav(const char* path, std::vector<int16_t>& samples, unsigned& channels)
{
    auto bytes = readFile(path);
    if (bytes.size() < 12 || memcmp(bytes.data(), "RIFF", 4) || memcmp(bytes.data() + 8, "WAVE", 4))
        return false;
    channels = 0;
    for (size_t at = 12; at + 8 <= bytes.size();) {
        uint32_t size = le32(&bytes[at + 4]);
        const uint8_t* body = &bytes[at + 8];
        if (size > bytes.size() - at - 8)
            return false;
        if (!memcmp(&bytes[at], "fmt ", 4) && size >= 16) {
            channels = body[2] | body[3] << 8;
            if ((body[14] | body[15] << 8) != 16)
                return false;
        } else if (!memcmp(&bytes[at], "data", 4)) {
            samples.resize(size / 2);
            for (size_t index = 0; index < samples.size(); ++index)
                samples[index] = static_cast<int16_t>(body[index * 2] | body[index * 2 + 1] << 8);
            return channels > 0;
        }
        at += 8 + size + (size & 1);
    }
    return false;
}

void writeWav(const char* path, const std::vector<int16_t>& samples, unsigned channels, unsigned rate)
{
    FILE* file = fopen(path, "wb");
    if (!file)
        return;
    auto le = [&](uint32_t value, int bytes) {
        for (int byte = 0; byte < bytes; ++byte)
            fputc(value >> (8 * byte) & 0xff, file);
    };
    uint32_t dataSize = static_cast<uint32_t>(samples.size() * 2);
    fwrite("RIFF", 1, 4, file);
    le(36 + dataSize, 4);
    fwrite("WAVEfmt ", 1, 8, file);
    le(16, 4);
    le(1, 2);
    le(channels, 2);
    le(rate, 4);
    le(rate * channels * 2, 4);
    le(channels * 2, 2);
    le(16, 2);
    fwrite("data", 1, 4, file);
    le(dataSize, 4);
    for (int16_t sample : samples)
        le(static_cast<uint16_t>(sample), 2);
    fclose(file);
}

} // namespace

int main(int argc, char** argv)
{
    const char* wavPath = nullptr;
    const char* referencePath = nullptr;
    std::vector<const char*> inputs;
    for (int index = 1; index < argc; ++index) {
        if (!strcmp(argv[index], "--wav") && index + 1 < argc)
            wavPath = argv[++index];
        else if (!strcmp(argv[index], "--reference") && index + 1 < argc)
            referencePath = argv[++index];
        else
            inputs.push_back(argv[index]);
    }
    if (inputs.size() < 2) {
        fprintf(stderr, "usage: aac-test [--wav FILE] [--reference FILE] init.mp4 segment...\n");
        return 2;
    }

    Media::AacDecoder decoder;
    std::vector<int16_t> pcm;
    unsigned frames = 0;
    unsigned failures = 0;
    bool opened = false;
    Media::Fmp4Demuxer* demuxerPointer = nullptr;
    Media::Fmp4Demuxer demuxer([&](Media::Sample&& sample) {
        const Media::Track* track = demuxerPointer->track(sample.trackId);
        if (!track || track->kind != Media::TrackKind::Audio)
            return;
        if (!opened) {
            opened = true;
            if (!decoder.open(track->audioConfig)) {
                printf("can't open the decoder: %s\n", decoder.error().c_str());
                exit(1);
            }
        }
        size_t before = pcm.size();
        ++frames;
        if (!decoder.decode(sample.data.data(), sample.data.size(), pcm)) {
            printf("frame %u at %lld: %s\n", frames, static_cast<long long>(sample.decodeTime), decoder.error().c_str());
            ++failures;
        } else if (pcm.size() - before != 1024 * decoder.channels()) {
            printf("frame %u gave %zu samples a channel\n", frames, (pcm.size() - before) / std::max(1u, decoder.channels()));
            ++failures;
        }
    });
    demuxerPointer = &demuxer;
    for (auto* input : inputs) {
        auto bytes = readFile(input);
        if (bytes.empty() || !demuxer.append(bytes.data(), bytes.size())) {
            printf("%s: %s\n", input, bytes.empty() ? "can't read it" : demuxer.error().c_str());
            return 1;
        }
    }
    unsigned channels = std::max(1u, decoder.channels());
    double sum = 0;
    int peak = 0;
    for (int16_t sample : pcm) {
        sum += static_cast<double>(sample) * sample;
        peak = std::max(peak, std::abs(static_cast<int>(sample)));
    }
    printf("%u frames, %u failed, %u Hz, %u channels, %zu samples a channel (%.3f s), rms %.0f, peak %d\n", frames, failures,
        decoder.sampleRate(), channels, pcm.size() / channels, static_cast<double>(pcm.size() / channels) / std::max(1u, decoder.sampleRate()),
        pcm.empty() ? 0.0 : std::sqrt(sum / pcm.size()), peak);
    bool ok = frames && !failures && peak > 0;
    if (wavPath)
        writeWav(wavPath, pcm, channels, decoder.sampleRate());

    if (referencePath) {
        std::vector<int16_t> reference;
        unsigned referenceChannels = 0;
        if (!readWav(referencePath, reference, referenceChannels) || referenceChannels != channels) {
            printf("can't use %s as a reference\n", referencePath);
            return 1;
        }
        // The lag, in sample frames, that lines the reference up with ours best over a second of
        // audio half a second in, looking at every eighth frame.
        long ourFrames = static_cast<long>(pcm.size() / channels);
        long theirFrames = static_cast<long>(reference.size() / channels);
        long bestLag = 0;
        double bestError = -1;
        for (long lag = -4096; lag <= 4096; ++lag) {
            double error = 0;
            long counted = 0;
            for (long frame = 24000; frame < 72000; frame += 8) {
                long theirs = frame + lag;
                if (frame >= ourFrames || theirs < 0 || theirs >= theirFrames)
                    continue;
                for (unsigned channel = 0; channel < channels; ++channel)
                    error += std::abs(pcm[frame * channels + channel] - reference[theirs * channels + channel]);
                ++counted;
            }
            if (counted > 1000 && (bestError < 0 || error / counted < bestError)) {
                bestError = error / counted;
                bestLag = lag;
            }
        }
        int largest = 0;
        double total = 0;
        long compared = 0;
        for (long frame = 0; frame < ourFrames; ++frame) {
            long theirs = frame + bestLag;
            if (theirs < 0 || theirs >= theirFrames)
                continue;
            for (unsigned channel = 0; channel < channels; ++channel) {
                int difference = std::abs(pcm[frame * channels + channel] - reference[theirs * channels + channel]);
                largest = std::max(largest, difference);
                total += difference;
            }
            ++compared;
        }
        printf("against %s: theirs runs %ld frames %s ours, %ld frames compared, mean difference %.2f, largest %d\n", referencePath,
            std::labs(bestLag), bestLag >= 0 ? "ahead of" : "behind", compared, compared ? total / (compared * channels) : 0.0, largest);
        ok = ok && compared > ourFrames / 2 && largest <= 128;
    }
    printf(ok ? "ok\n" : "FAILED\n");
    return ok ? 0 : 1;
}
