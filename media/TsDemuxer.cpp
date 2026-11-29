// The demuxer in TsDemuxer.h.

#include "TsDemuxer.h"

#include "H264.h"
#include "Mpeg2.h"

#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace Media {

namespace {

constexpr size_t kPacket = 188;
constexpr int64_t kWrap = int64_t(1) << 33;
constexpr uint32_t kClock = 90000;
constexpr uint8_t kStartCode[4] = { 0, 0, 0, 1 };
constexpr uint32_t kAdtsRates[16] = { 96000, 88200, 64000, 48000, 44100, 32000, 24000, 22050, 16000, 12000, 11025, 8000, 7350, 0, 0, 0 };

// Where the start code of the first access unit delimiter in data begins, with the zero in front of
// a four-byte one, or size when there's none. The start code can begin in the last bytes of before,
// which makes the offset negative.
ptrdiff_t delimiterAt(const std::vector<uint8_t>& before, const uint8_t* data, size_t size)
{
    ptrdiff_t first = -static_cast<ptrdiff_t>(std::min<size_t>(before.size(), 3));
    auto byte = [&](ptrdiff_t at) { return at < 0 ? before[before.size() + at] : data[at]; };
    for (ptrdiff_t at = first; at + 3 < static_cast<ptrdiff_t>(size); ++at) {
        if (!byte(at) && !byte(at + 1) && byte(at + 2) == 1 && (byte(at + 3) & 0x1f) == 9)
            return at > first && !byte(at - 1) ? at - 1 : at;
    }
    return static_cast<ptrdiff_t>(size);
}

// What an AC-3 or E-AC-3 sync frame's header says, from A/52's syncinfo and bsi.
struct SyncFrame {
    size_t length { 0 };
    uint32_t rate { 0 };
    uint32_t channels { 0 };
    uint32_t samples { 0 };
    // An E-AC-3 dependent substream, or an independent one other than the first, which both go
    // with the frame in front of them.
    bool follows { false };
};

constexpr size_t kSyncHeader = 8;
constexpr uint32_t kSyncRates[3] = { 48000, 44100, 32000 };
constexpr uint32_t kAc3Rates[19] = { 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 384, 448, 512, 576, 640 };
// Full-bandwidth channels for each acmod.
constexpr uint32_t kAcmodChannels[8] = { 2, 1, 2, 3, 3, 4, 4, 5 };

// Reads the header at data, which has kSyncHeader bytes.
bool syncFrame(const uint8_t* data, SyncFrame& frame)
{
    if (data[0] != 0x0b || data[1] != 0x77)
        return false;
    uint32_t bsid = data[5] >> 3;
    if (bsid <= 10) {
        uint32_t fscod = data[4] >> 6;
        uint32_t code = data[4] & 0x3f;
        if (fscod == 3 || code >= 38)
            return false;
        // The frame's length in 16-bit words, which at 44.1 kHz rounds up for odd codes.
        uint32_t rate = kAc3Rates[code / 2];
        uint32_t words = fscod == 0 ? rate * 2 : fscod == 1 ? rate * 320 / 147 + (code & 1) : rate * 3;
        frame.length = words * 2;
        // bsid 9 and 10 are the half- and quarter-rate forms, with the same 1536 samples a frame.
        frame.rate = kSyncRates[fscod] >> (bsid > 8 ? bsid - 8 : 0);
        frame.samples = 1536;
        frame.follows = false;
        // acmod, then the mix levels only some modes have, then lfeon.
        uint32_t bits = (data[6] << 8) | data[7];
        uint32_t acmod = bits >> 13;
        unsigned at = 3;
        if ((acmod & 1) && acmod != 1)
            at += 2;
        if (acmod & 4)
            at += 2;
        if (acmod == 2)
            at += 2;
        frame.channels = kAcmodChannels[acmod] + ((bits >> (15 - at)) & 1);
        return true;
    }
    if (bsid > 16)
        return false;
    uint32_t type = data[2] >> 6;
    if (type == 3)
        return false;
    frame.length = ((((data[2] & 7) << 8) | data[3]) + 1) * 2;
    uint32_t fscod = data[4] >> 6;
    uint32_t blocks = 6;
    if (fscod == 3) {
        uint32_t reduced = (data[4] >> 4) & 3;
        if (reduced == 3)
            return false;
        frame.rate = kSyncRates[reduced] / 2;
    } else {
        static constexpr uint32_t kBlocks[4] = { 1, 2, 3, 6 };
        frame.rate = kSyncRates[fscod];
        blocks = kBlocks[(data[4] >> 4) & 3];
    }
    frame.samples = 256 * blocks;
    frame.channels = kAcmodChannels[(data[4] >> 1) & 7] + (data[4] & 1);
    frame.follows = type == 1 || ((data[2] >> 3) & 7);
    return true;
}

// What an MPEG audio frame header says: Layer I, II or III of MPEG-1, MPEG-2 or MPEG-2.5. Free
// format, with no bitrate in the header, isn't read.
bool mpegFrame(const uint8_t* data, SyncFrame& frame)
{
    if (data[0] != 0xff || (data[1] & 0xe0) != 0xe0)
        return false;
    // 3 is MPEG-1, 2 MPEG-2, 0 MPEG-2.5 and 1 reserved. The layer field counts down from I.
    uint32_t version = (data[1] >> 3) & 3;
    uint32_t layer = 4 - ((data[1] >> 1) & 3);
    uint32_t bitrate = data[2] >> 4;
    uint32_t rateIndex = (data[2] >> 2) & 3;
    if (version == 1 || layer == 4 || !bitrate || bitrate == 15 || rateIndex == 3)
        return false;
    // kbit/s: MPEG-1 Layers I, II and III, then MPEG-2 Layer I, then MPEG-2 Layers II and III.
    static constexpr uint16_t kKbps[5][15] = {
        { 0, 32, 64, 96, 128, 160, 192, 224, 256, 288, 320, 352, 384, 416, 448 },
        { 0, 32, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 384 },
        { 0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320 },
        { 0, 32, 48, 56, 64, 80, 96, 112, 128, 144, 160, 176, 192, 224, 256 },
        { 0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160 },
    };
    static constexpr uint32_t kRates[3] = { 44100, 48000, 32000 };
    bool mpeg1 = version == 3;
    uint32_t bitsPerSecond = kKbps[mpeg1 ? layer - 1 : layer == 1 ? 3 : 4][bitrate] * 1000;
    frame.rate = kRates[rateIndex] >> (mpeg1 ? 0 : version == 2 ? 1 : 2);
    uint32_t padding = (data[2] >> 1) & 1;
    if (layer == 1) {
        frame.samples = 384;
        frame.length = (12 * bitsPerSecond / frame.rate + padding) * 4;
    } else {
        frame.samples = layer == 3 && !mpeg1 ? 576 : 1152;
        frame.length = frame.samples / 8 * bitsPerSecond / frame.rate + padding;
    }
    frame.channels = (data[3] >> 6) == 3 ? 1 : 2;
    frame.follows = false;
    return true;
}

bool readFrame(AudioCodec codec, const uint8_t* data, SyncFrame& frame)
{
    return codec == AudioCodec::Mp3 ? mpegFrame(data, frame) : syncFrame(data, frame);
}

// The first frame of a packed audio segment, at least kSyncHeader bytes: its codec from the sync
// word, and its length.
bool firstFrame(const uint8_t* data, AudioCodec& codec, SyncFrame& frame)
{
    if (data[0] == 0xff && (data[1] & 0xf6) == 0xf0) {
        frame.length = ((data[3] & 3) << 11) | (data[4] << 3) | (data[5] >> 5);
        codec = AudioCodec::Aac;
        return frame.length > 7;
    }
    if (mpegFrame(data, frame)) {
        codec = AudioCodec::Mp3;
        return true;
    }
    if (syncFrame(data, frame)) {
        codec = (data[5] >> 3) > 10 ? AudioCodec::Eac3 : AudioCodec::Ac3;
        return true;
    }
    return false;
}

// ID3's sizes, 7 bits to a byte.
size_t syncsafe(const uint8_t* data)
{
    return (size_t(data[0] & 0x7f) << 21) | ((data[1] & 0x7f) << 14) | ((data[2] & 0x7f) << 7) | (data[3] & 0x7f);
}

size_t be32(const uint8_t* data)
{
    return (size_t(data[0]) << 24) | (data[1] << 16) | (data[2] << 8) | data[3];
}

// The 33-bit time in a whole ID3v2.3 or v2.4 tag's PRIV frame owned by
// com.apple.streaming.transportStreamTimestamp, or -1 when it has none.
int64_t id3Time(const uint8_t* tag, size_t size)
{
    static constexpr char kOwner[] = "com.apple.streaming.transportStreamTimestamp";
    uint8_t major = tag[3];
    if (major != 3 && major != 4)
        return -1;
    size_t at = 10;
    size_t end = size - (tag[5] & 0x10 ? 10 : 0);
    // An extended header, whose size v2.4 counts in and v2.3 doesn't. Every bound is a subtraction
    // from what's left, since size_t is 32 bits on the console.
    if ((tag[5] & 0x40) && end - at >= 4) {
        size_t extended = major == 4 ? syncsafe(tag + at) : be32(tag + at);
        if (major == 3 && extended <= end - at - 4)
            extended += 4;
        else if (major == 3 || extended > end - at)
            return -1;
        at += extended;
    }
    while (end - at >= 10 && tag[at]) {
        size_t length = major == 4 ? syncsafe(tag + at + 4) : be32(tag + at + 4);
        if (length > end - at - 10)
            break;
        if (!memcmp(tag + at, "PRIV", 4) && length == sizeof(kOwner) + 8 && !memcmp(tag + at + 10, kOwner, sizeof(kOwner))) {
            const uint8_t* value = tag + at + 10 + sizeof(kOwner);
            uint64_t time = 0;
            for (int index = 0; index < 8; ++index)
                time = (time << 8) | value[index];
            return static_cast<int64_t>(time & (kWrap - 1));
        }
        at += 10 + length;
    }
    return -1;
}

} // namespace

