// Sizes taken from the data that would land past the end of a buffer: a byte range a playlist
// gives with an end past 64 bits and a whole answer cut to it, and ID3 tags in packed audio whose
// extended header claims more than the tag holds. Built with ASan and UBSan, so a read or an erase
// out of bounds fails the run.

#include "Fetcher.h"
#include "Hls.h"
#include "TsDemuxer.h"

#include <cstdio>
#include <string>
#include <vector>

using namespace Media;

namespace {

int failures = 0;

void check(bool condition, const char* what)
{
    printf("%s: %s\n", condition ? "ok" : "FAILED", what);
    if (!condition)
        ++failures;
}

bool parses(const std::string& lines, Hls::MediaPlaylist& playlist, std::string& error)
{
    std::string text = "#EXTM3U\n#EXT-X-TARGETDURATION:6\n" + lines;
    return Hls::parseMedia(text, "https://example.com/a/media.m3u8", playlist, error);
}

bool parses(const std::string& lines)
{
    Hls::MediaPlaylist playlist;
    std::string error;
    return parses(lines, playlist, error);
}

void ranges()
{
    Hls::MediaPlaylist playlist;
    std::string error;
    check(parses("#EXTINF:6,\n#EXT-X-BYTERANGE:100@200\nseg.ts\n#EXTINF:6,\n#EXT-X-BYTERANGE:50\nseg.ts\n", playlist, error)
            && playlist.segments.size() == 2 && playlist.segments[0].range.offset == 200 && playlist.segments[0].range.length == 100
            && playlist.segments[1].range.offset == 300 && playlist.segments[1].range.length == 50,
        "a range and one that follows on from it");
    playlist = { };
    check(parses("#EXT-X-MAP:URI=\"init.mp4\",BYTERANGE=\"720@0\"\n#EXTINF:6,\nseg.mp4\n", playlist, error)
            && playlist.segments.size() == 1 && playlist.segments[0].initRange.length == 720,
        "a map range");
    check(!parses("#EXTINF:6,\n#EXT-X-BYTERANGE:18446744073709551615@8\nseg.ts\n"), "a range that ends past 64 bits is refused");
    check(!parses("#EXTINF:6,\n#EXT-X-BYTERANGE:18446744073709551616@0\nseg.ts\n"), "a length past 64 bits is refused");
    check(!parses("#EXTINF:6,\n#EXT-X-BYTERANGE:16@18446744073709551616\nseg.ts\n"), "an offset past 64 bits is refused");
    check(!parses("#EXTINF:6,\n#EXT-X-BYTERANGE:-1@0\nseg.ts\n"), "a negative length is refused");
    check(!parses("#EXTINF:6,\n#EXT-X-BYTERANGE:16@-8\nseg.ts\n"), "a negative offset is refused");
    check(!parses("#EXT-X-MAP:URI=\"init.mp4\",BYTERANGE=\"18446744073709551615@1\"\n#EXTINF:6,\nseg.mp4\n"),
        "a map range that ends past 64 bits is refused");
    check(!parses("#EXTINF:6,\n#EXT-X-BYTERANGE:16@18446744073709551600\nseg.ts\n#EXTINF:6,\n#EXT-X-BYTERANGE:16\nseg.ts\n"),
        "a range that follows on past 64 bits is refused");
    playlist = { };
    check(parses("#EXTINF:6,\n#EXT-X-BYTERANGE: 100@ 200\nseg.ts\n#EXTINF:6,\n#EXT-X-BYTERANGE:\t50\nseg.ts\n", playlist, error)
            && playlist.segments.size() == 2 && playlist.segments[0].range.offset == 200 && playlist.segments[0].range.length == 100
            && playlist.segments[1].range.offset == 300 && playlist.segments[1].range.length == 50,
        "spaces and tabs before the numbers are passed over");
    check(!parses("#EXTINF:6,\n#EXT-X-BYTERANGE: -1@0\nseg.ts\n"), "a negative length after a space is still refused");
}

Response whole(size_t size)
{
    Response response;
    response.status = 200;
    for (size_t index = 0; index < size; ++index)
        response.body.push_back(static_cast<uint8_t>(index));
    return response;
}

void cuts()
{
    Response response = whole(16);
    cutRange(response, 4, 8);
    check(response.status == 200 && response.body.size() == 8 && response.body[0] == 4 && response.body[7] == 11, "a whole answer cut to a range");
    response = whole(16);
    cutRange(response, 8, 0);
    check(response.status == 200 && response.body.size() == 8 && response.body[0] == 8, "a whole answer cut from an offset to its end");
    response = whole(16);
    cutRange(response, 8, 18446744073709551615ull);
    check(response.status == 416 && response.body.empty(), "a range whose end wraps is refused, not cut");
    response = whole(16);
    cutRange(response, 17, 1);
    check(response.status == 416 && response.body.empty(), "an offset past the answer is refused");
}

// ADTS frames of silence-sized AAC, 48 kHz stereo, enough for the demuxer to start a segment.
std::vector<uint8_t> adtsFrames()
{
    std::vector<uint8_t> frames;
    for (int count = 0; count < 4; ++count) {
        size_t length = 7 + 16;
        uint8_t header[7] = { 0xff, 0xf1, 0x4c, static_cast<uint8_t>(0x80 | (length >> 11)), static_cast<uint8_t>(length >> 3),
            static_cast<uint8_t>(((length & 7) << 5) | 0x1f), 0xfc };
        frames.insert(frames.end(), header, header + 7);
        frames.insert(frames.end(), 16, 0);
    }
    return frames;
}

std::vector<uint8_t> priv(int64_t time)
{
    static const char kOwner[] = "com.apple.streaming.transportStreamTimestamp";
    std::vector<uint8_t> frame = { 'P', 'R', 'I', 'V', 0, 0, 0, static_cast<uint8_t>(sizeof(kOwner) + 8), 0, 0 };
    frame.insert(frame.end(), kOwner, kOwner + sizeof(kOwner));
    for (int shift = 56; shift >= 0; shift -= 8)
        frame.push_back(static_cast<uint8_t>(time >> shift));
    return frame;
}

// A tag of the given version with an extended header of the given size field and body, then the
// frames, and its size in the header counting both.
std::vector<uint8_t> tag(uint8_t major, uint32_t extendedSize, const std::vector<uint8_t>& extended, const std::vector<uint8_t>& frames)
{
    std::vector<uint8_t> body = { static_cast<uint8_t>(extendedSize >> 24), static_cast<uint8_t>(extendedSize >> 16),
        static_cast<uint8_t>(extendedSize >> 8), static_cast<uint8_t>(extendedSize) };
    body.insert(body.end(), extended.begin(), extended.end());
    body.insert(body.end(), frames.begin(), frames.end());
    size_t size = body.size();
    std::vector<uint8_t> out = { 'I', 'D', '3', major, 0, 0x40, static_cast<uint8_t>((size >> 21) & 0x7f), static_cast<uint8_t>((size >> 14) & 0x7f),
        static_cast<uint8_t>((size >> 7) & 0x7f), static_cast<uint8_t>(size & 0x7f) };
    out.insert(out.end(), body.begin(), body.end());
    return out;
}

// The note the demuxer leaves about the segment's time, empty with none.
std::string packedNote(const std::vector<uint8_t>& head)
{
    std::vector<uint8_t> data = head;
    std::vector<uint8_t> frames = adtsFrames();
    data.insert(data.end(), frames.begin(), frames.end());
    TsDemuxer demuxer([](Sample&&) { }, TsDemuxer::Input::PackedAudio);
    demuxer.append(data.data(), data.size());
    demuxer.flush();
    std::string found;
    for (auto& note : demuxer.takeNotes()) {
        if (note.find("ID3 time") != std::string::npos)
            found = note;
    }
    return found;
}

void id3()
{
    // 90000 ticks is 1 s.
    std::vector<uint8_t> time = priv(90000);
    check(packedNote(tag(3, 6, std::vector<uint8_t>(6, 0), time)).find("ID3 time 1.000 s") != std::string::npos,
        "a v2.3 extended header is skipped to the time");
    // v2.4 counts the size field in, as a syncsafe number.
    check(packedNote(tag(4, 6, std::vector<uint8_t>(2, 0), time)).find("ID3 time 1.000 s") != std::string::npos,
        "a v2.4 extended header is skipped to the time");
    // 14 bytes: the header and a size field claiming 4 GiB less 16. With a 32-bit size_t the
    // offset wrapped back inside the tag before.
    check(packedNote(tag(3, 0xfffffff0, { }, { })).find("): ID3 time") == std::string::npos, "a v2.3 extended header past the tag gives no time");
    check(packedNote(tag(3, 0xfffffffc, { }, time)).find("ID3 time 1.000 s") == std::string::npos,
        "a v2.3 extended header whose size wraps at 32 bits gives no time");
    check(packedNote(tag(4, 0x7f7f7f7f, { }, time)).find("ID3 time 1.000 s") == std::string::npos,
        "a v2.4 extended header past the tag gives no time");
    // All eight bytes set: the 33-bit time is what's left, with no signed overflow.
    check(packedNote(tag(3, 0, { }, priv(-1))).find("ID3 time 95443.718 s") != std::string::npos, "a time with every bit set keeps its low 33 bits");
}

} // namespace

int main()
{
    ranges();
    cuts();
    id3();
    if (failures) {
        printf("%d failed\n", failures);
        return 1;
    }
    printf("media-bounds-test: all passed\n");
    return 0;
}
