// Feeds Media::Fmp4Demuxer tiny init segments and checks that a video track is taken only when
// it's H.264: hvc1, vp09, av01 and hev1 are refused with an error that names the entry, and
// avc1, avc3 and an AAC audio track go through. ac-3 and ec-3 tracks go through too, with the
// codec, rate and channels their dac3 and dec3 give over the sample entry's. A moof whose truns
// list more samples between them than a fragment holds is refused. Exits 1 on any failure.

#include "Fmp4Demuxer.h"

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace {

using Bytes = std::vector<uint8_t>;

void put32(Bytes& out, uint32_t value)
{
    for (int shift = 24; shift >= 0; shift -= 8)
        out.push_back(static_cast<uint8_t>(value >> shift));
}

Bytes box(const char* type, const Bytes& payload)
{
    Bytes out;
    put32(out, static_cast<uint32_t>(payload.size() + 8));
    out.insert(out.end(), type, type + 4);
    out.insert(out.end(), payload.begin(), payload.end());
    return out;
}

Bytes join(std::initializer_list<Bytes> parts)
{
    Bytes out;
    for (auto& part : parts)
        out.insert(out.end(), part.begin(), part.end());
    return out;
}

// A sample entry of `type` with the 78 bytes a visual entry needs, plus a child box.
Bytes videoEntry(const char* type, const Bytes& child)
{
    Bytes payload(78 - 8, 0);
    payload[16] = 0x02;
    payload[17] = 0x80;
    payload[18] = 0x01;
    payload[19] = 0xe0;
    payload.insert(payload.end(), child.begin(), child.end());
    return box(type, payload);
}

// The 28 bytes an audio entry needs, then an esds for AAC-LC at 48 kHz stereo.
Bytes audioEntry()
{
    Bytes payload(28 - 8, 0);
    payload[9] = 2;
    Bytes esds = { 0, 0, 0, 0,
        3, 0x19, 0, 1, 0,
        4, 0x11, 0x40, 0x15, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
        5, 2, 0x11, 0x90 };
    Bytes child = box("esds", esds);
    payload.insert(payload.end(), child.begin(), child.end());
    return box("mp4a", payload);
}

// An AC-3 or E-AC-3 entry that says 2 channels at 48 kHz, then its dac3 or dec3 unless config is
// empty.
Bytes syncEntry(const char* type, const Bytes& config)
{
    Bytes payload(28, 0);
    payload[17] = 2;
    payload[24] = 0xbb;
    payload[25] = 0x80;
    if (!config.empty()) {
        Bytes child = box(strcmp(type, "ac-3") ? "dec3" : "dac3", config);
        payload.insert(payload.end(), child.begin(), child.end());
    }
    return box(type, payload);
}

Bytes init(const char* handler, const Bytes& entry)
{
    Bytes tkhd(84, 0);
    tkhd[15] = 1;
    Bytes mdhd(24, 0);
    mdhd[15] = 90;
    Bytes hdlr(24, 0);
    memcpy(hdlr.data() + 8, handler, 4);
    Bytes stsd = { 0, 0, 0, 0, 0, 0, 0, 1 };
    stsd.insert(stsd.end(), entry.begin(), entry.end());
    Bytes stbl = box("stbl", box("stsd", stsd));
    Bytes minf = box("minf", stbl);
    Bytes mdia = box("mdia", join({ box("mdhd", mdhd), box("hdlr", hdlr), minf }));
    return box("moov", box("trak", join({ box("tkhd", tkhd), mdia })));
}

int failures = 0;

void expect(bool condition, const std::string& what)
{
    if (!condition) {
        printf("FAIL %s\n", what.c_str());
        ++failures;
    }
}

void refused(const char* entry)
{
    Media::Fmp4Demuxer demuxer([](Media::Sample&&) { });
    Bytes segment = init("vide", videoEntry(entry, Bytes(8, 0)));
    expect(!demuxer.append(segment.data(), segment.size()), std::string(entry) + " append fails");
    expect(!demuxer.hasInit(), std::string(entry) + " has no init");
    expect(demuxer.tracks().empty(), std::string(entry) + " leaves no track");
    expect(demuxer.error().find(entry) != std::string::npos, std::string(entry) + " is named in the error: " + demuxer.error());
    expect(demuxer.error().find("H.264") != std::string::npos, std::string(entry) + " error says what plays");
}

void taken(const char* name, const Bytes& segment, Media::TrackKind kind)
{
    Media::Fmp4Demuxer demuxer([](Media::Sample&&) { });
    expect(demuxer.append(segment.data(), segment.size()), std::string(name) + " append works: " + demuxer.error());
    expect(demuxer.hasInit() && demuxer.tracks().size() == 1 && demuxer.tracks()[0].kind == kind, std::string(name) + " makes its track");
}

void sync(const char* name, const Bytes& segment, Media::AudioCodec codec, uint32_t rate, uint32_t channels)
{
    Media::Fmp4Demuxer demuxer([](Media::Sample&&) { });
    taken(name, segment, Media::TrackKind::Audio);
    demuxer.append(segment.data(), segment.size());
    if (demuxer.tracks().size() != 1)
        return;
    auto& track = demuxer.tracks()[0];
    expect(track.audioCodec == codec, std::string(name) + " is " + Media::codecName(codec) + ", not " + Media::codecName(track.audioCodec));
    expect(track.sampleRate == rate && track.channels == channels,
        std::string(name) + " is " + std::to_string(track.sampleRate) + " Hz " + std::to_string(track.channels) + " ch");
    expect(track.audioConfig.empty(), std::string(name) + " carries no config");
}

}