TsDemuxer::TsDemuxer(SampleHandler onSample, Input input)
    : m_onSample(std::move(onSample))
    , m_input(input)
{
}

bool TsDemuxer::sniff(const uint8_t* data, size_t size)
{
    return size && data[0] == 0x47 && (size <= kPacket || data[kPacket] == 0x47);
}

bool TsDemuxer::sniffPacked(const uint8_t* data, size_t size)
{
    // PLAYER_PACKED_AUDIO=0 leaves packed audio to the paths before it, which fail live and read
    // VOD with no ID3 time.
    const char* off = getenv("PLAYER_PACKED_AUDIO");
    if (off && atoi(off) <= 0)
        return false;
    if (size >= 10 && !memcmp(data, "ID3", 3) && data[3] >= 2 && data[3] <= 4)
        return true;
    AudioCodec codec;
    AudioCodec nextCodec;
    SyncFrame frame;
    SyncFrame next;
    if (size < kSyncHeader || !firstFrame(data, codec, frame))
        return false;
    return frame.length == size
        || (frame.length + kSyncHeader <= size && firstFrame(data + frame.length, nextCodec, next) && nextCodec == codec);
}

std::vector<std::string> TsDemuxer::takeNotes()
{
    std::vector<std::string> notes;
    notes.swap(m_notes);
    return notes;
}

