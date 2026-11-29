/*
 * A baseline JPEG encoder small enough to link into every app: one quantization table and one pair of
 * Huffman tables each for luma and chroma, the example ones from ITU-T T.81 Annex K, a float DCT
 * straight from its definition, and 16x16 MCUs whose edge pixels repeat to fill the last row and
 * column. libjpeg's own encoder would bring in its 12-bit, 16-bit and lossless paths too.
 */

#include "CommunityJpeg.h"
#include "CommunityFormat.h"

#include <cmath>
#include <cstring>

#ifdef __WIIU__
#include <cairo.h>
#endif

namespace Biscotti {
namespace Community {

#ifdef __WIIU__
namespace {

struct PngStream {
    const uint8_t* bytes;
    size_t size;
    size_t at;
};

cairo_status_t readPng(void* closure, unsigned char* data, unsigned length)
{
    auto& stream = *static_cast<PngStream*>(closure);
    if (length > stream.size - stream.at)
        return CAIRO_STATUS_READ_ERROR;
    memcpy(data, stream.bytes + stream.at, length);
    stream.at += length;
    return CAIRO_STATUS_SUCCESS;
}

bool cairoPng(const uint8_t* bytes, size_t size, Pixels& pixels)
{
    PngStream stream { bytes, size, 0 };
    cairo_surface_t* surface = cairo_image_surface_create_from_png_stream(readPng, &stream);
    bool ok = cairo_surface_status(surface) == CAIRO_STATUS_SUCCESS;
    cairo_format_t format = ok ? cairo_image_surface_get_format(surface) : CAIRO_FORMAT_INVALID;
    // cairo hands back ARGB32 or RGB24, both one native word per pixel; RGB24's top byte is unused.
    ok = ok && (format == CAIRO_FORMAT_ARGB32 || format == CAIRO_FORMAT_RGB24);
    if (ok) {
        cairo_surface_flush(surface);
        int width = cairo_image_surface_get_width(surface);
        int height = cairo_image_surface_get_height(surface);
        int stride = cairo_image_surface_get_stride(surface);
        const unsigned char* data = cairo_image_surface_get_data(surface);
        ok = data && width > 0 && height > 0;
        if (ok) {
            pixels.width = static_cast<unsigned>(width);
            pixels.height = static_cast<unsigned>(height);
            pixels.argb.resize(static_cast<size_t>(width) * height);
            for (int y = 0; y < height; ++y)
                memcpy(&pixels.argb[static_cast<size_t>(y) * width], data + static_cast<size_t>(y) * stride, static_cast<size_t>(width) * 4);
        }
    }
    cairo_surface_destroy(surface);
    return ok;
}

} // namespace

PngDecoder systemPngDecoder()
{
    return cairoPng;
}
#else
PngDecoder systemPngDecoder()
{
    return nullptr;
}
#endif

namespace {

// Natural order index of each zigzag position.
const uint8_t kZigzag[64] = {
    0, 1, 8, 16, 9, 2, 3, 10, 17, 24, 32, 25, 18, 11, 4, 5,
    12, 19, 26, 33, 40, 48, 41, 34, 27, 20, 13, 6, 7, 14, 21, 28,
    35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23, 30, 37, 44, 51,
    58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63,
};

// T.81 Table K.1 and K.2, natural order.
const uint8_t kLumaQuant[64] = {
    16, 11, 10, 16, 24, 40, 51, 61,
    12, 12, 14, 19, 26, 58, 60, 55,
    14, 13, 16, 24, 40, 57, 69, 56,
    14, 17, 22, 29, 51, 87, 80, 62,
    18, 22, 37, 56, 68, 109, 103, 77,
    24, 35, 55, 64, 81, 104, 113, 92,
    49, 64, 78, 87, 103, 121, 120, 101,
    72, 92, 95, 98, 112, 100, 103, 99,
};
const uint8_t kChromaQuant[64] = {
    17, 18, 24, 47, 99, 99, 99, 99,
    18, 21, 26, 66, 99, 99, 99, 99,
    24, 26, 56, 99, 99, 99, 99, 99,
    47, 66, 99, 99, 99, 99, 99, 99,
    99, 99, 99, 99, 99, 99, 99, 99,
    99, 99, 99, 99, 99, 99, 99, 99,
    99, 99, 99, 99, 99, 99, 99, 99,
    99, 99, 99, 99, 99, 99, 99, 99,
};

// T.81 K.3: code counts by length from 1 to 16, then the symbols in code order.
const uint8_t kDcLumaBits[16] = { 0, 1, 5, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0 };
const uint8_t kDcChromaBits[16] = { 0, 3, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0 };
const uint8_t kDcValues[12] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11 };
const uint8_t kAcLumaBits[16] = { 0, 2, 1, 3, 3, 2, 4, 3, 5, 5, 4, 4, 0, 0, 1, 0x7d };
const uint8_t kAcLumaValues[162] = {
    0x01, 0x02, 0x03, 0x00, 0x04, 0x11, 0x05, 0x12, 0x21, 0x31, 0x41, 0x06, 0x13, 0x51, 0x61, 0x07,
    0x22, 0x71, 0x14, 0x32, 0x81, 0x91, 0xa1, 0x08, 0x23, 0x42, 0xb1, 0xc1, 0x15, 0x52, 0xd1, 0xf0,
    0x24, 0x33, 0x62, 0x72, 0x82, 0x09, 0x0a, 0x16, 0x17, 0x18, 0x19, 0x1a, 0x25, 0x26, 0x27, 0x28,
    0x29, 0x2a, 0x34, 0x35, 0x36, 0x37, 0x38, 0x39, 0x3a, 0x43, 0x44, 0x45, 0x46, 0x47, 0x48, 0x49,
    0x4a, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58, 0x59, 0x5a, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68, 0x69,
    0x6a, 0x73, 0x74, 0x75, 0x76, 0x77, 0x78, 0x79, 0x7a, 0x83, 0x84, 0x85, 0x86, 0x87, 0x88, 0x89,
    0x8a, 0x92, 0x93, 0x94, 0x95, 0x96, 0x97, 0x98, 0x99, 0x9a, 0xa2, 0xa3, 0xa4, 0xa5, 0xa6, 0xa7,
    0xa8, 0xa9, 0xaa, 0xb2, 0xb3, 0xb4, 0xb5, 0xb6, 0xb7, 0xb8, 0xb9, 0xba, 0xc2, 0xc3, 0xc4, 0xc5,
    0xc6, 0xc7, 0xc8, 0xc9, 0xca, 0xd2, 0xd3, 0xd4, 0xd5, 0xd6, 0xd7, 0xd8, 0xd9, 0xda, 0xe1, 0xe2,
    0xe3, 0xe4, 0xe5, 0xe6, 0xe7, 0xe8, 0xe9, 0xea, 0xf1, 0xf2, 0xf3, 0xf4, 0xf5, 0xf6, 0xf7, 0xf8,
    0xf9, 0xfa,
};
const uint8_t kAcChromaBits[16] = { 0, 2, 1, 2, 4, 4, 3, 4, 7, 5, 4, 4, 0, 1, 2, 0x77 };
const uint8_t kAcChromaValues[162] = {
    0x00, 0x01, 0x02, 0x03, 0x11, 0x04, 0x05, 0x21, 0x31, 0x06, 0x12, 0x41, 0x51, 0x07, 0x61, 0x71,
    0x13, 0x22, 0x32, 0x81, 0x08, 0x14, 0x42, 0x91, 0xa1, 0xb1, 0xc1, 0x09, 0x23, 0x33, 0x52, 0xf0,
    0x15, 0x62, 0x72, 0xd1, 0x0a, 0x16, 0x24, 0x34, 0xe1, 0x25, 0xf1, 0x17, 0x18, 0x19, 0x1a, 0x26,
    0x27, 0x28, 0x29, 0x2a, 0x35, 0x36, 0x37, 0x38, 0x39, 0x3a, 0x43, 0x44, 0x45, 0x46, 0x47, 0x48,
    0x49, 0x4a, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58, 0x59, 0x5a, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68,
    0x69, 0x6a, 0x73, 0x74, 0x75, 0x76, 0x77, 0x78, 0x79, 0x7a, 0x82, 0x83, 0x84, 0x85, 0x86, 0x87,
    0x88, 0x89, 0x8a, 0x92, 0x93, 0x94, 0x95, 0x96, 0x97, 0x98, 0x99, 0x9a, 0xa2, 0xa3, 0xa4, 0xa5,
    0xa6, 0xa7, 0xa8, 0xa9, 0xaa, 0xb2, 0xb3, 0xb4, 0xb5, 0xb6, 0xb7, 0xb8, 0xb9, 0xba, 0xc2, 0xc3,
    0xc4, 0xc5, 0xc6, 0xc7, 0xc8, 0xc9, 0xca, 0xd2, 0xd3, 0xd4, 0xd5, 0xd6, 0xd7, 0xd8, 0xd9, 0xda,
    0xe2, 0xe3, 0xe4, 0xe5, 0xe6, 0xe7, 0xe8, 0xe9, 0xea, 0xf2, 0xf3, 0xf4, 0xf5, 0xf6, 0xf7, 0xf8,
    0xf9, 0xfa,
};

// Code and length by symbol.
struct Huffman {
    uint16_t code[256];
    uint8_t length[256];
};

void buildHuffman(const uint8_t* bits, const uint8_t* values, Huffman& table)
{
    memset(&table, 0, sizeof(table));
    unsigned code = 0;
    size_t k = 0;
    for (unsigned length = 1; length <= 16; ++length) {
        for (unsigned i = 0; i < bits[length - 1]; ++i, ++k) {
            table.code[values[k]] = static_cast<uint16_t>(code++);
            table.length[values[k]] = static_cast<uint8_t>(length);
        }
        code <<= 1;
    }
}

// Entropy-coded bits, with a 0 stuffed after every 0xFF.
class Writer {
public:
    explicit Writer(std::vector<uint8_t>& out)
        : m_out(out)
    {
    }

