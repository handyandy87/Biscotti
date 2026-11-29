// Mac and CI checks for CommunityFormat: the JPEG probe on made-up headers and the chip encoder's
// own output, the screenshot pairs and byte budgets, the setter choice, search keys and feelings,
// the memo and stamp TGAs, and EXTB round trips through the system zlib.

#include "CommunityFormat.h"
#include "CommunityJpeg.h"
#include "TestPng.h"

#include <cstdio>
#include <string>
#include <vector>
#include <zlib.h>

using namespace Biscotti::Community;
static int failures;

static bool check(bool ok, const char* name, const std::string& detail = { })
{
    printf("%s %s%s%s\n", ok ? "PASS" : "FAIL", name, detail.empty() ? "" : ": ", detail.c_str());
    if (!ok)
        ++failures;
    return ok;
}

// A JPEG's start, an APP0 segment, a frame header and an EOI. Nothing past the header decodes.
static std::vector<uint8_t> jpeg(unsigned width, unsigned height, uint8_t sof = 0xc0, unsigned components = 3, unsigned precision = 8)
{
    std::vector<uint8_t> out = { 0xff, 0xd8, 0xff, 0xe0, 0x00, 0x10, 'J', 'F', 'I', 'F', 0, 1, 1, 0, 0, 1, 0, 1, 0, 0 };
    unsigned length = 8 + 3 * components;
    std::vector<uint8_t> frame = { 0xff, sof, static_cast<uint8_t>(length >> 8), static_cast<uint8_t>(length), static_cast<uint8_t>(precision),
        static_cast<uint8_t>(height >> 8), static_cast<uint8_t>(height), static_cast<uint8_t>(width >> 8), static_cast<uint8_t>(width),
        static_cast<uint8_t>(components) };
    for (unsigned i = 0; i < components; ++i) {
        frame.push_back(static_cast<uint8_t>(i + 1));
        frame.push_back(i ? 0x11 : 0x22);
        frame.push_back(i ? 1 : 0);
    }
    out.insert(out.end(), frame.begin(), frame.end());
    out.push_back(0xff);
    out.push_back(0xd9);
    return out;
}

// A header JPEG padded out to `size` bytes, so the budgets can be hit exactly.
static std::vector<uint8_t> sized(unsigned width, unsigned height, size_t size)
{
    auto out = jpeg(width, height);
    out.resize(size, 0);
    return out;
}