const Track* TsDemuxer::track(uint32_t id) const
{
    for (auto& track : m_tracks) {
        if (track.id == id)
            return &track;
    }
    return nullptr;
}

Track* TsDemuxer::trackFor(uint16_t pid)
{
    return const_cast<Track*>(track(pid));
}

bool TsDemuxer::fail(std::string message)
{
    m_error = std::move(message);
    return false;
}

bool TsDemuxer::append(const uint8_t* data, size_t size)
{
    if (!m_error.empty())
        return false;
    if (m_input == Input::PackedAudio)
        return packed(data, size, false);
    // A packet the last chunk cut short gets finished from the start of this one. Bytes in front of
    // a sync byte go.
    while (!m_carry.empty() && size) {
        if (m_carry[0] != 0x47) {
            m_carry.erase(m_carry.begin());
            continue;
        }
        size_t take = std::min(size, kPacket - m_carry.size());
        m_carry.insert(m_carry.end(), data, data + take);
        data += take;
        size -= take;
        if (m_carry.size() < kPacket)
            return true;
        if (!packet(m_carry.data()))
            return false;
        m_carry.clear();
    }
    // The rest gets read where it is, and only a packet the chunk cuts short waits in m_carry.
    size_t at = 0;
    while (size - at >= kPacket) {
        // Off a packet's start: on to the next sync byte.
        if (data[at] != 0x47) {
            ++at;
            continue;
        }
        if (!packet(data + at))
            return false;
        at += kPacket;
    }
    m_carry.assign(data + at, data + size);
    return true;
}

