// MPEG-2 video through the real demuxers and FFmpeg's decoder on the software picture path:
//
//   mpeg2-test CLIP_OR_FOLDER...
//
// Mpeg2.cpp's parsing of sequence and picture headers on built bytes. Then each clip (a .ts or .vob
// with an NAME.framemd5 beside it from make-mpeg2-clips.py) goes through FfmpegDemuxer as a file,
// and a .ts through TsDemuxer as HLS sends it too, into SoftwareVideo the way FfmpegBackend drives
// it, ten slots and units in decode order. Every picture out has to have the md5 FFmpeg's own
// decode of the clip gives, in the same order, with the interlaced flag the clip's name says, and
// the times have to step by the frame rate. Then again with every B picture left out before the
// decoder, as the catch-up does: the pictures out are the I and P pictures, each matching its md5
// from the full run. A clip's name starts with its size and scan, 480i, 720p60 or 1080i.
//
// Each clip also plays with a jump: back to the first keyframe from the middle, as a seek does, and
// on from the middle of a GOP to the next keyframe, as a video behind the clock does, with the
// decoder reset between. A .ts plays again with the PTS taken off every other P and B picture's
// PES header, which has to give the same units and times. 422-480i.ts is refused once with a
// reason, and sizes.ts changes size at a keyframe the way FfmpegBackend sets the decoder up again.
// Exits 1 on any failure.

#include "FfmpegDemuxer.h"
#include "FfmpegVideo.h"
#include "Mpeg2.h"
#include "Screen.h"
#include "SoftwareVideo.h"
#include "TsDemuxer.h"
#include "VodReader.h"

extern "C" {
#include <libavutil/md5.h>
}

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <deque>
#include <dirent.h>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

