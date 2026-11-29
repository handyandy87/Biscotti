// PNGs for the Mac tests, through the system zlib: a writer for 8-bit RGBA pictures, a reader for
// 8-bit RGB and RGBA ones with no interlace that stands in for cairo's on the console, the chip
// picture the tests encode, and a JPEG header reader. Link with -lz.

#pragma once

#include "CommunityJpeg.h"

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include <zlib.h>

namespace TestPng {

using Biscotti::Community::Pixels;

inline void putWord(std::vector<uint8_t>& out, uint32_t word)
{
    for (int shift = 24; shift >= 0; shift -= 8)
        out.push_back(static_cast<uint8_t>(word >> shift));
}

inline void putChunk(std::vector<uint8_t>& out, const char* type, const std::vector<uint8_t>& data)
{
    putWord(out, static_cast<uint32_t>(data.size()));
    size_t start = out.size();
    out.insert(out.end(), type, type + 4);
    out.insert(out.end(), data.begin(), data.end());
    putWord(out, static_cast<uint32_t>(crc32(0, out.data() + start, static_cast<uInt>(out.size() - start))));
}

// rgba is width * height * 4 bytes, row by row.
inline std::vector<uint8_t> write(unsigned width, unsigned height, const std::vector<uint8_t>& rgba)
{
    std::vector<uint8_t> out = { 0x89, 'P', 'N', 'G', 0x0d, 0x0a, 0x1a, 0x0a };
    std::vector<uint8_t> header;
    putWord(header, width);
    putWord(header, height);
    header.insert(header.end(), { 8, 6, 0, 0, 0 });
    putChunk(out, "IHDR", header);
    std::vector<uint8_t> raw;
    raw.reserve(static_cast<size_t>(height) * (width * 4 + 1));
    for (unsigned y = 0; y < height; ++y) {
        raw.push_back(0);
        raw.insert(raw.end(), rgba.begin() + static_cast<size_t>(y) * width * 4, rgba.begin() + static_cast<size_t>(y + 1) * width * 4);
    }
    uLongf packedSize = compressBound(static_cast<uLong>(raw.size()));
    std::vector<uint8_t> packed(packedSize);
    compress2(packed.data(), &packedSize, raw.data(), static_cast<uLong>(raw.size()), 6);
    packed.resize(packedSize);
    putChunk(out, "IDAT", packed);
    putChunk(out, "IEND", { });
    return out;
}

inline int paeth(int a, int b, int c)
{
    int p = a + b - c;
    int pa = abs(p - a), pb = abs(p - b), pc = abs(p - c);
    return pa <= pb && pa <= pc ? a : pb <= pc ? b : c;
}

// A PngDecoder: native ARGB words, alpha premultiplied, the way cairo gives them.
inline bool decode(const uint8_t* bytes, size_t size, Pixels& pixels)
{
    unsigned width = 0, height = 0;
    if (!Biscotti::Community::pngSize(bytes, size, width, height) || !width || !height || width > 4096 || height > 4096)
        return false;
    uint8_t depth = bytes[24], color = bytes[25], interlace = bytes[28];
    if (depth != 8 || (color != 2 && color != 6) || interlace)
        return false;
    unsigned channels = color == 6 ? 4 : 3;
    std::vector<uint8_t> packed;
    bool ended = false;
    for (size_t at = 8; at + 12 <= size;) {
        uint32_t length = static_cast<uint32_t>(bytes[at]) << 24 | bytes[at + 1] << 16 | bytes[at + 2] << 8 | bytes[at + 3];
        if (length > size - at - 12)
            return false;
        if (crc32(0, bytes + at + 4, length + 4) != (static_cast<uint32_t>(bytes[at + 8 + length]) << 24 | bytes[at + 9 + length] << 16 | bytes[at + 10 + length] << 8 | bytes[at + 11 + length]))
            return false;
        if (!memcmp(bytes + at + 4, "IDAT", 4))
            packed.insert(packed.end(), bytes + at + 8, bytes + at + 8 + length);
        if (!memcmp(bytes + at + 4, "IEND", 4)) {
            ended = true;
            break;
        }
        at += 12 + length;
    }
    size_t stride = static_cast<size_t>(width) * channels;
    std::vector<uint8_t> raw(height * (stride + 1));
    uLongf rawSize = static_cast<uLongf>(raw.size());
    if (!ended || uncompress(raw.data(), &rawSize, packed.data(), static_cast<uLong>(packed.size())) != Z_OK || rawSize != raw.size())
        return false;
    std::vector<uint8_t> previous(stride, 0), line(stride);
    pixels.width = width;
    pixels.height = height;
    pixels.argb.assign(static_cast<size_t>(width) * height, 0);
    for (unsigned y = 0; y < height; ++y) {
        const uint8_t* in = raw.data() + y * (stride + 1);
        uint8_t filter = in[0];
        if (filter > 4)
            return false;
        for (size_t i = 0; i < stride; ++i) {
            int a = i >= channels ? line[i - channels] : 0, b = previous[i], c = i >= channels ? previous[i - channels] : 0;
            int predicted = filter == 1 ? a : filter == 2 ? b : filter == 3 ? (a + b) / 2 : filter == 4 ? paeth(a, b, c) : 0;
            line[i] = static_cast<uint8_t>(in[1 + i] + predicted);
        }
        for (unsigned x = 0; x < width; ++x) {
            const uint8_t* p = line.data() + x * channels;
            unsigned alpha = channels == 4 ? p[3] : 255;
            auto mul = [&](uint8_t v) { return (v * alpha + 127) / 255; };
            pixels.argb[static_cast<size_t>(y) * width + x] = alpha << 24 | mul(p[0]) << 16 | mul(p[1]) << 8 | mul(p[2]);
        }
        previous.swap(line);
    }
    return true;
}

// The picture a chip could be: a dark gradient, a square of cover art, bright title and artist bars
// and a half transparent corner.
inline std::vector<uint8_t> chipRgba(unsigned width = 800, unsigned height = 450)
{
    std::vector<uint8_t> rgba(static_cast<size_t>(width) * height * 4);
    for (unsigned y = 0; y < height; ++y) {
        for (unsigned x = 0; x < width; ++x) {
            uint8_t* p = &rgba[(static_cast<size_t>(y) * width + x) * 4];
            p[0] = static_cast<uint8_t>(20 + x * 40 / width);
            p[1] = static_cast<uint8_t>(30 + y * 60 / height);
            p[2] = static_cast<uint8_t>(60 + (x + y) * 50 / (width + height));
            p[3] = 255;
            if (x >= 40 && x < 410 && y >= 40 && y < 410) {
                p[0] = static_cast<uint8_t>((x * 7) ^ (y * 3));
                p[1] = static_cast<uint8_t>(((x / 23) * 40 + (y / 31) * 70) & 0xff);
                p[2] = static_cast<uint8_t>(255 - x / 2);
            }
            if (x >= 450 && x < 760 && ((y >= 120 && y < 160 && (x / 18) % 4 != 3) || (y >= 200 && y < 225 && (x / 14) % 5 != 4)))
                p[0] = p[1] = p[2] = 240;
            if (x >= 700 && y >= 380)
                p[3] = 128;
        }
    }
    return rgba;
}

// What a JPEG's headers say, the parts the chip tests look at.
struct JpegInfo {
    bool soi { false };
    bool eoi { false };
    // The frame marker, 0xc0 for baseline.
    uint8_t sof { 0 };
    unsigned precision { 0 };
    unsigned width { 0 };
    unsigned height { 0 };
    unsigned components { 0 };
    // Each component's sampling byte, 0x22 for 2x2.
    uint8_t sampling[4] { };
    unsigned quantTables { 0 };
    unsigned huffmanTables { 0 };
    bool scan { false };
};

inline JpegInfo readJpeg(const std::vector<uint8_t>& bytes)
{
    JpegInfo info;
    if (bytes.size() < 4 || bytes[0] != 0xff || bytes[1] != 0xd8)
        return info;
    info.soi = true;
    info.eoi = bytes[bytes.size() - 2] == 0xff && bytes.back() == 0xd9;
    size_t at = 2;
    while (at + 4 <= bytes.size() && bytes[at] == 0xff) {
        uint8_t marker = bytes[at + 1];
        size_t length = static_cast<size_t>(bytes[at + 2]) << 8 | bytes[at + 3];
        if (at + 2 + length > bytes.size())
            break;
        const uint8_t* body = bytes.data() + at + 4;
        if (marker == 0xdb)
            info.quantTables += static_cast<unsigned>((length - 2) / 65);
        if (marker == 0xc4) {
            for (size_t i = 0; i + 17 <= length - 2;) {
                unsigned count = 0;
                for (unsigned k = 1; k <= 16; ++k)
                    count += body[i + k];
                i += 17 + count;
                ++info.huffmanTables;
            }
        }
        if (marker >= 0xc0 && marker <= 0xcf && marker != 0xc4 && marker != 0xc8 && marker != 0xcc) {
            info.sof = marker;
            info.precision = body[0];
            info.height = static_cast<unsigned>(body[1]) << 8 | body[2];
            info.width = static_cast<unsigned>(body[3]) << 8 | body[4];
            info.components = body[5];
            for (unsigned c = 0; c < info.components && c < 4; ++c)
                info.sampling[c] = body[6 + c * 3 + 1];
        }
        if (marker == 0xda) {
            info.scan = true;
            break;
        }
        at += 2 + length;
    }
    return info;
}

} // namespace TestPng