bool TsDemuxer::packet(const uint8_t* packet)
{
    uint16_t pid = ((packet[1] & 0x1f) << 8) | packet[2];
    bool start = packet[1] & 0x40;
    uint8_t control = (packet[3] >> 4) & 3;
    size_t offset = 4;
    if (control & 2)
        offset += 1 + packet[4];
    if (!(control & 1) || offset >= kPacket)
        return true;
    const uint8_t* payload = packet + offset;
    size_t size = kPacket - offset;
    if (!pid || pid == m_pmtPid) {
        if (start)
            table(pid, payload, size);
        return true;
    }
    for (auto& stream : m_streams) {
        if (stream.pid != pid)
            continue;
        if (start) {
            finishPes(stream);
            stream.pes.assign(payload, payload + size);
        } else if (!stream.pes.empty())
            stream.pes.insert(stream.pes.end(), payload, payload + size);
        break;
    }
    return true;
}

// The PAT, for where the PMT is, and the PMT, for the H.264, AAC and AC-3 streams. Each fits in the
// packet that starts it, as HLS muxers write them.
void TsDemuxer::table(uint16_t pid, const uint8_t* payload, size_t size)
{
    size_t pointer = payload[0];
    if (1 + pointer + 3 > size)
        return;
    const uint8_t* section = payload + 1 + pointer;
    size_t room = size - 1 - pointer;
    size_t length = ((section[1] & 0x0f) << 8) | section[2];
    if (length < 9 || 3 + length > room)
        return;
    // Up to the CRC.
    const uint8_t* end = section + 3 + length - 4;
    if (!pid && section[0] == 0x00) {
        for (const uint8_t* entry = section + 8; entry + 4 <= end; entry += 4) {
            uint16_t program = (entry[0] << 8) | entry[1];
            if (program) {
                m_pmtPid = ((entry[2] & 0x1f) << 8) | entry[3];
                break;
            }
        }
    } else if (section[0] == 0x02 && section + 12 <= end) {
        size_t info = ((section[10] & 0x0f) << 8) | section[11];
        for (const uint8_t* entry = section + 12 + info; entry + 5 <= end;) {
            uint8_t type = entry[0];
            uint16_t streamPid = ((entry[1] & 0x1f) << 8) | entry[2];
            size_t streamInfo = ((entry[3] & 0x0f) << 8) | entry[4];
            TrackKind kind = type == 0x1b || type == 0x02 ? TrackKind::Video : TrackKind::Other;
            AudioCodec codec = AudioCodec::Aac;
            if (type == 0x0f || type == 0x81 || type == 0x87) {
                kind = TrackKind::Audio;
                codec = type == 0x0f ? AudioCodec::Aac : type == 0x81 ? AudioCodec::Ac3 : AudioCodec::Eac3;
            } else if (type == 0x03 || type == 0x04) {
                kind = TrackKind::Audio;
                codec = AudioCodec::Mp3;
            } else if (type == 0x06) {
                // DVB's AC-3 and enhanced AC-3 descriptors, or a registration descriptor with
                // either's format identifier.
                const uint8_t* descriptorEnd = std::min(entry + 5 + streamInfo, end);
                for (const uint8_t* descriptor = entry + 5; descriptor + 2 <= descriptorEnd; descriptor += 2 + descriptor[1]) {
                    uint8_t tag = descriptor[0];
                    bool registration = tag == 0x05 && descriptor[1] >= 4 && descriptor + 6 <= descriptorEnd;
                    if (tag == 0x6a || (registration && std::equal(descriptor + 2, descriptor + 6, "AC-3"))) {
                        kind = TrackKind::Audio;
                        codec = AudioCodec::Ac3;
                        break;
                    }
                    if (tag == 0x7a || (registration && std::equal(descriptor + 2, descriptor + 6, "EAC3"))) {
                        kind = TrackKind::Audio;
                        codec = AudioCodec::Eac3;
                        break;
                    }
                }
            }
            if (kind == TrackKind::Other && std::find(m_skipped.begin(), m_skipped.end(), streamPid) == m_skipped.end()) {
                m_skipped.push_back(streamPid);
                char note[64];
                snprintf(note, sizeof(note), "pid %u: stream type 0x%02x isn't played", streamPid, type);
                m_notes.push_back(note);
            }
            if (kind != TrackKind::Other && !trackFor(streamPid)) {
                Track track;
                track.id = streamPid;
                track.kind = kind;
                track.timescale = kClock;
                if (kind == TrackKind::Audio)
                    track.audioCodec = codec;
                if (type == 0x02)
                    track.videoCodec = VideoCodec::Mpeg2;
                m_tracks.push_back(track);
                Stream stream;
                stream.pid = streamPid;
                stream.kind = kind;
                stream.codec = codec;
                stream.videoCodec = track.videoCodec;
                m_streams.push_back(std::move(stream));
            }
            entry += 5 + streamInfo;
        }
    }
}

