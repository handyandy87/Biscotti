// The demuxer in Fmp4Demuxer.h. Box layouts are ISO/IEC 14496-12's (moov, moof and their
// children), 14496-15's (avcC), 14496-1's (the descriptors inside esds) and ETSI TS 102 366's
// (dac3 and dec3).

#include "Fmp4Demuxer.h"

#include <cstring>
#include <iterator>
#include <utility>

namespace Media {

namespace {

constexpr uint32_t fourcc(const char (&text)[5])
{
    return static_cast<uint32_t>(static_cast<uint8_t>(text[0])) << 24 | static_cast<uint32_t>(static_cast<uint8_t>(text[1])) << 16
        | static_cast<uint32_t>(static_cast<uint8_t>(text[2])) << 8 | static_cast<uint32_t>(static_cast<uint8_t>(text[3]));
}

uint16_t be16(const uint8_t* at)
{
    return static_cast<uint16_t>(at[0] << 8 | at[1]);
}

uint32_t be24(const uint8_t* at)
{
    return static_cast<uint32_t>(at[0]) << 16 | static_cast<uint32_t>(at[1]) << 8 | at[2];
}

uint32_t be32(const uint8_t* at)
{
    return static_cast<uint32_t>(at[0]) << 24 | static_cast<uint32_t>(at[1]) << 16 | static_cast<uint32_t>(at[2]) << 8 | at[3];
}

uint64_t be64(const uint8_t* at)
{
    return static_cast<uint64_t>(be32(at)) << 32 | be32(at + 4);
}

// Calls visit(type, payload, payloadSize) for each box in [data, data + size), and stops at the
// first one that returns false. A box that claims more room than is left fails the walk.
template<typename Visit>
bool forEachBox(const uint8_t* data, uint64_t size, Visit&& visit)
{
    uint64_t at = 0;
    while (size - at >= 8) {
        uint64_t boxSize = be32(data + at);
        uint32_t type = be32(data + at + 4);
        uint32_t header = 8;
        if (boxSize == 1) {
            if (size - at < 16)
                return false;
            boxSize = be64(data + at + 8);
            header = 16;
        } else if (!boxSize)
            boxSize = size - at;
        if (boxSize < header || boxSize > size - at)
            return false;
        if (!visit(type, data + at + header, boxSize - header))
            return false;
        at += boxSize;
    }
    return true;
}

// An MPEG-4 descriptor's tag and length, the length in up to four bytes of seven bits each.
bool readDescriptor(const uint8_t*& at, const uint8_t* end, uint8_t& tag, uint32_t& length)
{
    if (at >= end)
        return false;
    tag = *at++;
    length = 0;
    for (int bytes = 0; bytes < 4; ++bytes) {
        if (at >= end)
            return false;
        uint8_t byte = *at++;
        length = length << 7 | (byte & 0x7f);
        if (!(byte & 0x80))
            break;
    }
    return length <= static_cast<uint32_t>(end - at);
}

class BitReader {
public:
    BitReader(const uint8_t* data, size_t size)
        : m_data(data)
        , m_bits(size * 8)
    {
    }

    uint32_t read(unsigned count)
    {
        uint32_t value = 0;
        for (unsigned bit = 0; bit < count; ++bit) {
            if (m_at >= m_bits) {
                m_overrun = true;
                return 0;
            }
            value = value << 1 | ((m_data[m_at / 8] >> (7 - m_at % 8)) & 1);
            ++m_at;
        }
        return value;
    }