static void probe()
{
    JpegInfo info;
    auto baseline = jpeg(800, 450);
    check(probeJpeg(baseline.data(), baseline.size(), info) == JpegProbe::Ok && info.width == 800 && info.height == 450 && info.precision == 8
            && info.components == 3 && !info.progressive,
        "baseline: width, height, 8-bit, 3 components");
    auto progressive = jpeg(400, 240, 0xc2);
    check(probeJpeg(progressive.data(), progressive.size(), info) == JpegProbe::Ok && info.progressive && info.width == 400, "progressive SOF2");
    auto gray = jpeg(320, 240, 0xc0, 1);
    check(probeJpeg(gray.data(), gray.size(), info) == JpegProbe::Ok && info.components == 1, "grayscale is taken");
    auto cmyk = jpeg(800, 450, 0xc0, 4);
    check(probeJpeg(cmyk.data(), cmyk.size(), info) == JpegProbe::Components, "CMYK and YCCK, 4 components, are refused");
    auto twelve = jpeg(800, 450, 0xc1, 3, 12);
    check(probeJpeg(twelve.data(), twelve.size(), info) == JpegProbe::FrameType, "extended SOF1 is refused");
    auto twelveBaseline = jpeg(800, 450, 0xc0, 3, 12);
    check(probeJpeg(twelveBaseline.data(), twelveBaseline.size(), info) == JpegProbe::Precision, "12-bit is refused");
    auto lossless = jpeg(800, 450, 0xc3);
    check(probeJpeg(lossless.data(), lossless.size(), info) == JpegProbe::FrameType, "lossless SOF3 is refused");
    auto zero = jpeg(800, 0);
    check(probeJpeg(zero.data(), zero.size(), info) == JpegProbe::ZeroSize, "a zero height is refused");

    std::vector<uint8_t> png = { 0x89, 'P', 'N', 'G', 0x0d, 0x0a, 0x1a, 0x0a, 0, 0, 0, 13, 'I', 'H', 'D', 'R' };
    std::vector<uint8_t> bmp = { 'B', 'M', 0x36, 0, 0, 0 };
    std::vector<uint8_t> tga = { 0, 0, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 100, 0, 100, 0, 32, 8 };
    check(probeJpeg(png.data(), png.size(), info) == JpegProbe::NotJpeg && probeJpeg(bmp.data(), bmp.size(), info) == JpegProbe::NotJpeg
            && probeJpeg(tga.data(), tga.size(), info) == JpegProbe::NotJpeg && probeJpeg(nullptr, 0, info) == JpegProbe::NotJpeg,
        "PNG, BMP, TGA and nothing aren't JPEGs");

    // Every cut before the frame header's last byte fails without reading past the end.
    size_t frameEnd = 20 + 2 + 8 + 9;
    bool allCut = true;
    for (size_t size = 2; size < frameEnd; ++size) {
        std::vector<uint8_t> cut(baseline.begin(), baseline.begin() + size);
        JpegProbe result = probeJpeg(cut.data(), cut.size(), info);
        if (result != JpegProbe::Truncated)
            allCut = false;
    }
    check(allCut, "every cut before the frame header ends is Truncated");
    std::vector<uint8_t> lone = { 0xff, 0xd8 };
    check(probeJpeg(lone.data(), lone.size(), info) == JpegProbe::Truncated, "SOI alone is Truncated");

    std::vector<uint8_t> scanFirst = { 0xff, 0xd8, 0xff, 0xda, 0x00, 0x02 };
    check(probeJpeg(scanFirst.data(), scanFirst.size(), info) == JpegProbe::Malformed, "a scan before the frame header");
    std::vector<uint8_t> noMarker = { 0xff, 0xd8, 0x12, 0x34, 0x00, 0x02 };
    check(probeJpeg(noMarker.data(), noMarker.size(), info) == JpegProbe::Malformed, "bytes where a marker goes");
    auto shortFrame = baseline;
    shortFrame[23] = 8 + 3 * 3 - 1;
    check(probeJpeg(shortFrame.data(), shortFrame.size(), info) == JpegProbe::Malformed, "a frame header too short for its components");
    auto longSegment = baseline;
    longSegment[5] = 0xff;
    check(probeJpeg(longSegment.data(), longSegment.size(), info) == JpegProbe::Truncated, "a segment length past the end");
    std::vector<uint8_t> filled = { 0xff, 0xd8, 0xff, 0xff };
    auto rest = jpeg(320, 240);
    filled.insert(filled.end(), rest.begin() + 2, rest.end());
    check(probeJpeg(filled.data(), filled.size(), info) == JpegProbe::Ok && info.width == 320, "fill bytes before a marker");

    unsigned w = 0, h = 0;
    check(jpegSize(progressive.data(), progressive.size(), w, h) && w == 400 && h == 240 && !jpegSize(cmyk.data(), cmyk.size(), w, h),
        "jpegSize is the probe's");
    check(std::string(jpegProbeNote(JpegProbe::Components)) == "neither gray nor color", "notes");
}

