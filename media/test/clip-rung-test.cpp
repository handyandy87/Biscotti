// Mac checks for ClipRung.h: which of a clip's renditions fit the console, on the ladders a Twitch
// clip comes in and, when the files are there, on the headers of two real clips.
//   clip-rung-test [clip.mp4...]

#include "ClipRung.h"
#include "H264.h"

#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

using namespace Media;

namespace {

int failures = 0;

void check(bool ok, const char* what)
{
    printf("%s %s\n", ok ? "  ok  " : "  FAIL", what);
    if (!ok)
        ++failures;
}

ClipRung rung(uint32_t height, double frameRate, int reorder = -1)
{
    ClipRung out;
    out.height = height;
    out.width = height * 16 / 9;
    out.frameRate = frameRate;
    out.reorder = reorder;
    return out;
}

uint32_t be32(const uint8_t* at) { return at[0] << 24 | at[1] << 16 | at[2] << 8 | at[3]; }

// The first video track's rung from an MP4's headers: avcC's SPS for the size and reorder depth,
// mdhd's timescale and stts's first delta for the frame rate. False when the file isn't one.
bool rungOfFile(const char* path, ClipRung& out)
{
    std::ifstream file(path, std::ios::binary);
    std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    auto find = [&](const char* tag) -> size_t {
        for (size_t at = 4; at + 4 <= bytes.size(); ++at) {
            if (!memcmp(&bytes[at], tag, 4))
                return at;
        }
        return 0;
    };
    size_t avcC = find("avcC"), mdhd = find("mdhd"), stts = find("stts");
    if (!avcC || !mdhd || !stts || avcC + 12 >= bytes.size())
        return false;
    size_t length = bytes[avcC + 10] << 8 | bytes[avcC + 11];
    H264::SequenceInfo info;
    if (!H264::sequenceInfo(&bytes[avcC + 12], length, info) || !info.parsed)
        return false;
    // Version 0 mdhd: version and flags, two times, then the timescale.
    uint32_t timescale = be32(&bytes[mdhd + 4 + 4 + 8]);
    uint32_t delta = be32(&bytes[stts + 4 + 4 + 4 + 4]);
    out = ClipRung();
    out.width = info.width;
    out.height = info.height;
    out.frameRate = delta ? static_cast<double>(timescale) / delta : 0;
    out.reorder = info.reorder;
    return true;
}

} // namespace

int main(int argc, char** argv)
{
    ClipLimits limits;
    check(limits.maxHeight == 720, "the default limit is 720 lines");

    // A 60 fps broadcast's clip: 1080p60, 720p60, 480p30, 360p30, best first.
    std::vector<ClipRung> sixty = { rung(1080, 60), rung(720, 60), rung(480, 30), rung(360, 30) };
    check(clipRungOver(sixty[0], limits) == "1080 lines, over 720", "1080p60 is over the height, and says so");
    check(clipRungOver(sixty[1], limits).empty(), "720p60 fits, 55 Mpx/s");
    check(clipRungOver(sixty[2], limits).empty() && clipRungOver(sixty[3], limits).empty(), "480p30 and 360p30 fit");
    check(pickClipRung(sixty, limits) == 1, "a 60 fps ladder picks 720p60");
    // A 30 fps broadcast's: 1080p30, 720p30, 480p30, 360p30.
    std::vector<ClipRung> thirty = { rung(1080, 30), rung(720, 30), rung(480, 30), rung(360, 30) };
    check(pickClipRung(thirty, limits) == 1, "a 30 fps ladder picks 720p30");
    check(pickClipRung({ rung(1080, 60), rung(1080, 30) }, limits) == -1, "nothing at or under 720 picks nothing");

    // Order in the list doesn't matter, and the faster of two equal heights wins.
    check(pickClipRung({ rung(360, 30), rung(720, 30), rung(720, 60), rung(480, 30) }, limits) == 2, "720p60 over 720p30");

    // The pixel rate is the second limit: with no height limit, 1080p30 at 62 Mpx/s fits and 1080p60
    // at 124 doesn't.
    ClipLimits open;
    open.maxHeight = 0;
    check(clipRungOver(rung(1080, 30), open).empty(), "with no height limit 1080p30 fits, 62 Mpx/s");
    check(clipRungOver(rung(1080, 60), open) == "124 Mpx/s, over 70", "with no height limit 1080p60 is over the pixel rate");
    ClipLimits none;
    none.maxHeight = 0;
    none.maxPixelRate = 0;
    check(clipRungOver(rung(1080, 60), none).empty(), "no limits takes anything");

    // The rungs of a Twitch ladder under the app's two limits: 70 million a second keeps 1080p30
    // and 720p60 and drops 1080p60 and 900p60, 130 million (TWITCH_1080P60=1) lets 1080p60 and
    // 900p60 in.
    struct Rung {
        uint32_t height;
        double fps;
        bool at70;
        bool at130;
    };
    const Rung table[] = {
        { 1080, 30, true, true },
        { 1080, 60, false, true },
        { 936, 60, false, true },
        { 900, 60, false, true },
        { 720, 60, true, true },
        { 720, 30, true, true },
        { 480, 30, true, true },
    };
    for (const Rung& row : table) {
        ClipLimits seventy;
        seventy.maxHeight = 0;
        ClipLimits wide = seventy;
        wide.maxPixelRate = 130e6;
        std::string name = std::to_string(row.height) + "p" + std::to_string(static_cast<int>(row.fps));
        check(clipRungOver(rung(row.height, row.fps), seventy).empty() == row.at70, (name + " at the default 70 million").c_str());
        check(clipRungOver(rung(row.height, row.fps), wide).empty() == row.at130, (name + " at 130 million").c_str());
    }

    // A frame rate that isn't known counts as 60, a width that isn't known as 16:9.
    ClipRung unknown;
    unknown.height = 720;
    check(clipRungOver(unknown, limits).empty(), "720 lines with no frame rate or width fits");
    check(clipPixelRate(unknown) > 55e6 && clipPixelRate(unknown) < 56e6, "and counts as 720p60");

    // The log's text.
    check(describeClipRung(rung(720, 60, 2)) == "1280x720 at 60 fps, B-frames", "a rung with B-frames");
    check(describeClipRung(rung(720, 60, 0)) == "1280x720 at 60 fps, no B-frames", "a rung without");
    check(describeClipRung(rung(720, 60)) == "1280x720 at 60 fps, reorder unknown", "a rung that doesn't say");

    for (int index = 1; index < argc; ++index) {
        ClipRung found;
        bool read = rungOfFile(argv[index], found);
        printf("%s: %s\n", argv[index], read ? describeClipRung(found).c_str() : "headers not read");
        check(read, "the file's headers read");
        if (read)
            printf("    %s\n", clipRungOver(found, limits).empty() ? "fits" : clipRungOver(found, limits).c_str());
    }
    return failures ? 1 : 0;
}
