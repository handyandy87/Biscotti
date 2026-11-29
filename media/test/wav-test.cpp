// audio/Wav.h on WAVs made here: the header, the chunks around the samples, what it turns down, the
// length and the split. Given a file and its length in seconds, it reads that too.
//   wav-test [<wav> <seconds>]

#include "audio/Wav.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

using namespace Media::Audio;

namespace {

int failures = 0;

void check(bool ok, const char* what)
{
    printf("%s %s\n", ok ? "  ok  " : "  FAIL", what);
    if (!ok)
        ++failures;
}

void put16(std::vector<uint8_t>& out, unsigned value)
{
    out.push_back(value & 0xff);
    out.push_back(value >> 8 & 0xff);
}

void put32(std::vector<uint8_t>& out, uint32_t value)
{
    put16(out, value & 0xffff);
    put16(out, value >> 16);
}

void putChunk(std::vector<uint8_t>& out, const char* id, const std::vector<uint8_t>& body)
{
    out.insert(out.end(), id, id + 4);
    put32(out, static_cast<uint32_t>(body.size()));
    out.insert(out.end(), body.begin(), body.end());
    if (body.size() & 1)
        out.push_back(0);
}

struct Shape {
    unsigned format = 1;
    unsigned channels = 2;
    unsigned bits = 16;
    uint32_t rate = 48000;
    uint32_t frames = 4;
    // A LIST chunk of odd length before the fmt chunk, the way some tools write one.
    bool list = false;
    bool fmt = true;
    bool data = true;
};

// A WAV whose frame n is (n * 1000 - 3000, -(n * 1000) + 1) as far as the shape allows.
std::vector<uint8_t> make(const Shape& shape)
{
    std::vector<uint8_t> chunks;
    if (shape.list)
        putChunk(chunks, "LIST", { 'I', 'N', 'F', 'O', 'x' });
    if (shape.fmt) {
        std::vector<uint8_t> fmt;
        put16(fmt, shape.format);
        put16(fmt, shape.channels);
        put32(fmt, shape.rate);
        put32(fmt, shape.rate * shape.channels * shape.bits / 8);
        put16(fmt, shape.channels * shape.bits / 8);
        put16(fmt, shape.bits);
        putChunk(chunks, "fmt ", fmt);
    }
    if (shape.data) {
        std::vector<uint8_t> data;
        for (uint32_t frame = 0; frame < shape.frames; ++frame) {
            for (unsigned channel = 0; channel < shape.channels; ++channel) {
                int value = channel ? -static_cast<int>(frame) * 1000 + 1 : static_cast<int>(frame) * 1000 - 3000;
                for (unsigned byte = 0; byte < shape.bits / 8; ++byte)
                    data.push_back(static_cast<uint16_t>(value) >> (8 * byte) & 0xff);
            }
        }
        putChunk(chunks, "data", data);
    }
    std::vector<uint8_t> file { 'R', 'I', 'F', 'F' };
    put32(file, static_cast<uint32_t>(chunks.size() + 4));
    file.insert(file.end(), { 'W', 'A', 'V', 'E' });
    file.insert(file.end(), chunks.begin(), chunks.end());
    return file;
}

bool parses(const std::vector<uint8_t>& file, Wav& wav, std::string& error)
{
    return parseWav(file.data(), file.size(), wav, error);
}

bool refused(const Shape& shape, const char* expected)
{
    Wav wav;
    std::string error;
    bool ok = !parses(make(shape), wav, error) && error.find(expected) != std::string::npos;
    if (!ok)
        printf("        got \"%s\"\n", error.c_str());
    return ok;
}

} // namespace

int main(int argc, char** argv)
{
    Wav wav;
    std::string error;
    Shape plain;
    plain.frames = 24000;
    check(parses(make(plain), wav, error) && wav.rate == 48000 && wav.frames == 24000, "16-bit stereo PCM: the rate and the frames");
    check(wav.seconds() == 0.5, "the length");

    Shape listed;
    listed.list = true;
    listed.rate = 32000;
    // The samples stay in the file's bytes, so the file outlives the split.
    auto listedFile = make(listed);
    check(parses(listedFile, wav, error) && wav.rate == 32000 && wav.frames == 4, "past an odd-length chunk before fmt");

    std::vector<int16_t> left(4), right(4);
    splitWav(wav, left.data(), right.data());
    check(left[0] == -3000 && left[3] == 0 && right[0] == 1 && right[3] == -2999, "split into left and right, in host order");

    auto file = make(plain);
    file.push_back(0);
    check(parses(file, wav, error) && wav.frames == 24000, "a stray byte after the last chunk");
    file = make(plain);
    file.resize(file.size() - 1);
    check(!parses(file, wav, error) && error.find("past the end") != std::string::npos, "a data chunk cut short");
    check(!parseWav(file.data(), 11, wav, error) && error == "not a RIFF WAVE file", "a file shorter than the header");
    file = make(plain);
    file[8] = 'X';
    check(!parses(file, wav, error) && error == "not a RIFF WAVE file", "RIFF but not WAVE");

    Shape shape;
    shape.channels = 1;
    check(refused(shape, "1 channels, not 2"), "mono");
    shape = Shape { };
    shape.channels = 6;
    check(refused(shape, "6 channels, not 2"), "5.1");
    shape = Shape { };
    shape.bits = 8;
    check(refused(shape, "8-bit samples, not 16"), "8-bit");
    shape = Shape { };
    shape.bits = 24;
    check(refused(shape, "24-bit samples, not 16"), "24-bit");
    shape = Shape { };
    shape.format = 3;
    shape.bits = 32;
    check(refused(shape, "format 0x0003, not PCM"), "float");
    shape = Shape { };
    shape.format = 0xfffe;
    check(refused(shape, "format 0xfffe, not PCM"), "extensible");
    shape = Shape { };
    shape.rate = 0;
    check(refused(shape, "a rate of 0"), "a rate of 0");
    shape = Shape { };
    shape.fmt = false;
    check(refused(shape, "no fmt chunk"), "no fmt chunk");
    shape = Shape { };
    shape.data = false;
    check(refused(shape, "no data chunk"), "no data chunk");
    shape = Shape { };
    shape.frames = 0;
    check(refused(shape, "no samples"), "no samples");

    if (argc == 3) {
        FILE* in = fopen(argv[1], "rb");
        std::vector<uint8_t> bytes;
        if (in) {
            uint8_t buffer[65536];
            size_t got;
            while ((got = fread(buffer, 1, sizeof(buffer), in)) > 0)
                bytes.insert(bytes.end(), buffer, buffer + got);
            fclose(in);
        }
        bool read = parseWav(bytes.data(), bytes.size(), wav, error);
        if (!read)
            printf("        %s: %s\n", argv[1], in ? error.c_str() : "can't open it");
        else
            printf("        %s: %u Hz, %u frames, %.2f s\n", argv[1], wav.rate, wav.frames, wav.seconds());
        check(read && wav.rate == 48000 && std::fabs(wav.seconds() - atof(argv[2])) < 0.005, "the file given, at 48 kHz and its length");
    }

    printf("%s\n", failures ? "wav-test: FAILED" : "wav-test: passed");
    return failures ? 1 : 0;
}