// Times off the 33-bit clock, carried on past the wrap. Audio and video interleave close enough
// that a jump of half the range either way can only be a wrap.
int64_t TsDemuxer::unwrap(int64_t time)
{
    int64_t value = time + m_wraps * kWrap;
    if (m_lastTime >= 0 && value < m_lastTime - kWrap / 2) {
        ++m_wraps;
        value += kWrap;
    } else if (m_lastTime >= 0 && value > m_lastTime + kWrap / 2 && m_wraps)
        value -= kWrap;
    m_lastTime = value;
    return value;
}

void TsDemuxer::finishPes(Stream& stream)
{
    auto& pes = stream.pes;
    if (pes.size() < 9 || pes[0] || pes[1] || pes[2] != 1) {
        pes.clear();
        return;
    }
    size_t header = pes[8];
    if (9 + header > pes.size()) {
        pes.clear();
        return;
    }
    auto timestamp = [&](size_t at) {
        const uint8_t* bytes = pes.data() + at;
        return (int64_t(bytes[0] & 0x0e) << 29) | (int64_t(bytes[1]) << 22) | (int64_t(bytes[2] & 0xfe) << 14)
            | (int64_t(bytes[3]) << 7) | (bytes[4] >> 1);
    };
    uint8_t flags = pes[7] >> 6;
    int64_t pts = (flags & 2) && header >= 5 ? unwrap(timestamp(9)) : -1;
    int64_t dts = flags == 3 && header >= 10 ? unwrap(timestamp(14)) : pts;
    size_t size = pes.size() - 9 - header;
    size_t declared = (pes[4] << 8) | pes[5];
    if (declared && 6 + declared < pes.size())
        size = 6 + declared > 9 + header ? 6 + declared - 9 - header : 0;
    if (stream.kind == TrackKind::Video && stream.videoCodec == VideoCodec::Mpeg2)
        mpeg2Pes(stream, pts, dts, pes.data() + 9 + header, size);
    else if (stream.kind == TrackKind::Video)
        videoPes(stream, pts, dts, pes.data() + 9 + header, size);
    else if (pts >= 0)
        audioPes(stream, pts, pes.data() + 9 + header, size);
    pes.clear();
}

// pts is -1 when the packet has none.
void TsDemuxer::videoPes(Stream& stream, int64_t pts, int64_t dts, const uint8_t* data, size_t size)
{
    // Where this packet's access unit starts. What comes in front of it finishes the one waiting,
    // and a start code the waiting one ends with comes back to this one.
    ptrdiff_t start = stream.haveVideo ? delimiterAt(stream.video.data, data, size) : delimiterAt({ }, data, size);
    bool found = start < static_cast<ptrdiff_t>(size);
    stream.delimited = stream.delimited || found;
    if (!stream.delimited)
        start = 0;
    std::vector<uint8_t> front;
    if (stream.delimited && stream.haveVideo) {
        auto& waiting = stream.video.data;
        if (start < 0) {
            front.assign(waiting.end() + start, waiting.end());
            waiting.erase(waiting.end() + start, waiting.end());
        } else
            waiting.insert(waiting.end(), data, data + start);
    }
    if (stream.delimited && !found)
        return;
    if (start > 0) {
        data += start;
        size -= start;
    }
    // An access unit with no time can't go out.
    if (pts < 0)
        return;

    Track* track = trackFor(stream.pid);
    bool keyframe = false;
    const uint8_t* sps = nullptr;
    size_t spsLength = 0;
    const uint8_t* pps = nullptr;
    size_t ppsLength = 0;
    H264::eachNal(data, size, [&](uint8_t type, const uint8_t* unit, size_t length) {
        if (type == 5)
            keyframe = true;
        else if (type == 7 && !sps) {
            sps = unit;
            spsLength = length;
        } else if (type == 8 && !pps) {
            pps = unit;
            ppsLength = length;
        }
    });
    if (sps) {
        uint32_t width, height;
        if (H264::pictureSize(sps, spsLength, width, height)) {
            track->width = width;
            track->height = height;
        }
        track->parameterSets.assign(kStartCode, kStartCode + 4);
        track->parameterSets.insert(track->parameterSets.end(), sps, sps + spsLength);
        if (pps) {
            track->parameterSets.insert(track->parameterSets.end(), kStartCode, kStartCode + 4);
            track->parameterSets.insert(track->parameterSets.end(), pps, pps + ppsLength);
        }
    }
    // The one before goes out now that this one says how long it lasted.
    if (stream.haveVideo) {
        int64_t gap = dts - stream.video.decodeTime;
        if (gap > 0 && gap < kClock)
            stream.video.duration = static_cast<uint32_t>(gap);
        m_onSample(std::move(stream.video));
    }
    uint32_t lastDuration = stream.haveVideo ? stream.video.duration : 0;
    Sample sample;
    sample.trackId = stream.pid;
    sample.decodeTime = dts;
    sample.presentationTime = pts;
    sample.duration = lastDuration;
    sample.keyframe = keyframe;
    if (keyframe && !sps && !track->parameterSets.empty())
        sample.data = track->parameterSets;
    sample.data.insert(sample.data.end(), front.begin(), front.end());
    sample.data.insert(sample.data.end(), data, data + size);
    stream.video = std::move(sample);
    stream.haveVideo = true;
}