static void pairs()
{
    unsigned w = 0, h = 0;
    check(thumbnailDimensions(800, 450, w, h) && w == 171 && h == 96, "800x450 takes 171x96");
    check(thumbnailDimensions(400, 240, w, h) && w == 171 && h == 103, "400x240 takes 171x103");
    check(thumbnailDimensions(320, 240, w, h) && w == 171 && h == 128, "320x240 takes 171x128");
    check(!thumbnailDimensions(450, 800, w, h) && !thumbnailDimensions(1280, 720, w, h) && !thumbnailDimensions(800, 480, w, h),
        "no other main size");

    ScreenshotAttachments out;
    const unsigned mains[][3] = { { 800, 450, 96 }, { 400, 240, 103 }, { 320, 240, 128 } };
    for (auto& main : mains) {
        auto picture = jpeg(main[0], main[1]);
        auto thumbnail = jpeg(171, main[2]);
        std::string name = std::to_string(main[0]) + "x" + std::to_string(main[1]);
        check(buildScreenshotAttachments(picture.data(), picture.size(), thumbnail.data(), thumbnail.size(), out) == AttachmentStatus::Ok
                && out.main == picture.data() && out.thumbnail == thumbnail.data() && out.thumbnailInfo.height == main[2],
            (name + " with its thumbnail").c_str());
        check(buildScreenshotAttachments(picture.data(), picture.size(), nullptr, 0, out) == AttachmentStatus::Ok && !out.thumbnail,
            (name + " with no thumbnail").c_str());
    }
    auto wide = jpeg(800, 450), small = jpeg(400, 240);
    auto thumb96 = jpeg(171, 96), thumb103 = jpeg(171, 103), thumb128 = jpeg(171, 128);
    check(buildScreenshotAttachments(wide.data(), wide.size(), thumb103.data(), thumb103.size(), out) == AttachmentStatus::ThumbnailDimensions
            && buildScreenshotAttachments(small.data(), small.size(), thumb96.data(), thumb96.size(), out) == AttachmentStatus::ThumbnailDimensions
            && buildScreenshotAttachments(wide.data(), wide.size(), thumb128.data(), thumb128.size(), out) == AttachmentStatus::ThumbnailDimensions,
        "mismatched pairs");
    check(!out.main && !out.thumbnail, "a refusal leaves nothing behind");
    auto odd = jpeg(640, 480);
    check(buildScreenshotAttachments(odd.data(), odd.size(), nullptr, 0, out) == AttachmentStatus::MainDimensions, "640x480 is refused");
    check(buildScreenshotAttachments(nullptr, 0, nullptr, 0, out) == AttachmentStatus::Empty, "an empty attachment");
    check(buildScreenshotAttachments(nullptr, 0, thumb96.data(), thumb96.size(), out) == AttachmentStatus::ThumbnailWithoutMain
            && buildScreenshotAttachments(wide.data(), 0, thumb96.data(), thumb96.size(), out) == AttachmentStatus::ThumbnailWithoutMain,
        "a thumbnail without a picture");
    std::vector<uint8_t> png = { 0x89, 'P', 'N', 'G', 0x0d, 0x0a, 0x1a, 0x0a };
    check(buildScreenshotAttachments(png.data(), png.size(), nullptr, 0, out) == AttachmentStatus::MainNotJpeg
            && buildScreenshotAttachments(wide.data(), wide.size(), png.data(), png.size(), out) == AttachmentStatus::ThumbnailNotJpeg,
        "a PNG picture or thumbnail");
    std::vector<uint8_t> cut(wide.begin(), wide.begin() + 24);
    check(buildScreenshotAttachments(cut.data(), cut.size(), nullptr, 0, out) == AttachmentStatus::MainNotJpeg, "a truncated picture");
    check(std::string(attachmentStatusNote(AttachmentStatus::ThumbnailDimensions)) == "thumbnail doesn't match the picture", "notes");
}

static void budgets()
{
    check(screenshotByteSizes(393216, 131072), "393,216 + 131,072 passes");
    check(!screenshotByteSizes(393217, 131072), "393,217 + 131,072 fails");
    check(!screenshotByteSizes(393216, 131073), "393,216 + 131,073 fails");
    check(screenshotByteSizes(524288, 0) && !screenshotByteSizes(524289, 0) && !screenshotByteSizes(0, 0), "524,288 alone passes, 524,289 and 0 fail");
    check(!screenshotByteSizes(SIZE_MAX, 1) && !screenshotByteSizes(1, SIZE_MAX), "no overflow");

    ScreenshotAttachments out;
    auto main = sized(800, 450, 393216);
    auto thumb = sized(171, 96, 131072);
    check(buildScreenshotAttachments(main.data(), main.size(), thumb.data(), thumb.size(), out) == AttachmentStatus::Ok, "393,216 + 131,072 builds");
    auto mainOver = sized(800, 450, 393217);
    check(buildScreenshotAttachments(mainOver.data(), mainOver.size(), thumb.data(), thumb.size(), out) == AttachmentStatus::TotalBytes,
        "one more picture byte is over the total");
    auto thumbOver = sized(171, 96, 131073);
    check(buildScreenshotAttachments(main.data(), main.size(), thumbOver.data(), thumbOver.size(), out) == AttachmentStatus::ThumbnailBytes,
        "one more thumbnail byte is over its cap");
    auto whole = sized(800, 450, 524288);
    check(buildScreenshotAttachments(whole.data(), whole.size(), nullptr, 0, out) == AttachmentStatus::Ok, "524,288 alone builds");
    auto wholeOver = sized(800, 450, 524289);
    check(buildScreenshotAttachments(wholeOver.data(), wholeOver.size(), nullptr, 0, out) == AttachmentStatus::MainBytes, "524,289 is refused");
}