namespace {

int failures = 0;

void check(bool ok, const std::string& what)
{
    printf("  %s %s\n", ok ? "ok  " : "FAIL", what.c_str());
    failures += !ok;
}

using Units = std::vector<Media::VodReader::Unit>;

void headers()
{
    printf("headers\n");
    const uint8_t sequence[] = { 0, 0, 1, 0xb3, 0x2d, 0x01, 0xe0, 0x13, 0xff, 0xff, 0xa0, 0, 0, 1, 0xb5, 0x14, 0x8a, 0, 1, 0, 0, 0, 0, 1, 0xb8, 0, 8, 0 };
    uint32_t width = 0, height = 0;
    check(Media::Mpeg2::pictureSizeIn(sequence, sizeof(sequence), width, height) && width == 720 && height == 480, "a sequence header says 720x480");
    const uint8_t wide[] = { 0, 0, 1, 0xb3, 0x78, 0x04, 0x38, 0x13, 0xff, 0xff, 0xa0 };
    check(Media::Mpeg2::pictureSizeIn(wide, sizeof(wide), width, height) && width == 1920 && height == 1080, "with no extension 1920x1080");
    // The extension's size bits go above the header's 12: 2 more on the width and 1 on the height.
    const uint8_t extended[] = { 0, 0, 1, 0xb3, 0x2d, 0x01, 0xe0, 0x13, 0xff, 0xff, 0xa0, 0, 0, 1, 0xb5, 0x14, 0x81, 0x20, 0, 0 };
    check(Media::Mpeg2::pictureSizeIn(extended, sizeof(extended), width, height) && width == 720 + 2 * 4096 && height == 480 + 4096,
        "the size extension's bits go on the top");
    check(!Media::Mpeg2::pictureSizeIn(sequence, 6, width, height), "a cut-off header isn't read");
    const uint8_t noSequence[] = { 0, 0, 1, 0xb8, 0, 8, 0 };
    check(!Media::Mpeg2::pictureSizeIn(noSequence, sizeof(noSequence), width, height), "no sequence header, no size");

    std::vector<uint8_t> found = Media::Mpeg2::sequenceHeaderIn(sequence, sizeof(sequence));
    check(found.size() == 21 && !memcmp(found.data(), sequence, 21), "the sequence header comes with its extension and stops at the GOP");
    check(Media::Mpeg2::sequenceHeaderIn(noSequence, sizeof(noSequence)).empty(), "none where there's none");

    struct { uint8_t byte; char type; bool reference; } kinds[] = { { 0x08, 'I', true }, { 0x10, 'P', true }, { 0x18, 'B', false }, { 0x20, 'D', true } };
    for (auto& kind : kinds) {
        const uint8_t picture[] = { 0, 0, 1, 0xb8, 0, 8, 0, 0, 0, 1, 0, 0x55, kind.byte, 0xff };
        Media::PictureKind read = Media::Mpeg2::pictureKind(picture, sizeof(picture));
        check(read.found && read.type == kind.type && read.reference == kind.reference, std::string("a ") + kind.type + " picture header says so");
    }
    const uint8_t cut[] = { 0, 0, 1, 0, 0x55 };
    check(!Media::Mpeg2::pictureKind(cut, sizeof(cut)).found, "a cut-off picture header says nothing");
    const uint8_t bad[] = { 0, 0, 1, 0, 0, 0x38 };
    check(!Media::Mpeg2::pictureKind(bad, sizeof(bad)).found, "type 7 isn't a type");
}

std::vector<uint8_t> readFile(const std::string& path)
{
    std::ifstream in(path, std::ios::binary);
    return std::vector<uint8_t>((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

std::vector<std::string> readHashes(const std::string& path)
{
    std::vector<std::string> hashes;
    std::ifstream in(path);
    std::string line;
    while (std::getline(in, line)) {
        if (line.empty() || line[0] == '#')
            continue;
        size_t comma = line.rfind(',');
        std::string hash = line.substr(comma + 1);
        hash.erase(0, hash.find_first_not_of(' '));
        hashes.push_back(hash);
    }
    return hashes;
}

void keepVideo(const Media::Demuxer& demuxer, Media::Sample&& sample, Media::VodReader::Configs& configs, Units& units)
{
    const Media::Track* track = demuxer.track(sample.trackId);
    Media::VodReader::Unit unit;
    if (track && track->kind == Media::TrackKind::Video && Media::VodReader::makeUnit(*track, track->timescale, std::move(sample), configs, unit))
        units.push_back(std::move(unit));
}

bool unitsFromFile(const std::vector<uint8_t>& bytes, Units& units, std::string& error)
{
    Media::VodReader::Configs configs;
    Media::FfmpegDemuxer* self = nullptr;
    auto readAt = [&](int64_t offset, uint8_t* buffer, size_t size) -> int64_t {
        if (offset >= static_cast<int64_t>(bytes.size()))
            return 0;
        size_t count = std::min(size, bytes.size() - static_cast<size_t>(offset));
        memcpy(buffer, bytes.data() + offset, count);
        return static_cast<int64_t>(count);
    };
    Media::FfmpegDemuxer demuxer([&](Media::Sample&& sample) { keepVideo(*self, std::move(sample), configs, units); }, readAt,
        static_cast<int64_t>(bytes.size()), nullptr);
    self = &demuxer;
    if (!demuxer.open()) {
        error = demuxer.error();
        return false;
    }
    while (demuxer.next()) { }
    error = demuxer.error();
    return error.empty();
}

bool unitsFromTs(const std::vector<uint8_t>& bytes, Units& units, std::string& error)
{
    Media::VodReader::Configs configs;
    Media::TsDemuxer* self = nullptr;
    Media::TsDemuxer demuxer([&](Media::Sample&& sample) { keepVideo(*self, std::move(sample), configs, units); });
    self = &demuxer;
    // In pieces as a segment comes off the network, a few packets at a time.
    for (size_t at = 0; at < bytes.size(); at += 188 * 5) {
        if (!demuxer.append(bytes.data() + at, std::min<size_t>(188 * 5, bytes.size() - at)))
            break;
    }
    demuxer.flush();
    error = demuxer.error();
    return error.empty();
}

struct Out {
    std::vector<std::string> hashes;
    std::vector<double> times;
    int interlaced { 0 };
    int topFirst { 0 };
    int left { 0 };
    std::string lastLine;
};

std::string hashOf(const Media::PicturePool::Picture& picture)
{
    std::vector<uint8_t> packed;
    for (auto& plane : picture.planes) {
        for (int row = 0; row < plane.height; ++row)
            packed.insert(packed.end(), plane.data + static_cast<size_t>(row) * plane.pitch, plane.data + static_cast<size_t>(row) * plane.pitch + plane.width);
    }
    uint8_t sum[16];
    av_md5_sum(sum, packed.data(), packed.size());
    char text[33];
    for (int at = 0; at < 16; ++at)
        snprintf(text + at * 2, 3, "%02x", sum[at]);
    return text;
}

constexpr int kSlots = 10;

// The units through SoftwareVideo the way FfmpegBackend hands them in. With jumpAt, the units from
// jumpAt on are left out up to jumpTo, a keyframe, and the decoder is reset there, with what comes
// out after it in after. A keyframe of another size sets the decoder up again at that size.
bool decodeAll(const Units& units, bool leaveOutB, Out& out, size_t jumpAt = SIZE_MAX, size_t jumpTo = 0, Out* after = nullptr)
{
    const Media::VodReader::Unit* first = nullptr;
    for (auto& unit : units) {
        if (unit.keyframe && unit.width) {
            first = &unit;
            break;
        }
    }
    if (!first)
        return false;
    auto codec = Media::FfmpegVideoCodec::make(Media::VideoCodec::Mpeg2);
    if (!codec)
        return false;
    Media::SoftwareVideo video(std::move(codec), [&](const std::string& line) { out.lastLine = line; });
    if (video.setup(static_cast<int>(first->width), static_cast<int>(first->height), kSlots, 1 << 21))
        return false;
    std::deque<int> free;
    for (int slot = 0; slot < kSlots; ++slot)
        free.push_back(slot);
    uint32_t width = first->width;
    uint32_t height = first->height;
    Out* into = &out;
    auto collect = [&] {
        int slot;
        double time;
        while (video.takeOutput(&slot, &time)) {
            const auto& picture = video.pool().at(slot);
            into->hashes.push_back(hashOf(picture));
            into->times.push_back(time);
            into->interlaced += picture.interlaced;
            into->topFirst += picture.topFieldFirst;
            free.push_back(slot);
        }
    };
    bool started = false;
    bool jumped = false;
    for (size_t at = 0; at < units.size(); ++at) {
        if (at == jumpAt && !jumped) {
            jumped = true;
            std::vector<int> given;
            video.reset(given);
            free.insert(free.end(), given.begin(), given.end());
            into = after;
            at = jumpTo;
        }
        const auto& unit = units[at];
        // Nothing before the first keyframe has anything to be predicted from.
        started = started || unit.keyframe;
        if (!started)
            continue;
        if (unit.keyframe && unit.width && (unit.width != width || unit.height != height)) {
            // FfmpegBackend closes the decoder and sets it up again, and what it held back goes.
            width = unit.width;
            height = unit.height;
            if (video.setup(static_cast<int>(width), static_cast<int>(height), kSlots, 1 << 21))
                return false;
            free.clear();
            for (int slot = 0; slot < kSlots; ++slot)
                free.push_back(slot);
        }
        if (leaveOutB && !unit.reference) {
            video.leftOut(unit);
            ++out.left;
            continue;
        }
        if (free.empty())
            return false;
        int slot = free.front();
        free.pop_front();
        int result = video.decode(unit, slot);
        if (result)
            free.push_back(slot);
        // WIIU_DECODER_NO_PICTURE gives the slot back, and anything else under 0 is a failure.
        if (result < 0 && result != WIIU_DECODER_NO_PICTURE)
            return false;
        collect();
    }
    video.flush();
    collect();
    return true;
}

bool endsWith(const std::string& text, const char* suffix)
{
    size_t length = strlen(suffix);
    return text.size() >= length && !text.compare(text.size() - length, length, suffix);
}

// A copy of a transport stream with the PTS and DTS taken off every other P and B picture's PES
// header, the bytes they took left as stuffing, so nothing else moves.
std::vector<uint8_t> withoutSomeTimes(const std::vector<uint8_t>& bytes, int& taken)
{
    std::vector<uint8_t> out = bytes;
    taken = 0;
    int seen = 0;
    for (size_t at = 0; at + 188 <= out.size(); at += 188) {
        uint8_t* packet = out.data() + at;
        if (packet[0] != 0x47 || !(packet[1] & 0x40))
            continue;
        size_t payload = 4;
        if (packet[3] & 0x20)
            payload += 1 + packet[4];
        if (!(packet[3] & 0x10) || payload + 9 > 188)
            continue;
        uint8_t* pes = packet + payload;
        if (pes[0] || pes[1] || pes[2] != 1 || (pes[3] & 0xf0) != 0xe0)
            continue;
        size_t header = 9 + pes[8];
        if (payload + header + 6 > 188)
            continue;
        const uint8_t* picture = pes + header;
        if (picture[0] || picture[1] || picture[2] != 1 || picture[3])
            continue;
        int type = picture[5] >> 3 & 7;
        if (type != 2 && type != 3)
            continue;
        if (seen++ % 2)
            continue;
        int flags = pes[7] >> 6;
        size_t times = flags == 3 ? 10 : flags == 2 ? 5 : 0;
        pes[7] &= 0x3f;
        memset(pes + 9, 0xff, times);
        ++taken;
    }
    return out;
}

// A seek back to the first keyframe from the middle, and a jump on from the middle of a GOP to the
// next keyframe. After the reset only pictures from the keyframe on come out, each the full
// decode's picture at its time, in order, and as many as the full decode has from there.
void jumps(const std::string& label, const Units& units, const Out& full)
{
    std::vector<size_t> keys;
    for (size_t at = 0; at < units.size(); ++at) {
        if (units[at].keyframe)
            keys.push_back(at);
    }
    check(keys.size() >= 2, label + ": " + std::to_string(keys.size()) + " keyframes, two or more for the jumps");
    if (keys.size() < 2)
        return;
    std::map<double, std::string> byTime;
    for (size_t at = 0; at < full.hashes.size(); ++at)
        byTime[full.times[at]] = full.hashes[at];
    struct Jump {
        const char* name;
        size_t from;
        size_t to;
    };
    Jump cases[] = { { "a seek back", keys[1] + 4, keys[0] }, { "a jump on", keys[0] + 5, keys[1] } };
    for (auto& jump : cases) {
        Out before, after;
        bool decoded = decodeAll(units, false, before, jump.from, jump.to, &after);
        double from = units[jump.to].time;
        size_t want = 0;
        for (double time : full.times)
            want += time >= from - 1e-6;
        bool matching = !after.hashes.empty();
        for (size_t at = 0; at < after.hashes.size(); ++at) {
            auto found = byTime.find(after.times[at]);
            matching = matching && after.times[at] >= from - 1e-6 && found != byTime.end() && found->second == after.hashes[at]
                && (!at || after.times[at] > after.times[at - 1]);
        }
        check(decoded && matching && after.hashes.size() == want,
            label + ": " + jump.name + " to " + std::to_string(from) + " s, " + std::to_string(after.hashes.size()) + " pictures after it of "
                + std::to_string(want) + ", in order, each the full decode's");
    }
}

// 4:2:2 is refused at its first keyframe, once, with the reason, and every unit after fails the
// same way without the decoder being set up again. A keyframe that doesn't say so is caught by the
// picture that comes out.
void refusedClip(const std::string& path)
{
    std::vector<uint8_t> bytes = readFile(path);
    check(!bytes.empty(), "the clip is there");
    for (int route = 0; route < 2 && !bytes.empty(); ++route) {
        std::string label = route ? "TsDemuxer" : "FfmpegDemuxer";
        Units units;
        std::string error;
        bool read = route ? unitsFromTs(bytes, units, error) : unitsFromFile(bytes, units, error);
        check(read && !units.empty() && units[0].keyframe, label + " reads the clip" + (read ? "" : ": " + error));
        if (!read || units.empty())
            continue;
        check(Media::Mpeg2::chromaFormatIn(units[0].data.data(), units[0].data.size()) == 2, label + ": the sequence header says 4:2:2");
        for (int hidden = 0; hidden < 2; ++hidden) {
            auto codec = Media::FfmpegVideoCodec::make(Media::VideoCodec::Mpeg2);
            Media::SoftwareVideo video(std::move(codec), nullptr);
            check(!video.setup(static_cast<int>(units[0].width), static_cast<int>(units[0].height), kSlots, 1 << 21), label + ": sets up");
            int failed = 0;
            size_t firstFailure = SIZE_MAX;
            int slot = 0;
            for (size_t at = 0; at < units.size(); ++at) {
                Media::VodReader::Unit unit = units[at];
                // With the keyframe flag off, the header isn't looked at and the decoder has to say.
                if (hidden)
                    unit.keyframe = false;
                int result = video.decode(unit, slot);
                if (result < 0) {
                    ++failed;
                    firstFailure = std::min(firstFailure, at);
                } else if (result == WIIU_DECODER_NO_PICTURE)
                    continue;
                slot = (slot + 1) % kSlots;
            }
            int out = 0;
            int unused;
            double time;
            while (video.takeOutput(&unused, &time))
                ++out;
            const char* reason = video.refused();
            std::string how = hidden ? " from the picture" : " from the header";
            check(reason && std::string(reason).find("4:2:2") != std::string::npos, label + how + ": refused, \"" + (reason ? reason : "") + "\"");
            check(firstFailure == (hidden ? 1u : 0u) && failed == static_cast<int>(units.size() - firstFailure) && !out,
                label + how + ": from unit " + std::to_string(firstFailure) + " on, " + std::to_string(failed) + " of "
                    + std::to_string(units.size()) + " units fail, and no picture comes out");
        }
    }
}

// 480p, then 720p from a keyframe on. Every picture out is the size it was coded at and FFmpeg's own
// decode's picture, in order. The picture the decoder held at the change goes with it, in FFmpeg's
// own decode too.
void sizesClip(const std::string& path)
{
    std::vector<std::string> want = readHashes(path + ".framemd5");
    std::vector<uint8_t> bytes = readFile(path);
    check(!bytes.empty() && !want.empty(), "the clip and its md5 lines are there");
    if (bytes.empty() || want.empty())
        return;
    for (int route = 0; route < 2; ++route) {
        std::string label = route ? "TsDemuxer" : "FfmpegDemuxer";
        Units units;
        std::string error;
        bool read = route ? unitsFromTs(bytes, units, error) : unitsFromFile(bytes, units, error);
        check(read && !units.empty(), label + " reads the clip" + (read ? "" : ": " + error));
        if (!read || units.empty())
            continue;
        size_t change = 0;
        for (size_t at = 1; at < units.size() && !change; ++at) {
            if (units[at].keyframe && units[at].width == 1280 && units[at].height == 720)
                change = at;
        }
        check(units[0].width == 720 && units[0].height == 480 && change, label + ": 720x480, then 1280x720 from unit " + std::to_string(change));
        Out out;
        check(decodeAll(units, false, out), label + ": decodes");
        bool rising = true;
        for (size_t at = 1; at < out.times.size(); ++at)
            rising = rising && out.times[at] > out.times[at - 1];
        check(out.hashes == want && rising, label + ": " + std::to_string(out.hashes.size()) + " pictures, each of the " + std::to_string(want.size()) + " md5 lines, in order");
    }
}

void clip(const std::string& path)
{
    std::string name = path.substr(path.rfind('/') + 1);
    printf("%s\n", name.c_str());
    if (!name.compare(0, 4, "422-")) {
        refusedClip(path);
        return;
    }
    if (!name.compare(0, 5, "sizes")) {
        sizesClip(path);
        return;
    }
    std::vector<std::string> want = readHashes(path + ".framemd5");
    std::vector<uint8_t> bytes = readFile(path);
    check(!bytes.empty() && !want.empty(), "the clip and its md5 lines are there");
    if (bytes.empty() || want.empty())
        return;
    uint32_t width = name.compare(0, 3, "480") == 0 ? 720 : name.compare(0, 3, "720") == 0 ? 1280 : 1920;
    uint32_t height = name.compare(0, 3, "480") == 0 ? 480 : name.compare(0, 3, "720") == 0 ? 720 : 1080;
    bool interlaced = name.find('i') < 5;
    double rate = name.compare(0, 3, "720") == 0 ? 60000.0 / 1001 : 30000.0 / 1001;

    for (int route = 0; route < 2; ++route) {
        if (route && !endsWith(path, ".ts"))
            continue;
        std::string label = route ? "TsDemuxer" : "FfmpegDemuxer";
        Units units;
        std::string error;
        bool read = route ? unitsFromTs(bytes, units, error) : unitsFromFile(bytes, units, error);
        check(read && !units.empty(), label + " reads the clip" + (read ? "" : ": " + error));
        if (!read || units.empty())
            continue;
        int bs = 0, is = 0;
        for (auto& unit : units) {
            bs += unit.pictureType == 'B';
            is += unit.pictureType == 'I';
            if (!unit.pictureType || unit.reference != (unit.pictureType != 'B'))
                bs += 1000000;
        }
        check(bs > 0 && bs < 1000000 && is > 0, label + ": " + std::to_string(units.size()) + " units, " + std::to_string(is) + " I, " + std::to_string(bs) + " B, each with its type");
        check(units[0].keyframe && units[0].width == width && units[0].height == height,
            label + ": the first unit is a keyframe of " + std::to_string(width) + "x" + std::to_string(height) + ", reads "
                + std::to_string(units[0].keyframe) + " " + std::to_string(units[0].width) + "x" + std::to_string(units[0].height));

        Out full;
        check(decodeAll(units, false, full), label + ": decodes");
        check(full.hashes == want, label + ": " + std::to_string(full.hashes.size()) + " pictures, all matching the " + std::to_string(want.size()) + " md5 lines");
        check(full.interlaced == (interlaced ? static_cast<int>(full.hashes.size()) : 0), label + ": the interlaced flag is " + (interlaced ? "set" : "clear") + " on every picture");
        if (interlaced)
            check(full.topFirst == static_cast<int>(full.hashes.size()), label + ": top field first on every picture");
        bool steady = full.times.size() > 2;
        for (size_t at = 1; at < full.times.size(); ++at)
            steady = steady && full.times[at] > full.times[at - 1];
        double spacing = full.times.size() > 1 ? (full.times.back() - full.times.front()) / (full.times.size() - 1) : 0;
        check(steady && std::fabs(spacing * rate - 1) < 0.02, label + ": times rise by " + std::to_string(spacing * 1000) + " ms a picture");
        if (!full.lastLine.empty())
            printf("       %s\n", full.lastLine.c_str());

        Out dropped;
        check(decodeAll(units, true, dropped), label + ": decodes with the B pictures left out");
        std::map<double, std::string> byTime;
        for (size_t at = 0; at < full.hashes.size(); ++at)
            byTime[full.times[at]] = full.hashes[at];
        bool same = true;
        for (size_t at = 0; at < dropped.hashes.size(); ++at) {
            auto found = byTime.find(dropped.times[at]);
            same = same && found != byTime.end() && found->second == dropped.hashes[at];
        }
        check(dropped.left == bs && dropped.hashes.size() + dropped.left == full.hashes.size() && same,
            label + ": " + std::to_string(dropped.left) + " B pictures left out, " + std::to_string(dropped.hashes.size()) + " pictures out, each matching the full decode");
        if (!dropped.lastLine.empty())
            printf("       %s\n", dropped.lastLine.c_str());

        jumps(label, units, full);

        if (!route)
            continue;
        int taken = 0;
        Units untimed;
        bool readUntimed = unitsFromTs(withoutSomeTimes(bytes, taken), untimed, error);
        bool sameUnits = readUntimed && untimed.size() == units.size();
        for (size_t at = 0; sameUnits && at < units.size(); ++at) {
            sameUnits = untimed[at].keyframe == units[at].keyframe && untimed[at].data.size() == units[at].data.size()
                && std::fabs(untimed[at].time - units[at].time) < 1e-6;
        }
        check(taken > 0 && sameUnits, label + ": with " + std::to_string(taken) + " PTS taken off, " + std::to_string(untimed.size()) + " units of "
            + std::to_string(units.size()) + ", each the same picture at the same time");
        Out fromUntimed;
        check(decodeAll(untimed, false, fromUntimed) && fromUntimed.hashes == want, label + ": and they decode to every md5 line");
    }
}

void collect(const std::string& path, std::vector<std::string>& clips)
{
    if (DIR* dir = opendir(path.c_str())) {
        std::vector<std::string> names;
        while (dirent* entry = readdir(dir))
            names.emplace_back(entry->d_name);
        closedir(dir);
        std::sort(names.begin(), names.end());
        for (auto& name : names) {
            if (endsWith(name, ".ts") || endsWith(name, ".vob"))
                clips.push_back(path + "/" + name);
        }
    } else
        clips.push_back(path);
}

} // namespace

int main(int argc, char** argv)
{
    headers();
    std::vector<std::string> clips;
    for (int at = 1; at < argc; ++at)
        collect(argv[at], clips);
    if (argc > 1)
        check(clips.size() > 0, "there are clips to play");
    for (auto& path : clips)
        clip(path);
    printf(failures ? "mpeg2-test: %d failed\n" : "mpeg2-test: ok\n", failures);
    return failures ? 1 : 0;
}