    bool overrun() const { return m_overrun; }

private:
    const uint8_t* m_data;
    size_t m_bits;
    size_t m_at { 0 };
    bool m_overrun { false };
};

constexpr uint32_t kSampleRates[] = { 96000, 88200, 64000, 48000, 44100, 32000, 24000, 22050, 16000, 12000, 11025, 8000, 7350 };

// Sample flags from trun, tfhd or trex: a sample that isn't a sync sample can't start decoding.
constexpr uint32_t kNonSyncSample = 0x10000;

// The most samples one moof may list over all its truns. A trun with no per-sample fields takes
// no bytes for its count, so without this a small box can ask for billions of samples.
constexpr uint32_t kMaxMoofSamples = 65536;

// The most bytes a top-level box may have, since append() keeps all of one before reading it.
constexpr uint64_t kMaxBox = 64 << 20;
constexpr uint64_t kMaxMdat = 256 << 20;

} // namespace

Fmp4Demuxer::Fmp4Demuxer(SampleHandler onSample)
    : m_onSample(std::move(onSample))
{
}

const Track* Fmp4Demuxer::track(uint32_t id) const
{
    for (auto& track : m_tracks) {
        if (track.id == id)
            return &track;
    }
    return nullptr;
}

void Fmp4Demuxer::reset()
{
    m_pending.clear();
    m_runs.clear();
}

bool Fmp4Demuxer::fail(std::string message)
{
    if (m_error.empty())
        m_error = std::move(message);
    return false;
}

bool Fmp4Demuxer::append(const uint8_t* data, size_t size)
{
    if (!m_error.empty())
        return false;
    m_pending.insert(m_pending.end(), data, data + size);
    size_t at = 0;
    while (m_pending.size() - at >= 8) {
        const uint8_t* box = m_pending.data() + at;
        uint64_t boxSize = be32(box);
        uint32_t type = be32(box + 4);
        uint32_t header = 8;
        if (boxSize == 1) {
            if (m_pending.size() - at < 16)
                break;
            boxSize = be64(box + 8);
            header = 16;
        } else if (!boxSize)
            return fail("a top-level box runs to the end of the stream, which a stream never reaches");
        if (boxSize < header)
            return fail("a top-level box is smaller than its own header");
        if (boxSize > (type == fourcc("mdat") ? kMaxMdat : kMaxBox))
            return fail("a top-level box is larger than the most a box may hold here");
        if (m_pending.size() - at < boxSize)
            break;
        if (!readBox(box, boxSize, header, type, m_streamOffset))
            return false;
        at += boxSize;
        m_streamOffset += boxSize;
    }
    m_pending.erase(m_pending.begin(), m_pending.begin() + at);
    return true;
}

bool Fmp4Demuxer::readBox(const uint8_t* box, uint64_t size, uint32_t headerSize, uint32_t type, uint64_t offset)
{
    const uint8_t* payload = box + headerSize;
    uint64_t payloadSize = size - headerSize;
    switch (type) {
    case fourcc("moov"):
        return readMoov(payload, payloadSize);
    case fourcc("moof"):
        return readMoof(payload, payloadSize, offset);
    case fourcc("mdat"):
        return readMdat(payload, payloadSize, offset + headerSize);
    default:
        // ftyp, styp, sidx, emsg, prft, free and the rest carry nothing a player needs here.
        return true;
    }
}

bool Fmp4Demuxer::readMoov(const uint8_t* data, uint64_t size)
{
    m_tracks.clear();
    m_hasInit = false;
    struct Defaults {
        uint32_t duration;
        uint32_t size;
        uint32_t flags;
    };
    std::map<uint32_t, Defaults> defaults;
    bool read = forEachBox(data, size, [&](uint32_t type, const uint8_t* payload, uint64_t payloadSize) {
        if (type == fourcc("trak"))
            return readTrak(payload, payloadSize);
        if (type == fourcc("mvex")) {
            return forEachBox(payload, payloadSize, [&](uint32_t childType, const uint8_t* child, uint64_t childSize) {
                if (childType == fourcc("trex") && childSize >= 24)
                    defaults[be32(child + 4)] = { be32(child + 12), be32(child + 16), be32(child + 20) };
                return true;
            });
        }
        return true;
    });
    if (!read)
        return fail(m_error.empty() ? "moov's boxes don't add up" : m_error);
    for (auto& track : m_tracks) {
        auto found = defaults.find(track.id);
        if (found != defaults.end()) {
            track.defaultDuration = found->second.duration;
            track.defaultSize = found->second.size;
            track.defaultFlags = found->second.flags;
        }
    }
    m_hasInit = !m_tracks.empty();
    if (!m_hasInit)
        return fail("moov has no tracks");
    if (m_onInit)
        m_onInit();
    return true;
}

bool Fmp4Demuxer::readTrak(const uint8_t* data, uint64_t size)
{
    Track track;
    uint32_t handler = 0;
    m_sampleEntry = 0;
    bool read = forEachBox(data, size, [&](uint32_t type, const uint8_t* payload, uint64_t payloadSize) {
        if (type == fourcc("tkhd")) {
            // version 1 has 64-bit creation and modification times ahead of the track's ID.
            uint32_t idAt = payloadSize && payload[0] == 1 ? 20 : 12;
            if (payloadSize < idAt + 4)
                return false;
            track.id = be32(payload + idAt);
            return true;
        }
        if (type != fourcc("mdia"))
            return true;
        return forEachBox(payload, payloadSize, [&](uint32_t mdiaType, const uint8_t* mdia, uint64_t mdiaSize) {
            if (mdiaType == fourcc("mdhd")) {
                uint32_t timescaleAt = mdiaSize && mdia[0] == 1 ? 20 : 12;
                if (mdiaSize < timescaleAt + 4)
                    return false;
                track.timescale = be32(mdia + timescaleAt);
                return true;
            }
            if (mdiaType == fourcc("hdlr")) {
                if (mdiaSize < 12)
                    return false;
                handler = be32(mdia + 8);
                return true;
            }
            if (mdiaType != fourcc("minf"))
                return true;
            return forEachBox(mdia, mdiaSize, [&](uint32_t minfType, const uint8_t* minf, uint64_t minfSize) {
                if (minfType != fourcc("stbl"))
                    return true;
                return forEachBox(minf, minfSize, [&](uint32_t stblType, const uint8_t* stbl, uint64_t stblSize) {
                    return stblType != fourcc("stsd") || readStsd(stbl, stblSize, track);
                });
            });
        });
    });
    if (!read)
        return fail(m_error.empty() ? "a trak's boxes don't add up" : m_error);
    if (handler == fourcc("vide")) {
        if (m_sampleEntry != fourcc("avc1") && m_sampleEntry != fourcc("avc3")) {
            char name[5] = { 0 };
            for (int index = 0; index < 4; ++index) {
                char letter = static_cast<char>(m_sampleEntry >> (24 - 8 * index));
                name[index] = letter >= 0x20 && letter < 0x7f ? letter : '?';
            }
            return fail(std::string("a video track is ") + name + ", and only H.264 (avc1, avc3) plays");
        }
        track.kind = TrackKind::Video;
    }
    else if (handler == fourcc("soun"))
        track.kind = TrackKind::Audio;
    if (!track.timescale)
        return fail("a track has no timescale");
    m_tracks.push_back(std::move(track));
    return true;
}

bool Fmp4Demuxer::readStsd(const uint8_t* data, uint64_t size, Track& track)
{
    if (size < 8)
        return fail("stsd is too short");
    m_sampleEntry = 0;
    return forEachBox(data + 8, size - 8, [&](uint32_t type, const uint8_t* entry, uint64_t entrySize) {
        if (!m_sampleEntry)
            m_sampleEntry = type;
        if (type == fourcc("avc1") || type == fourcc("avc3")) {
            // A VisualSampleEntry's own fields take 78 bytes, width and height among them.
            if (entrySize < 78)
                return fail("an avc1 entry is too short");
            track.width = be16(entry + 24);
            track.height = be16(entry + 26);
            return forEachBox(entry + 78, entrySize - 78, [&](uint32_t childType, const uint8_t* avcC, uint64_t avcCSize) {
                if (childType != fourcc("avcC"))
                    return true;
                if (avcCSize < 7)
                    return fail("avcC is too short");
                track.nalLengthSize = (avcC[4] & 3) + 1;
                const uint8_t* at = avcC + 5;
                const uint8_t* end = avcC + avcCSize;
                // The SPSs, then a count of PPSs and the PPSs, each with a 16-bit length.
                for (int list = 0; list < 2; ++list) {
                    if (at >= end)
                        return fail("avcC ends in its parameter set lists");
                    unsigned count = list ? *at : *at & 31;
                    ++at;
                    for (unsigned index = 0; index < count; ++index) {
                        if (end - at < 2 || static_cast<size_t>(end - at - 2) < be16(at))
                            return fail("a parameter set in avcC runs past it");
                        unsigned length = be16(at);
                        static const uint8_t kStartCode[] = { 0, 0, 0, 1 };
                        track.parameterSets.insert(track.parameterSets.end(), kStartCode, kStartCode + 4);
                        track.parameterSets.insert(track.parameterSets.end(), at + 2, at + 2 + length);
                        at += 2 + length;
                    }
                }
                return true;
            });
        }
        if (type == fourcc("mp4a")) {
            // An AudioSampleEntry's own fields take 28 bytes.
            if (entrySize < 28)
                return fail("an mp4a entry is too short");
            track.channels = be16(entry + 16);
            track.sampleRate = be32(entry + 24) >> 16;
            return forEachBox(entry + 28, entrySize - 28, [&](uint32_t childType, const uint8_t* esds, uint64_t esdsSize) {
                if (childType != fourcc("esds"))
                    return true;
                if (esdsSize < 4)
                    return fail("esds is too short");
                const uint8_t* at = esds + 4;
                const uint8_t* end = esds + esdsSize;
                uint8_t tag;
                uint32_t length;
                if (!readDescriptor(at, end, tag, length) || tag != 3 || length < 3)
                    return fail("esds has no ES_Descriptor");
                end = at + length;
                uint8_t flags = at[2];
                at += 3;
                if (flags & 0x80)
                    at += 2;
                if (flags & 0x40 && at < end)
                    at += 1 + *at;
                if (flags & 0x20)
                    at += 2;
                if (at > end || !readDescriptor(at, end, tag, length) || tag != 4 || length < 13)
                    return fail("esds has no DecoderConfigDescriptor");
                end = at + length;
                at += 13;
                if (!readDescriptor(at, end, tag, length) || tag != 5)
                    return fail("esds has no AudioSpecificConfig");
                track.audioConfig.assign(at, at + length);
                BitReader bits(at, length);
                track.audioObjectType = bits.read(5);
                if (track.audioObjectType == 31)
                    track.audioObjectType = 32 + bits.read(6);
                uint32_t rateIndex = bits.read(4);
                uint32_t rate = rateIndex == 15 ? bits.read(24) : (rateIndex < std::size(kSampleRates) ? kSampleRates[rateIndex] : 0);
                uint32_t channels = bits.read(4);
                if (bits.overrun())
                    return fail("the AudioSpecificConfig is cut short");
                // The config is what a decoder goes by, so it wins over the sample entry.
                if (rate)
                    track.sampleRate = rate;
                if (channels)
                    track.channels = channels;
                return true;
            });
        }
        if (type == fourcc("ac-3") || type == fourcc("ec-3")) {
            bool enhanced = type == fourcc("ec-3");
            if (entrySize < 28)
                return fail(std::string("an ") + (enhanced ? "ec-3" : "ac-3") + " entry is too short");
            track.audioCodec = enhanced ? AudioCodec::Eac3 : AudioCodec::Ac3;
            track.channels = be16(entry + 16);
            track.sampleRate = be32(entry + 24) >> 16;
            // dac3 or dec3 has the first independent stream's fscod, acmod and lfeon, which win
            // over the sample entry. The decoder needs no config, since every frame has its own.
            return forEachBox(entry + 28, entrySize - 28, [&](uint32_t childType, const uint8_t* config, uint64_t configSize) {
                if (childType != fourcc(enhanced ? "dec3" : "dac3"))
                    return true;
                BitReader bits(config, configSize);
                if (enhanced)
                    bits.read(16);
                uint32_t fscod = bits.read(2);
                bits.read(enhanced ? 10 : 8);
                uint32_t acmod = bits.read(3);
                uint32_t lfeon = bits.read(1);
                if (bits.overrun())
                    return fail(std::string(enhanced ? "dec3" : "dac3") + " is cut short");
                static constexpr uint32_t kAcmodChannels[8] = { 2, 1, 2, 3, 3, 4, 4, 5 };
                static constexpr uint32_t kRates[3] = { 48000, 44100, 32000 };
                if (fscod < 3)
                    track.sampleRate = kRates[fscod];
                track.channels = kAcmodChannels[acmod] + lfeon;
                return true;
            });
        }
        if (audioFormatsOn() && type == fourcc("Opus")) {
            if (entrySize < 28)
                return fail("an Opus entry is too short");
            track.audioCodec = AudioCodec::Opus;
            track.channels = be16(entry + 16);
            track.sampleRate = be32(entry + 24) >> 16;
            // dOps is OpusHead with its numbers big-endian and no signature, which the decoder
            // wants back the way an Ogg file has it.
            return forEachBox(entry + 28, entrySize - 28, [&](uint32_t childType, const uint8_t* config, uint64_t configSize) {
                if (childType != fourcc("dOps"))
                    return true;
                if (configSize < 11)
                    return fail("dOps is too short");
                static const uint8_t kHead[] = { 'O', 'p', 'u', 's', 'H', 'e', 'a', 'd' };
                track.audioConfig.assign(kHead, kHead + sizeof(kHead));
                track.audioConfig.push_back(1);
                track.audioConfig.push_back(config[1]);
                track.audioConfig.push_back(config[3]);
                track.audioConfig.push_back(config[2]);
                for (int byte = 3; byte >= 0; --byte)
                    track.audioConfig.push_back(config[4 + byte]);
                track.audioConfig.push_back(config[9]);
                track.audioConfig.push_back(config[8]);
                track.audioConfig.insert(track.audioConfig.end(), config + 10, config + configSize);
                track.channels = config[1];
                track.sampleRate = 48000;
                return true;
            });
        }
        if (audioFormatsOn() && type == fourcc("fLaC")) {
            if (entrySize < 28)
                return fail("a fLaC entry is too short");
            track.audioCodec = AudioCodec::Flac;
            track.channels = be16(entry + 16);
            track.sampleRate = be32(entry + 24) >> 16;
            // dfLa is a version and flags word and then FLAC's metadata blocks, and the first is
            // the 34-byte STREAMINFO the decoder opens with. Its 20-bit rate wins over the entry's
            // 16 bits.
            return forEachBox(entry + 28, entrySize - 28, [&](uint32_t childType, const uint8_t* config, uint64_t configSize) {
                if (childType != fourcc("dfLa"))
                    return true;
                if (configSize < 4 + 4 + 34 || (config[4] & 0x7f) != 0 || be24(config + 5) < 34)
                    return fail("dfLa has no STREAMINFO");
                track.audioConfig.assign(config + 8, config + 8 + 34);
                const uint8_t* info = config + 8;
                track.sampleRate = uint32_t(info[10]) << 12 | uint32_t(info[11]) << 4 | info[12] >> 4;
                track.channels = ((info[12] >> 1) & 7) + 1;
                return true;
            });
        }
        return true;
    });
}

bool Fmp4Demuxer::readMoof(const uint8_t* data, uint64_t size, uint64_t offset)
{
    if (!m_hasInit)
        return fail("a moof came before any moov");
    m_runs.clear();
    bool read = forEachBox(data, size, [&](uint32_t type, const uint8_t* payload, uint64_t payloadSize) {
        return type != fourcc("traf") || readTraf(payload, payloadSize, offset);
    });
    return read || fail(m_error.empty() ? "a moof's boxes don't add up" : m_error);
}

bool Fmp4Demuxer::readTraf(const uint8_t* data, uint64_t size, uint64_t moofOffset)
{
    const Track* track = nullptr;
    uint64_t base = moofOffset;
    uint32_t defaultDuration = 0;
    uint32_t defaultSize = 0;
    uint32_t defaultFlags = 0;
    bool haveDecodeTime = false;
    int64_t decodeTime = 0;
    // Without a data offset, a run's samples follow the one before it.
    uint64_t nextData = base;
    bool read = forEachBox(data, size, [&](uint32_t type, const uint8_t* payload, uint64_t payloadSize) {
        if (type == fourcc("tfhd")) {
            if (payloadSize < 8)
                return fail("tfhd is too short");
            uint32_t flags = be24(payload + 1);
            track = this->track(be32(payload + 4));
            if (!track)
                return fail("a traf names a track moov doesn't have");
            defaultDuration = track->defaultDuration;
            defaultSize = track->defaultSize;
            defaultFlags = track->defaultFlags;
            const uint8_t* at = payload + 8;
            const uint8_t* end = payload + payloadSize;
            auto field = [&](uint32_t bytes) -> const uint8_t* {
                const uint8_t* value = at;
                at += bytes;
                return at <= end ? value : nullptr;
            };
            if (flags & 0x1) {
                auto* value = field(8);
                if (!value)
                    return fail("tfhd is cut short");
                base = be64(value);
            }
            if (flags & 0x2 && !field(4))
                return fail("tfhd is cut short");
            if (flags & 0x8) {
                auto* value = field(4);
                if (!value)
                    return fail("tfhd is cut short");
                defaultDuration = be32(value);
            }
            if (flags & 0x10) {
                auto* value = field(4);
                if (!value)
                    return fail("tfhd is cut short");
                defaultSize = be32(value);
            }
            if (flags & 0x20) {
                auto* value = field(4);
                if (!value)
                    return fail("tfhd is cut short");
                defaultFlags = be32(value);
            }
            nextData = base;
            return true;
        }
        if (type == fourcc("tfdt")) {
            if (payloadSize < 8 || (payload[0] == 1 && payloadSize < 12))
                return fail("tfdt is too short");
            decodeTime = payload[0] == 1 ? static_cast<int64_t>(be64(payload + 4)) : be32(payload + 4);
            haveDecodeTime = true;
            return true;
        }
        if (type != fourcc("trun"))
            return true;
        if (!track)
            return fail("a trun came before its tfhd");
        if (payloadSize < 8)
            return fail("trun is too short");
        uint8_t version = payload[0];
        uint32_t flags = be24(payload + 1);
        uint32_t count = be32(payload + 4);
        size_t listed = 0;
        for (auto& run : m_runs)
            listed += run.samples.size();
        if (count > kMaxMoofSamples - listed)
            return fail("trun counts more samples than a fragment holds");
        const uint8_t* at = payload + 8;
        const uint8_t* end = payload + payloadSize;
        Run run { track->id, nextData, { }, { } };
        if (flags & 0x1) {
            if (end - at < 4)
                return fail("trun is cut short");
            run.dataStart = base + static_cast<int32_t>(be32(at));
            at += 4;
        }
        bool haveFirstFlags = flags & 0x4;
        uint32_t firstFlags = 0;
        if (haveFirstFlags) {
            if (end - at < 4)
                return fail("trun is cut short");
            firstFlags = be32(at);
            at += 4;
        }
        unsigned perSample = !!(flags & 0x100) + !!(flags & 0x200) + !!(flags & 0x400) + !!(flags & 0x800);
        if (static_cast<uint64_t>(end - at) < static_cast<uint64_t>(count) * perSample * 4)
            return fail("trun has fewer samples than it counts");
        if (!haveDecodeTime) {
            auto found = m_nextDecodeTime.find(track->id);
            decodeTime = found != m_nextDecodeTime.end() ? found->second : 0;
            haveDecodeTime = true;
        }
        uint64_t dataSize = 0;
        for (uint32_t index = 0; index < count; ++index) {
            Sample sample;
            sample.trackId = track->id;
            sample.duration = defaultDuration;
            uint32_t sampleSize = defaultSize;
            uint32_t sampleFlags = index || !haveFirstFlags ? defaultFlags : firstFlags;
            int64_t offset = 0;
            if (flags & 0x100) {
                sample.duration = be32(at);
                at += 4;
            }
            if (flags & 0x200) {
                sampleSize = be32(at);
                at += 4;
            }
            if (flags & 0x400) {
                uint32_t value = be32(at);
                at += 4;
                if (index || !haveFirstFlags)
                    sampleFlags = value;
            }
            if (flags & 0x800) {
                uint32_t value = be32(at);
                at += 4;
                offset = version ? static_cast<int32_t>(value) : static_cast<int64_t>(value);
            }
            sample.decodeTime = decodeTime;
            sample.presentationTime = decodeTime + offset;
            sample.keyframe = !(sampleFlags & kNonSyncSample);
            decodeTime += sample.duration;
            dataSize += sampleSize;
            run.samples.push_back(std::move(sample));
            run.sizes.push_back(sampleSize);
        }
        nextData = run.dataStart + dataSize;
        m_nextDecodeTime[track->id] = decodeTime;
        m_runs.push_back(std::move(run));
        return true;
    });
    return read || fail(m_error.empty() ? "a traf's boxes don't add up" : m_error);
}

bool Fmp4Demuxer::readMdat(const uint8_t* payload, uint64_t size, uint64_t payloadOffset)
{
    for (auto& run : m_runs) {
        const Track* track = this->track(run.trackId);
        uint64_t at = run.dataStart;
        for (size_t index = 0; index < run.samples.size(); ++index) {
            uint32_t sampleSize = run.sizes[index];
            if (at < payloadOffset || at - payloadOffset > size || sampleSize > size - (at - payloadOffset))
                return fail("a sample lies outside the mdat after its moof");
            Sample& sample = run.samples[index];
            const uint8_t* bytes = payload + (at - payloadOffset);
            sample.data.assign(bytes, bytes + sampleSize);
            at += sampleSize;
            if (track && track->kind == TrackKind::Video && track->nalLengthSize) {
                if (!toAnnexB(*track, sample))
                    return false;
            }
            m_onSample(std::move(sample));
        }
    }
    m_runs.clear();
    return true;
}

bool Fmp4Demuxer::toAnnexB(const Track& track, Sample& sample)
{
    static const uint8_t kStartCode[] = { 0, 0, 0, 1 };
    auto& data = sample.data;
    uint32_t lengthSize = track.nalLengthSize;
    bool hasParameterSets = false;
    std::vector<uint8_t> rebuilt;
    size_t at = 0;
    while (at < data.size()) {
        if (data.size() - at < lengthSize)
            return fail("a video sample ends partway through a NAL unit's length");
        uint32_t length = 0;
        for (uint32_t byte = 0; byte < lengthSize; ++byte)
            length = length << 8 | data[at + byte];
        if (length > data.size() - at - lengthSize)
            return fail("a NAL unit runs past the end of its sample");
        uint8_t nalType = length ? data[at + lengthSize] & 0x1f : 0;
        hasParameterSets |= nalType == 7 || nalType == 8;
        // Four-byte lengths turn into start codes where they are.
        if (lengthSize == 4)
            std::memcpy(&data[at], kStartCode, 4);
        else {
            rebuilt.insert(rebuilt.end(), kStartCode, kStartCode + 4);
            rebuilt.insert(rebuilt.end(), data.begin() + at + lengthSize, data.begin() + at + lengthSize + length);
        }
        at += lengthSize + length;
    }
    if (lengthSize != 4)
        data.swap(rebuilt);
    // A decoder can only start at a keyframe that comes with the parameter sets it refers to.
    if (sample.keyframe && !hasParameterSets)
        data.insert(data.begin(), track.parameterSets.begin(), track.parameterSets.end());
    return true;
}

} // namespace Media