// Stand-ins for the library's two setters, with its null-pointer rule.
static int singleCalls, pairCalls;
static uint32_t fakeSetImage(void*, const uint8_t* image, uint32_t size)
{
    ++singleCalls;
    return image && size ? 0x00000000u : 0xC1106600u;
}
static uint32_t fakeSetPair(void*, const uint8_t* image, uint32_t, const uint8_t* thumbnail, uint32_t)
{
    ++pairCalls;
    return !image != !thumbnail ? 0xC1106600u : 0x00000000u;
}

static void setters()
{
    auto main = jpeg(800, 450), thumb = jpeg(171, 96);
    ScreenshotAttachments one, two;
    buildScreenshotAttachments(main.data(), main.size(), nullptr, 0, one);
    buildScreenshotAttachments(main.data(), main.size(), thumb.data(), thumb.size(), two);
    SetterCall call = setScreenshot(nullptr, one, fakeSetImage, fakeSetPair);
    check(!call.missing && !call.code && singleCalls == 1 && !pairCalls, "one picture uses the two-argument setter");
    call = setScreenshot(nullptr, two, fakeSetImage, fakeSetPair);
    check(!call.missing && !call.code && singleCalls == 1 && pairCalls == 1, "a pair uses the four-argument setter");
    call = setScreenshot(nullptr, two, fakeSetImage, nullptr);
    check(call.missing && singleCalls == 1 && pairCalls == 1, "no pair setter refuses the thumbnail and calls nothing");
    call = setScreenshot(nullptr, one, nullptr, fakeSetPair);
    check(call.missing && pairCalls == 1, "no one-picture setter calls nothing");
    check(fakeSetPair(nullptr, main.data(), 1, nullptr, 0) == 0xC1106600u, "the stand-in answers 0xC1106600 for one null, as the library does");
}

static void textLimits()
{
    check(searchKeyOk(0, 50) && searchKeyOk(4, 0) && !searchKeyOk(5, 1) && !searchKeyOk(0, 51), "search keys: slots 0 to 4, 50 units");
    check(feelingOk(0) && feelingOk(5) && !feelingOk(6), "feelings 0 to 5");
}

static std::vector<uint8_t> pattern(unsigned width, unsigned height)
{
    std::vector<uint8_t> rgba(static_cast<size_t>(width) * height * 4);
    for (unsigned y = 0; y < height; ++y) {
        for (unsigned x = 0; x < width; ++x) {
            uint8_t* p = &rgba[(static_cast<size_t>(y) * width + x) * 4];
            p[0] = static_cast<uint8_t>(x);
            p[1] = static_cast<uint8_t>(y);
            p[2] = static_cast<uint8_t>(x ^ y);
            p[3] = static_cast<uint8_t>(255 - y);
        }
    }
    return rgba;
}