int main()
{
    for (auto entry : { "hvc1", "hev1", "vp09", "av01", "dvh1", "mp4v" })
        refused(entry);

    // An avcC with no SPS and no PPS: version, profile, compatibility, level, length size, counts.
    Bytes avcC = box("avcC", { 1, 0x64, 0, 0x2a, 0xff, 0xe0, 0 });
    taken("avc1", init("vide", videoEntry("avc1", avcC)), Media::TrackKind::Video);
    taken("avc3", init("vide", videoEntry("avc3", avcC)), Media::TrackKind::Video);
    taken("mp4a", init("soun", audioEntry()), Media::TrackKind::Audio);
    // dac3: fscod 1 (44.1 kHz), bsid 8, bsmod 0, acmod 7 (3/2), lfeon 1, bit rate code 10.
    sync("ac-3", init("soun", syncEntry("ac-3", { 0x50, 0x3d, 0x40 })), Media::AudioCodec::Ac3, 44100, 6);
    // dec3: data rate 192, one independent stream with fscod 1 (44.1 kHz), bsid 16, acmod 7 (3/2),
    // lfeon 1, no dependent streams.
    sync("ec-3", init("soun", syncEntry("ec-3", { 0x06, 0x00, 0x60, 0x0f, 0x00 })), Media::AudioCodec::Eac3, 44100, 6);
    // With no dec3, the sample entry's 2 channels at 48 kHz stand.
    sync("ec-3 without dec3", init("soun", syncEntry("ec-3", {})), Media::AudioCodec::Eac3, 48000, 2);

    // An empty tkhd or mdhd as the last box fails the init without reading past it.
    for (const char* empty : { "tkhd", "mdhd" }) {
        Bytes trak = strcmp(empty, "tkhd") ? box("trak", box("mdia", box("mdhd", {}))) : box("trak", box("tkhd", {}));
        Bytes segment = box("moov", trak);
        Media::Fmp4Demuxer demuxer([](Media::Sample&&) { });
        expect(!demuxer.append(segment.data(), segment.size()) && !demuxer.hasInit(), std::string("an empty ") + empty + " fails");
    }

    // A moof whose truns list more samples between them than a fragment holds is refused before
    // they're made, though each trun alone is within bounds. Truns with no per-sample fields take
    // 16 bytes each however many samples they count.
    auto moof = [](const std::vector<uint32_t>& counts) {
        Bytes traf = box("tfhd", { 0, 0, 0, 0, 0, 0, 0, 1 });
        for (uint32_t count : counts) {
            Bytes trun = { 0, 0, 0, 0 };
            put32(trun, count);
            traf = join({ traf, box("trun", trun) });
        }
        return join({ init("soun", audioEntry()), box("moof", join({ box("mfhd", Bytes(8, 0)), box("traf", traf) })) });
    };
    std::vector<std::vector<uint32_t>> tooMany = { { 65536, 1 }, { 40000, 40000 }, { 16384, 16384, 16384, 16384, 16384 } };
    for (auto& counts : tooMany) {
        Bytes segment = moof(counts);
        Media::Fmp4Demuxer demuxer([](Media::Sample&&) { });
        bool appended = demuxer.append(segment.data(), segment.size());
        expect(!appended && demuxer.error().find("samples") != std::string::npos,
            std::to_string(counts.size()) + " truns of " + std::to_string(counts[0]) + " samples are refused: " + demuxer.error());
    }
    {
        Bytes segment = moof({ 32768, 32768 });
        Media::Fmp4Demuxer demuxer([](Media::Sample&&) { });
        expect(demuxer.append(segment.data(), segment.size()), "two truns of 32768 samples fit a moof: " + demuxer.error());
    }

    // A top-level box past the most one may hold is refused from its header, before its bytes are
    // kept: 64 MiB for most boxes, 256 MiB for an mdat, in 32- and 64-bit sizes.
    auto header = [](const char* type, uint64_t size) {
        Bytes out;
        if (size > 0xffffffffu) {
            put32(out, 1);
            out.insert(out.end(), type, type + 4);
            put32(out, static_cast<uint32_t>(size >> 32));
            put32(out, static_cast<uint32_t>(size));
        } else {
            put32(out, static_cast<uint32_t>(size));
            out.insert(out.end(), type, type + 4);
        }
        return out;
    };
    struct Sized {
        const char* type;
        uint64_t size;
        bool fits;
    };
    for (const Sized& sized : { Sized { "free", 64u << 20, true }, Sized { "free", (64u << 20) + 1, false },
             Sized { "moof", (64u << 20) + 1, false }, Sized { "mdat", 256u << 20, true }, Sized { "mdat", (256u << 20) + 1, false },
             Sized { "mdat", ~uint64_t(0), false } }) {
        Bytes segment = header(sized.type, sized.size);
        Media::Fmp4Demuxer demuxer([](Media::Sample&&) { });
        bool appended = demuxer.append(segment.data(), segment.size());
        std::string what = std::string("a ") + sized.type + " of " + std::to_string(sized.size) + " bytes";
        if (sized.fits)
            expect(appended, what + " waits for its bytes: " + demuxer.error());
        else
            expect(!appended && demuxer.error().find("larger") != std::string::npos, what + " is refused: " + demuxer.error());
    }

    printf(failures ? "fmp4-refuse-test: %d failed\n" : "fmp4-refuse-test: ok\n", failures);
    return failures ? 1 : 0;
}