    void bits(uint32_t value, unsigned count)
    {
        m_buffer = (m_buffer << count) | (value & ((1u << count) - 1));
        m_count += count;
        while (m_count >= 8) {
            uint8_t byte = static_cast<uint8_t>(m_buffer >> (m_count - 8));
            m_out.push_back(byte);
            if (byte == 0xff)
                m_out.push_back(0);
            m_count -= 8;
        }
        m_buffer &= (1u << m_count) - 1;
    }

    // Fills the last byte with 1 bits.
    void flush()
    {
        if (m_count)
            bits(0x7f, 8 - m_count);
    }

private:
    std::vector<uint8_t>& m_out;
    uint32_t m_buffer { 0 };
    unsigned m_count { 0 };
};

void putWord(std::vector<uint8_t>& out, unsigned word)
{
    out.push_back(static_cast<uint8_t>(word >> 8));
    out.push_back(static_cast<uint8_t>(word));
}

void putHuffman(std::vector<uint8_t>& out, unsigned tableClass, const uint8_t* bits, const uint8_t* values, size_t count)
{
    out.push_back(static_cast<uint8_t>(tableClass));
    out.insert(out.end(), bits, bits + 16);
    out.insert(out.end(), values, values + count);
}

// The bits needed for |value|, and its value bits in that many.
unsigned category(int value)
{
    unsigned magnitude = static_cast<unsigned>(value < 0 ? -value : value);
    unsigned bits = 0;
    while (magnitude) {
        ++bits;
        magnitude >>= 1;
    }
    return bits;
}

void putValue(Writer& writer, int value, unsigned bits)
{
    if (bits)
        writer.bits(static_cast<uint32_t>(value < 0 ? value + (1 << bits) - 1 : value), bits);
}

struct Encoder {
    // cosines[u][x] = C(u) / 2 * cos((2x + 1) u pi / 16), so the 2-D transform is rows then columns.
    float cosines[8][8];
    float lumaScale[64];
    float chromaScale[64];
    uint8_t lumaTable[64];
    uint8_t chromaTable[64];
    Huffman dcLuma, acLuma, dcChroma, acChroma;