void TsDemuxer::mpeg2Pes(Stream& stream, int64_t pts, int64_t dts, const uint8_t* data, size_t size)
{
    Mpeg2::PictureStart start = Mpeg2::pictureStartIn(data, size);
    if (pts < 0) {
        // A packet with no time carries on the picture before it, up to where a picture of its
        // own starts. That one is a frame after the one before, shown where its temporal reference
        // puts it in its GOP. A second field has the first's reference and stays with it.
        if (!stream.haveVideo)
            return;
        uint32_t period = stream.video.duration ? stream.video.duration : stream.framePeriod;
        bool secondField = !start.gop && start.temporalReference == stream.lastReference;
        if (start.at >= size || secondField || !period) {
            stream.video.data.insert(stream.video.data.end(), data, data + size);
            return;
        }
        stream.video.data.insert(stream.video.data.end(), data, data + start.at);
        data += start.at;
        size -= start.at;
        dts = stream.video.decodeTime + period;
        if (start.gop || stream.timedReference < 0)
            pts = dts;
        else
            pts = stream.timedPts + int64_t(start.temporalReference - stream.timedReference) * period;
        if (start.gop)
            stream.timedReference = -1;
    } else {
        stream.timedReference = start.temporalReference;
        stream.timedPts = pts;
    }
    stream.lastReference = start.temporalReference;
    Track* track = trackFor(stream.pid);
    if (uint32_t period = Mpeg2::framePeriodIn(data, size, kClock))
        stream.framePeriod = period;
    Mpeg2::pictureSizeIn(data, size, track->width, track->height);
    std::vector<uint8_t> header = Mpeg2::sequenceHeaderIn(data, size);
    bool hasHeader = !header.empty();
    if (hasHeader)
        track->parameterSets = std::move(header);
    PictureKind kind = Mpeg2::pictureKind(data, size);
    if (stream.haveVideo) {
        int64_t gap = dts - stream.video.decodeTime;
        if (gap > 0 && gap < kClock)
            stream.video.duration = static_cast<uint32_t>(gap);
        m_onSample(std::move(stream.video));
    }
    uint32_t lastDuration = stream.haveVideo ? stream.video.duration : 0;
    Sample sample;
    sample.trackId = stream.pid;
    sample.decodeTime = dts;
    sample.presentationTime = pts;
    sample.duration = lastDuration;
    sample.keyframe = kind.type == 'I';
    if (sample.keyframe && !hasHeader && !track->parameterSets.empty())
        sample.data = track->parameterSets;
    sample.data.insert(sample.data.end(), data, data + size);
    stream.video = std::move(sample);
    stream.haveVideo = true;
}