static void tgas()
{
    std::vector<uint8_t> memo;
    auto rgba = pattern(320, 120);
    check(buildMemoTga(rgba.data(), rgba.size(), memo) && memo.size() == 153618, "a memo is 153,618 bytes");
    const uint8_t header[18] = { 0x00, 0x00, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x40, 0x01, 0x78, 0x00, 0x20, 0x08 };
    check(memo.size() >= 18 && std::vector<uint8_t>(memo.begin(), memo.begin() + 18) == std::vector<uint8_t>(header, header + 18), "with the exact header");
    // The first stored pixel is the bottom-left one, BGRA.
    const uint8_t* bottomLeft = &rgba[(119 * 320) * 4];
    check(memo[18] == bottomLeft[2] && memo[19] == bottomLeft[1] && memo[20] == bottomLeft[0] && memo[21] == bottomLeft[3], "bottom up, BGRA");
    const uint8_t* topRight = &rgba[319 * 4];
    check(memo[153614] == topRight[2] && memo[153617] == topRight[3], "the last stored pixel is the top-right one");
    check(memoTgaOk(memo.data(), memo.size()), "memoTgaOk takes it");
    auto footer = memo;
    footer.resize(153644);
    check(memoTgaOk(footer.data(), footer.size()), "a 26-byte footer is taken");
    footer.resize(153645);
    check(!memoTgaOk(footer.data(), footer.size()) && !memoTgaOk(memo.data(), memo.size() - 1), "one byte over or under is refused");
    auto otherHeader = memo;
    otherHeader[17] = 0x28;
    check(!memoTgaOk(otherHeader.data(), otherHeader.size()), "a top-down descriptor is refused");
    check(!buildMemoTga(rgba.data(), rgba.size() - 4, memo), "the wrong pixel count is refused");

    std::vector<uint8_t> small, large;
    auto rgbaSmall = pattern(100, 100), rgbaLarge = pattern(200, 200);
    check(buildStampTga(100, rgbaSmall.data(), rgbaSmall.size(), small) && small.size() == 40018 && small[12] == 100 && small[16] == 32,
        "a 100x100 stamp is 40,018 bytes");
    check(buildStampTga(200, rgbaLarge.data(), rgbaLarge.size(), large) && large.size() == 160018 && large[12] == 200, "a 200x200 stamp is 160,018 bytes");
    check(stampTgaOk(small.data(), small.size()) && stampTgaOk(large.data(), large.size()), "stampTgaOk takes both");
    auto padded = small;
    padded.resize(40044);
    check(stampTgaOk(padded.data(), padded.size()), "40,044 is taken");
    padded.resize(40045);
    check(!stampTgaOk(padded.data(), padded.size()) && !stampTgaOk(small.data(), small.size() - 1), "40,045 and 40,017 aren't");
    padded = large;
    padded.resize(160044);
    check(stampTgaOk(padded.data(), padded.size()), "160,044 is taken");
    padded.resize(160045);
    check(!stampTgaOk(padded.data(), padded.size()), "160,045 isn't");
    auto shallow = small;
    shallow[16] = 24;
    check(!stampTgaOk(shallow.data(), shallow.size()), "24 bits per pixel is refused");
    auto rgbaOdd = pattern(150, 150);
    check(!buildStampTga(150, rgbaOdd.data(), rgbaOdd.size(), small), "150x150 isn't a stamp size");
}

static bool zlibCompress(const uint8_t* bytes, size_t size, std::vector<uint8_t>& out)
{
    uLongf length = compressBound(static_cast<uLong>(size));
    out.resize(length);
    if (compress(out.data(), &length, bytes, static_cast<uLong>(size)) != Z_OK)
        return false;
    out.resize(length);
    return true;
}

static bool zlibInflate(const uint8_t* bytes, size_t size, size_t rawSize, std::vector<uint8_t>& out)
{
    out.resize(rawSize);
    uLongf length = static_cast<uLongf>(rawSize);
    if (uncompress(out.data(), &length, bytes, static_cast<uLong>(size)) != Z_OK || length != rawSize)
        return false;
    return true;
}

static uint32_t be32(const std::vector<uint8_t>& bytes, size_t at)
{
    return static_cast<uint32_t>(bytes[at]) << 24 | static_cast<uint32_t>(bytes[at + 1]) << 16 | static_cast<uint32_t>(bytes[at + 2]) << 8 | bytes[at + 3];
}