    explicit Encoder(int quality)
    {
        for (unsigned u = 0; u < 8; ++u) {
            float scale = u ? 0.5f : 0.5f / std::sqrt(2.0f);
            for (unsigned x = 0; x < 8; ++x)
                cosines[u][x] = scale * std::cos((2 * x + 1) * u * 3.14159265358979f / 16);
        }
        int factor = quality < 50 ? 5000 / quality : 200 - quality * 2;
        for (unsigned i = 0; i < 64; ++i) {
            lumaTable[i] = scaled(kLumaQuant[i], factor);
            chromaTable[i] = scaled(kChromaQuant[i], factor);
            lumaScale[i] = 1.0f / lumaTable[i];
            chromaScale[i] = 1.0f / chromaTable[i];
        }
        buildHuffman(kDcLumaBits, kDcValues, dcLuma);
        buildHuffman(kAcLumaBits, kAcLumaValues, acLuma);
        buildHuffman(kDcChromaBits, kDcValues, dcChroma);
        buildHuffman(kAcChromaBits, kAcChromaValues, acChroma);
    }

    static uint8_t scaled(unsigned base, int factor)
    {
        int value = (static_cast<int>(base) * factor + 50) / 100;
        return static_cast<uint8_t>(value < 1 ? 1 : value > 255 ? 255 : value);
    }