void TsDemuxer::audioPes(Stream& stream, int64_t pts, const uint8_t* data, size_t size)
{
    if (stream.codec != AudioCodec::Aac) {
        syncPes(stream, pts, data, size);
        return;
    }
    Track* track = trackFor(stream.pid);
    auto& bytes = stream.audio;
    // A frame left over from the last packet starts where that packet's frames ended.
    int64_t time = bytes.empty() ? pts : stream.audioTime;
    if (time != stream.audioTime)
        stream.audioRest = 0;
    bytes.insert(bytes.end(), data, data + size);
    size_t at = 0;
    while (at + 7 <= bytes.size()) {
        if (bytes[at] != 0xff || (bytes[at + 1] & 0xf0) != 0xf0) {
            ++at;
            continue;
        }
        size_t header = bytes[at + 1] & 1 ? 7 : 9;
        size_t length = ((bytes[at + 3] & 3) << 11) | (bytes[at + 4] << 3) | (bytes[at + 5] >> 5);
        if (length <= header) {
            ++at;
            continue;
        }
        if (at + length > bytes.size())
            break;
        uint32_t objectType = (bytes[at + 2] >> 6) + 1;
        uint32_t rateIndex = (bytes[at + 2] >> 2) & 0x0f;
        uint32_t channels = ((bytes[at + 2] & 1) << 2) | (bytes[at + 3] >> 6);
        uint32_t rate = kAdtsRates[rateIndex];
        if (!rate) {
            at += length;
            continue;
        }
        if (!track->sampleRate) {
            track->sampleRate = rate;
            track->channels = channels;
            track->audioObjectType = objectType;
            track->audioConfig = { static_cast<uint8_t>((objectType << 3) | (rateIndex >> 1)),
                static_cast<uint8_t>(((rateIndex & 1) << 7) | (channels << 3)) };
        }
        uint32_t blocks = (bytes[at + 6] & 3) + 1;
        Sample sample;
        sample.trackId = stream.pid;
        sample.decodeTime = sample.presentationTime = time;
        uint64_t exact = uint64_t(1024) * blocks * kClock + stream.audioRest;
        sample.duration = static_cast<uint32_t>(exact / rate);
        stream.audioRest = exact % rate;
        sample.keyframe = true;
        sample.data.assign(bytes.begin() + at + header, bytes.begin() + at + length);
        time += sample.duration;
        m_onSample(std::move(sample));
        at += length;
    }
    bytes.erase(bytes.begin(), bytes.begin() + at);
    stream.audioTime = time;
}

void TsDemuxer::syncPes(Stream& stream, int64_t pts, const uint8_t* data, size_t size)
{
    if (stream.audio.empty()) {
        stream.audioTime = pts;
        stream.mark = SIZE_MAX;
    } else {
        stream.mark = stream.audio.size();
        stream.markTime = pts;
    }
    stream.audio.insert(stream.audio.end(), data, data + size);
    syncFrames(stream, false);
}

// Sends out the whole samples in stream.audio. The last one only goes once the bytes after it show
// it's done, since an AC-3 frame can have E-AC-3 dependent frames too, or when last says nothing
// more is coming.
void TsDemuxer::syncFrames(Stream& stream, bool last)
{
    Track* track = trackFor(stream.pid);
    auto& bytes = stream.audio;
    int64_t time = stream.audioTime;
    size_t at = 0;
    while (at + kSyncHeader <= bytes.size()) {
        SyncFrame frame;
        if (!readFrame(stream.codec, bytes.data() + at, frame)) {
            ++at;
            continue;
        }
        // A dependent frame with nothing in front of it goes whole, so a sync word inside it can't
        // start a frame.
        if (frame.follows) {
            if (at + frame.length > bytes.size())
                break;
            at += frame.length;
            continue;
        }
        if (at >= stream.mark) {
            time = stream.markTime;
            stream.mark = SIZE_MAX;
        }
        size_t end = at + frame.length;
        if (end > bytes.size())
            break;
        bool complete = true;
        while (true) {
            if (end + kSyncHeader > bytes.size()) {
                complete = last;
                break;
            }
            SyncFrame next;
            if (!readFrame(stream.codec, bytes.data() + end, next) || !next.follows)
                break;
            // One cut short waits for more bytes, or at the end gets left off.
            if (end + next.length > bytes.size()) {
                complete = last;
                break;
            }
            end += next.length;
        }
        if (!complete)
            break;
        if (!track->sampleRate) {
            track->sampleRate = frame.rate;
            track->channels = frame.channels;
        }
        Sample sample;
        sample.trackId = stream.pid;
        sample.decodeTime = sample.presentationTime = time;
        sample.duration = static_cast<uint32_t>(uint64_t(frame.samples) * kClock / frame.rate);
        sample.keyframe = true;
        sample.data.assign(bytes.begin() + at, bytes.begin() + end);
        time += sample.duration;
        m_onSample(std::move(sample));
        at = end;
    }
    bytes.erase(bytes.begin(), bytes.begin() + at);
    stream.audioTime = time;
    // A mark the bytes cut past goes to the next frame found.
    if (stream.mark != SIZE_MAX)
        stream.mark = stream.mark > at ? stream.mark - at : 0;
}