static void extb()
{
    std::vector<uint8_t> small, large;
    auto rgbaSmall = pattern(100, 100), rgbaLarge = pattern(200, 200);
    buildStampTga(100, rgbaSmall.data(), rgbaSmall.size(), small);
    buildStampTga(200, rgbaLarge.data(), rgbaLarge.size(), large);

    std::vector<uint8_t> archive;
    check(buildExtb({ small, large, small }, zlibCompress, archive), "three stamps build");
    check(archive.size() > 8 && std::string(archive.begin(), archive.begin() + 4) == "EXTB" && be32(archive, 4) == 3, "EXTB and a big-endian count of 3");
    uint32_t first = be32(archive, 12);
    check(be32(archive, 8) == 0 && be32(archive, 16) == 40018 && archive[8 + 12] == 0x78, "first record: type 0, raw 40,018, a zlib header");
    check(archive[8 + 12 + first] == 0 && archive[8 + 13 + first] == 0 && archive[8 + 14 + first] == 0, "three spare bytes after it");
    size_t second = 8 + first + 15;
    check(be32(archive, second) == 0 && be32(archive, second + 8) == 160018, "the next record starts C + 15 on, not rounded");
    size_t third = second + be32(archive, second + 4) + 15;
    check(third + be32(archive, third + 4) + 15 == archive.size(), "the archive ends after the third record's spare bytes");

    std::vector<ExtbEntry> back;
    check(readExtb(archive.data(), archive.size(), zlibInflate, back) && back.size() == 3 && back[0].bytes == small && back[1].bytes == large
            && back[2].bytes == small && !back[1].type,
        "round trip");
    std::vector<uint8_t> empty;
    check(buildExtb({ }, zlibCompress, empty) && empty.size() == 8 && readExtb(empty.data(), empty.size(), zlibInflate, back) && back.empty(),
        "no stamps is an 8-byte archive");

    // A flat stamp packs small enough for 100 to fit in the 1 MiB work buffer; the test pattern doesn't.
    std::vector<uint8_t> flat, rgbaFlat(100 * 100 * 4, 0x80);
    buildStampTga(100, rgbaFlat.data(), rgbaFlat.size(), flat);
    std::vector<std::vector<uint8_t>> hundred(100, flat), tooMany(101, flat), busy(100, small);
    check(buildExtb(hundred, zlibCompress, archive) && be32(archive, 4) == 100 && archive.size() <= kExtbCapacity, "100 flat stamps");
    check(!buildExtb(tooMany, zlibCompress, archive) && archive.empty(), "101 stamps are refused");
    check(!buildExtb(busy, zlibCompress, archive), "100 busy stamps don't fit in 1 MiB");
    check(!buildExtb({ small }, zlibCompress, archive, 64), "an archive past its capacity is refused");
    auto shallow = small;
    shallow[16] = 24;
    check(!buildExtb({ shallow }, zlibCompress, archive) && !buildExtb({ small }, nullptr, archive), "a bad stamp or no compressor");

    buildExtb({ small }, zlibCompress, archive);
    auto typed = archive;
    typed[11] = 1;
    check(!readExtb(typed.data(), typed.size(), zlibInflate, back), "type 1 isn't read");
    std::vector<uint8_t> cut(archive.begin(), archive.end() - 1);
    check(!readExtb(cut.data(), cut.size(), zlibInflate, back), "a record cut short isn't read");
    auto magic = archive;
    magic[0] = 'X';
    check(!readExtb(magic.data(), magic.size(), zlibInflate, back), "no EXTB, no archive");
}

// The chip helper's output is the probe's: an 800x450 baseline it would set on its own.
static void chip()
{
    auto png = TestPng::write(800, 450, TestPng::chipRgba());
    Chip converted = chipToJpeg(png.data(), png.size(), TestPng::decode);
    JpegInfo info;
    check(converted.status == ChipStatus::Converted && probeJpeg(converted.jpeg.data(), converted.jpeg.size(), info) == JpegProbe::Ok && !info.progressive
            && info.components == 3 && info.width == 800 && info.height == 450,
        "the chip's JPEG passes the probe");
    check(chipJpegOk(converted.jpeg.data(), converted.jpeg.size()), "and chipJpegOk");
    ScreenshotAttachments out;
    check(buildScreenshotAttachments(converted.jpeg.data(), converted.jpeg.size(), nullptr, 0, out) == AttachmentStatus::Ok, "and the attachment check");

    auto progressive = jpeg(800, 450, 0xc2), gray = jpeg(800, 450, 0xc0, 1), smaller = jpeg(400, 240);
    check(!chipJpegOk(progressive.data(), progressive.size()) && !chipJpegOk(gray.data(), gray.size()) && !chipJpegOk(smaller.data(), smaller.size()),
        "chipJpegOk wants baseline 3-component 800x450");
    auto cut = converted.jpeg;
    cut.resize(30);
    check(!chipJpegOk(cut.data(), cut.size()), "a cut chip JPEG fails");
    check(std::string(chipStatusNote(ChipStatus::BadJpeg)) == "encoder's JPEG failed the probe", "the log note");
}

int main()
{
    probe();
    pairs();
    budgets();
    setters();
    textLimits();
    tgas();
    extb();
    chip();
    printf("%s\n", failures ? "community-format-test: FAILED" : "community-format-test: all passed");
    return failures ? 1 : 0;
}