    // One 8x8 block of samples already shifted by -128.
    void block(Writer& writer, const float* samples, const float* scale, int& lastDc, const Huffman& dc, const Huffman& ac) const
    {
        float rows[64];
        for (unsigned y = 0; y < 8; ++y) {
            for (unsigned u = 0; u < 8; ++u) {
                float sum = 0;
                for (unsigned x = 0; x < 8; ++x)
                    sum += cosines[u][x] * samples[y * 8 + x];
                rows[y * 8 + u] = sum;
            }
        }
        int coefficients[64];
        for (unsigned k = 0; k < 64; ++k) {
            unsigned n = kZigzag[k];
            unsigned v = n / 8, u = n % 8;
            float sum = 0;
            for (unsigned y = 0; y < 8; ++y)
                sum += cosines[v][y] * rows[y * 8 + u];
            float quantized = sum * scale[n];
            coefficients[k] = static_cast<int>(quantized < 0 ? quantized - 0.5f : quantized + 0.5f);
        }

        int difference = coefficients[0] - lastDc;
        lastDc = coefficients[0];
        unsigned bits = category(difference);
        writer.bits(dc.code[bits], dc.length[bits]);
        putValue(writer, difference, bits);

        unsigned run = 0;
        for (unsigned k = 1; k < 64; ++k) {
            int value = coefficients[k];
            if (!value) {
                ++run;
                continue;
            }
            for (; run > 15; run -= 16)
                writer.bits(ac.code[0xf0], ac.length[0xf0]);
            bits = category(value);
            unsigned symbol = run << 4 | bits;
            writer.bits(ac.code[symbol], ac.length[symbol]);
            putValue(writer, value, bits);
            run = 0;
        }
        if (run)
            writer.bits(ac.code[0], ac.length[0]);
    }
};

} // namespace

bool isPng(const uint8_t* bytes, size_t size)
{
    static const uint8_t signature[8] = { 0x89, 'P', 'N', 'G', 0x0d, 0x0a, 0x1a, 0x0a };
    return size >= 8 && !memcmp(bytes, signature, 8);
}

bool pngSize(const uint8_t* bytes, size_t size, unsigned& width, unsigned& height)
{
    if (size < 24 || !isPng(bytes, size) || memcmp(bytes + 12, "IHDR", 4))
        return false;
    auto word = [&](size_t at) {
        return static_cast<unsigned>(bytes[at]) << 24 | static_cast<unsigned>(bytes[at + 1]) << 16 | static_cast<unsigned>(bytes[at + 2]) << 8 | bytes[at + 3];
    };
    if (word(8) != 13)
        return false;
    width = word(16);
    height = word(20);
    return true;
}

bool encodeJpeg(const Pixels& pixels, int quality, std::vector<uint8_t>& out)
{
    out.clear();
    unsigned width = pixels.width, height = pixels.height;
    if (!width || !height || width > 65535 || height > 65535 || pixels.argb.size() < static_cast<size_t>(width) * height)
        return false;
    quality = quality < 1 ? 1 : quality > 100 ? 100 : quality;
    Encoder encoder(quality);

    out.reserve(64 * 1024);
    static const uint8_t header[] = {
        0xff, 0xd8,
        0xff, 0xe0, 0x00, 0x10, 'J', 'F', 'I', 'F', 0, 1, 1, 0, 0, 1, 0, 1, 0, 0,
    };
    out.insert(out.end(), header, header + sizeof(header));
    putWord(out, 0xffdb);
    putWord(out, 2 + 65 * 2);
    out.push_back(0);
    for (unsigned k = 0; k < 64; ++k)
        out.push_back(encoder.lumaTable[kZigzag[k]]);
    out.push_back(1);
    for (unsigned k = 0; k < 64; ++k)
        out.push_back(encoder.chromaTable[kZigzag[k]]);
    // Y at 2x2 with table 0, Cb and Cr at 1x1 with table 1.
    putWord(out, 0xffc0);
    putWord(out, 17);
    out.push_back(8);
    putWord(out, height);
    putWord(out, width);
    static const uint8_t components[] = { 3, 1, 0x22, 0, 2, 0x11, 1, 3, 0x11, 1 };
    out.insert(out.end(), components, components + sizeof(components));
    putWord(out, 0xffc4);
    putWord(out, 2 + 2 * (17 + 12) + 2 * (17 + 162));
    putHuffman(out, 0x00, kDcLumaBits, kDcValues, 12);
    putHuffman(out, 0x10, kAcLumaBits, kAcLumaValues, 162);
    putHuffman(out, 0x01, kDcChromaBits, kDcValues, 12);
    putHuffman(out, 0x11, kAcChromaBits, kAcChromaValues, 162);
    static const uint8_t scan[] = { 0xff, 0xda, 0, 12, 3, 1, 0x00, 2, 0x11, 3, 0x11, 0, 63, 0 };
    out.insert(out.end(), scan, scan + sizeof(scan));

    Writer writer(out);
    int dcY = 0, dcCb = 0, dcCr = 0;
    float y[4][64], cb[64], cr[64];
    for (unsigned top = 0; top < height; top += 16) {
        for (unsigned left = 0; left < width; left += 16) {
            memset(cb, 0, sizeof(cb));
            memset(cr, 0, sizeof(cr));
            for (unsigned row = 0; row < 16; ++row) {
                unsigned sy = top + row < height ? top + row : height - 1;
                const uint32_t* line = pixels.argb.data() + static_cast<size_t>(sy) * width;
                for (unsigned column = 0; column < 16; ++column) {
                    unsigned sx = left + column < width ? left + column : width - 1;
                    // Premultiplied, so the color over opaque black is the color as it is.
                    uint32_t pixel = line[sx];
                    float r = static_cast<float>((pixel >> 16) & 0xff);
                    float g = static_cast<float>((pixel >> 8) & 0xff);
                    float b = static_cast<float>(pixel & 0xff);
                    y[(row / 8) * 2 + column / 8][(row % 8) * 8 + column % 8] = 0.299f * r + 0.587f * g + 0.114f * b - 128;
                    unsigned at = (row / 2) * 8 + column / 2;
                    cb[at] += 0.25f * (-0.168736f * r - 0.331264f * g + 0.5f * b);
                    cr[at] += 0.25f * (0.5f * r - 0.418688f * g - 0.081312f * b);
                }
            }
            for (unsigned i = 0; i < 4; ++i)
                encoder.block(writer, y[i], encoder.lumaScale, dcY, encoder.dcLuma, encoder.acLuma);
            encoder.block(writer, cb, encoder.chromaScale, dcCb, encoder.dcChroma, encoder.acChroma);
            encoder.block(writer, cr, encoder.chromaScale, dcCr, encoder.dcChroma, encoder.acChroma);
        }
    }
    writer.flush();
    putWord(out, 0xffd9);
    return true;
}

Chip chipToJpeg(const uint8_t* png, size_t size, PngDecoder decode, size_t target)
{
    Chip chip;
    if (!decode) {
        chip.status = ChipStatus::NoDecoder;
        return chip;
    }
    if (!pngSize(png, size, chip.width, chip.height)) {
        chip.status = ChipStatus::BadPng;
        return chip;
    }
    if (chip.width != 800 || chip.height != 450) {
        chip.status = ChipStatus::WrongSize;
        return chip;
    }
    Pixels pixels;
    if (!decode(png, size, pixels) || pixels.argb.size() < static_cast<size_t>(pixels.width) * pixels.height) {
        chip.status = ChipStatus::BadPng;
        return chip;
    }
    if (pixels.width != 800 || pixels.height != 450) {
        chip.status = ChipStatus::WrongSize;
        return chip;
    }
    chip.status = ChipStatus::OverCap;
    for (int quality = kChipQualityFirst; quality >= kChipQualityLast; quality -= kChipQualityStep) {
        if (!encodeJpeg(pixels, quality, chip.jpeg))
            break;
        if (chip.jpeg.size() <= target) {
            if (!chipJpegOk(chip.jpeg.data(), chip.jpeg.size())) {
                chip.status = ChipStatus::BadJpeg;
                break;
            }
            chip.status = ChipStatus::Converted;
            chip.quality = quality;
            return chip;
        }
    }
    chip.jpeg.clear();
    chip.jpeg.shrink_to_fit();
    return chip;
}

const char* chipStatusNote(ChipStatus status)
{
    switch (status) {
    case ChipStatus::Converted:
        return "converted";
    case ChipStatus::NoDecoder:
        return "no PNG decoder";
    case ChipStatus::BadPng:
        return "not a PNG it can read";
    case ChipStatus::WrongSize:
        return "not 800x450";
    case ChipStatus::OverCap:
        return "over 200 KiB at the lowest quality";
    case ChipStatus::BadJpeg:
        return "encoder's JPEG failed the probe";
    }
    return "";
}

} // namespace Community
} // namespace Biscotti