// A packed audio segment's start waits in m_head until its ID3 tags are whole and the first
// frame's header is in, which give the time and the codec. The frames then go the way a PES
// packet's do.
bool TsDemuxer::packed(const uint8_t* data, size_t size, bool last)
{
    if (!m_error.empty())
        return false;
    if (m_inSegment) {
        Stream& stream = m_streams.front();
        if (stream.codec == AudioCodec::Aac)
            audioPes(stream, stream.audioTime, data, size);
        else {
            stream.audio.insert(stream.audio.end(), data, data + size);
            syncFrames(stream, false);
        }
        return true;
    }
    m_head.insert(m_head.end(), data, data + size);
    size_t at = 0;
    int64_t stamp = -1;
    while (m_head.size() - at >= 3 && !memcmp(m_head.data() + at, "ID3", 3)) {
        size_t length = m_head.size() - at >= 10 ? 10 + syncsafe(m_head.data() + at + 6) + (m_head[at + 5] & 0x10 ? 10 : 0) : SIZE_MAX;
        if (length > m_head.size() - at) {
            if (!last)
                return true;
            // Cut short at the segment's end, so there's nothing behind it.
            at = m_head.size();
            break;
        }
        int64_t time = id3Time(m_head.data() + at, length);
        if (time >= 0)
            stamp = time;
        at += length;
    }
    if (m_head.size() - at < kSyncHeader && !last)
        return true;
    m_inSegment = true;
    std::vector<uint8_t> frames(m_head.begin() + at, m_head.end());
    m_head.clear();
    // Too short for a frame.
    if (frames.size() < kSyncHeader)
        return true;
    AudioCodec codec;
    SyncFrame frame;
    if (!firstFrame(frames.data(), codec, frame))
        return fail("packed audio doesn't start with an AAC, MP3, AC-3 or E-AC-3 frame");
    if (m_streams.empty()) {
        Track track;
        track.id = 1;
        track.kind = TrackKind::Audio;
        track.timescale = kClock;
        track.audioCodec = codec;
        m_tracks.push_back(track);
        Stream stream;
        stream.pid = 1;
        stream.kind = TrackKind::Audio;
        stream.codec = codec;
        m_streams.push_back(std::move(stream));
    } else if (m_streams.front().codec != codec) {
        // A rendition can change codec at a segment, and the track takes the new one.
        Track& track = m_tracks.front();
        track.audioCodec = codec;
        track.audioConfig.clear();
        track.sampleRate = 0;
        track.channels = 0;
        m_streams.front().codec = codec;
    }
    Stream& stream = m_streams.front();
    int64_t time = stamp >= 0 ? unwrap(stamp) : stream.audioTime;
    if (!m_notedTime || (stamp < 0 && !m_notedUntimed)) {
        char note[96];
        if (stamp >= 0)
            snprintf(note, sizeof(note), "packed audio (%s): ID3 time %.3f s", codecLabel(codec), double(time) / kClock);
        else
            snprintf(note, sizeof(note), "packed audio (%s): a segment with no ID3 time follows on at %.3f s", codecLabel(codec), double(time) / kClock);
        m_notes.push_back(note);
        m_notedTime = true;
        m_notedUntimed = m_notedUntimed || stamp < 0;
    }
    if (codec == AudioCodec::Aac)
        audioPes(stream, time, frames.data(), frames.size());
    else
        syncPes(stream, time, frames.data(), frames.size());
    return true;
}

void TsDemuxer::flush()
{
    if (m_input == Input::PackedAudio && !m_inSegment && !m_head.empty())
        packed(nullptr, 0, true);
    m_inSegment = false;
    for (auto& stream : m_streams) {
        finishPes(stream);
        if (stream.kind == TrackKind::Video && stream.haveVideo) {
            m_onSample(std::move(stream.video));
            stream.video = Sample { };
            stream.haveVideo = false;
        }
        if (stream.kind == TrackKind::Audio && stream.codec != AudioCodec::Aac)
            syncFrames(stream, true);
        if (stream.kind == TrackKind::Audio) {
            stream.audio.clear();
            stream.mark = SIZE_MAX;
        }
    }
}

} // namespace Media
