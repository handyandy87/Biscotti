// Mac test for NativeAssets, AssetPack and SoundArchive on archives built here: SARCs and .oma packs
// with entry names shaped like the browser's, zlib compressed, a small BFSAR with PCM16 and
// DSP-ADPCM wave sounds, and a fake file layer for the title and the packed folder. Covers the
// title order, the three sources, the fallback to not found, and the bounds: cut and corrupted
// archives, offsets that point outside, oversized entries and files, and a pack that inflates past
// its cap.

#include "AssetPack.h"
#include "CardFile.h"
#include "NativeAssets.h"
#include "SoundArchive.h"

#include <sys/stat.h>
#include <unistd.h>
#include <zlib.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <string>
#include <vector>

using namespace Present;

namespace {

int failures;
int checks;

void check(bool ok, const char* what)
{
    ++checks;
    if (!ok) {
        ++failures;
        printf("FAIL %s\n", what);
    }
}

using Bytes = std::vector<uint8_t>;

void put32(Bytes& v, size_t at, uint32_t x)
{
    v[at] = x >> 24;
    v[at + 1] = x >> 16;
    v[at + 2] = x >> 8;
    v[at + 3] = x;
}

void put16(Bytes& v, size_t at, uint16_t x)
{
    v[at] = x >> 8;
    v[at + 1] = x;
}

void align(Bytes& v, size_t to)
{
    while (v.size() % to)
        v.push_back(0);
}

Bytes deflated(const Bytes& raw)
{
    uLongf size = compressBound(raw.size());
    Bytes out(size);
    if (compress2(out.data(), &size, raw.data(), raw.size(), 6) != Z_OK)
        abort();
    out.resize(size);
    return out;
}

Bytes filled(size_t size, uint8_t value)
{
    return Bytes(size, value);
}

struct File {
    std::string name;
    Bytes data;
};

Bytes makeSarc(const std::vector<File>& files)
{
    size_t count = files.size();
    Bytes v(0x20 + count * 16 + 8, 0);
    memcpy(v.data(), "SARC\0\x14\xfe\xff", 8);
    memcpy(v.data() + 0x14, "SFAT", 4);
    put16(v, 0x18, 0xc);
    put16(v, 0x1a, static_cast<uint16_t>(count));
    put32(v, 0x1c, 0x65);
    size_t sfnt = 0x20 + count * 16;
    memcpy(v.data() + sfnt, "SFNT", 4);
    put16(v, sfnt + 4, 8);
    size_t names = v.size();
    std::vector<size_t> nameAt;
    for (const File& file : files) {
        nameAt.push_back(v.size() - names);
        v.insert(v.end(), file.name.begin(), file.name.end());
        v.push_back(0);
        align(v, 4);
    }
    align(v, 0x80);
    size_t data = v.size();
    put32(v, 12, static_cast<uint32_t>(data));
    for (size_t i = 0; i < count; ++i) {
        size_t begin = v.size() - data;
        v.insert(v.end(), files[i].data.begin(), files[i].data.end());
        size_t node = 0x20 + i * 16;
        put32(v, node, static_cast<uint32_t>(i * 7919));
        put32(v, node + 4, 0x01000000 | static_cast<uint32_t>(nameAt[i] / 4));
        put32(v, node + 8, static_cast<uint32_t>(begin));
        put32(v, node + 12, static_cast<uint32_t>(v.size() - data));
        align(v, 0x80);
    }
    put32(v, 8, static_cast<uint32_t>(v.size()));
    return v;
}

// Files end to end, then the table, as the browser's .oma packs inflate to.
Bytes makePackBlob(const std::vector<File>& files)
{
    Bytes v;
    std::vector<std::pair<size_t, size_t>> placed;
    for (const File& file : files) {
        align(v, 0x100);
        placed.push_back({ v.size(), file.data.size() });
        v.insert(v.end(), file.data.begin(), file.data.end());
    }
    align(v, 4);
    size_t table = v.size();
    v.resize(table + 4 + files.size() * 16, 0);
    put32(v, table, static_cast<uint32_t>(files.size()));
    size_t names = v.size();
    for (size_t i = 0; i < files.size(); ++i) {
        size_t entry = table + 4 + i * 16;
        put32(v, entry, static_cast<uint32_t>(files[i].name.size() + 1));
        put32(v, entry + 4, static_cast<uint32_t>(v.size() - names));
        put32(v, entry + 8, static_cast<uint32_t>(placed[i].first));
        put32(v, entry + 12, static_cast<uint32_t>(placed[i].second));
        v.insert(v.end(), files[i].name.begin(), files[i].name.end());
        v.push_back(0);
    }
    return v;
}

// A BFLIM: image bytes, then a FLIM header and an imag block for a width x height RGBA8 surface.
Bytes makeBflim(uint16_t width, uint16_t height, uint8_t fill)
{
    Bytes v(static_cast<size_t>(width) * height * 4, fill);
    size_t at = v.size();
    v.resize(at + 0x28, 0);
    memcpy(v.data() + at, "FLIM", 4);
    put16(v, at + 4, 0xfeff);
    put16(v, at + 6, 0x14);
    put32(v, at + 12, static_cast<uint32_t>(v.size()));
    put16(v, at + 16, 1);
    memcpy(v.data() + at + 0x14, "imag", 4);
    put32(v, at + 0x18, 0x10);
    put16(v, at + 0x1c, width);
    put16(v, at + 0x1e, height);
    put16(v, at + 0x20, 0x200);
    v[at + 0x22] = 9;
    v[at + 0x23] = 4 | (1 << 5);
    put32(v, at + 0x24, static_cast<uint32_t>(width) * height * 4);
    return v;
}

// A small BFSAR. Three sounds: SE_PCM (PCM16, pitch 1, 8 frames), SE_ADPCM (DSP-ADPCM, 14 frames, zero
// coefficients), SE_HALF (the PCM wave at pitch 0.5, resampled). Plus SE_MUTED at volume 0.

struct Builder {
    Bytes v;

    size_t here() const { return v.size(); }
    size_t grow(size_t bytes)
    {
        size_t at = v.size();
        v.resize(at + bytes, 0);
        return at;
    }
    void ref(size_t at, uint16_t type, int32_t offset)
    {
        put16(v, at, type);
        put32(v, at + 4, static_cast<uint32_t>(offset));
    }
    // A Nintendo F-file header with blocks blocks, their entries to fill in.
    size_t header(const char* magic, int blocks)
    {
        size_t at = grow(20 + 12 * blocks);
        memcpy(v.data() + at, magic, 4);
        put16(v, at + 4, 0xfeff);
        put16(v, at + 6, static_cast<uint16_t>(20 + 12 * blocks));
        put16(v, at + 16, static_cast<uint16_t>(blocks));
        return at;
    }
    void block(size_t file, int index, uint16_t type, size_t at)
    {
        put16(v, file + 20 + 12 * index, type);
        put32(v, file + 20 + 12 * index + 4, static_cast<uint32_t>(at - file));
    }
};

Bytes makeBfsar()
{
    Builder b;
    size_t fsar = b.header("FSAR", 3);
    const char* names[] = { "SE_PCM", "SE_ADPCM", "SE_HALF", "SE_MUTED" };

    // STRG: a reference to the string table, then the table.
    size_t strg = b.grow(8);
    memcpy(b.v.data() + strg, "STRG", 4);
    size_t strgRef = b.grow(8);
    size_t table = b.here();
    b.ref(strgRef, 0x2400, static_cast<int32_t>(table - (strg + 8)));
    b.grow(4 + 12 * 4);
    put32(b.v, table, 4);
    for (int i = 0; i < 4; ++i) {
        size_t text = b.here();
        size_t length = strlen(names[i]) + 1;
        b.grow(length);
        memcpy(b.v.data() + text, names[i], length);
        put32(b.v, table + 4 + 12 * i + 4, static_cast<uint32_t>(text - table));
        put32(b.v, table + 4 + 12 * i + 8, static_cast<uint32_t>(length));
    }
    align(b.v, 4);
    b.block(fsar, 0, 0x2000, strg);

    // INFO: eight table references, the tables, the entries.
    size_t infoBlock = b.grow(8);
    memcpy(b.v.data() + infoBlock, "INFO", 4);
    size_t info = b.grow(8 * 8);
    auto tableAt = [&](int slot, uint16_t type, int count) {
        size_t at = b.grow(4 + 8 * count);
        put32(b.v, at, static_cast<uint32_t>(count));
        b.ref(info + 8 * slot, type, static_cast<int32_t>(at - info));
        return at;
    };
    size_t sounds = tableAt(0, 0x2100, 4);
    tableAt(1, 0x2101, 0);
    size_t wars = tableAt(2, 0x2103, 1);
    size_t files = tableAt(3, 0x2106, 3);
    // file 0 the wave sound set, 1 the wave archive, 2 unused
    struct SoundSpec {
        uint8_t volume;
        uint32_t index;
    } specs[] = { { 127, 0 }, { 127, 1 }, { 127, 2 }, { 0, 0 } };
    for (int i = 0; i < 4; ++i) {
        size_t entry = b.grow(0x1c);
        b.ref(sounds + 4 + 8 * i, 0x2200, static_cast<int32_t>(entry - sounds));
        put32(b.v, entry, 0);
        b.v[entry + 8] = specs[i].volume;
        size_t detail = b.grow(4);
        put32(b.v, detail, specs[i].index);
        b.ref(entry + 0xc, 0x2202, static_cast<int32_t>(detail - entry));
        put32(b.v, entry + 0x14, 1);
        put32(b.v, entry + 0x18, static_cast<uint32_t>(i));
    }
    size_t warInfo = b.grow(4);
    put32(b.v, warInfo, 1);
    b.ref(wars + 4, 0x2207, static_cast<int32_t>(warInfo - wars));
    std::vector<size_t> fileLocations;
    for (int i = 0; i < 3; ++i) {
        size_t fileInfo = b.grow(8);
        size_t location = b.grow(8);
        b.ref(fileInfo, 0x220c, static_cast<int32_t>(location - fileInfo));
        b.ref(files + 4 + 8 * i, 0x220a, static_cast<int32_t>(fileInfo - files));
        fileLocations.push_back(location);
    }
    b.block(fsar, 1, 0x2001, infoBlock);

    // FILE: the wave sound set and the wave archive.
    size_t fileBlock = b.grow(8);
    memcpy(b.v.data() + fileBlock, "FILE", 4);
    size_t body = fileBlock + 8;
    b.block(fsar, 2, 0x2002, fileBlock);

    align(b.v, 0x20);
    size_t wsd = b.header("FWSD", 1);
    put32(b.v, fileLocations[0] + 4, static_cast<uint32_t>(wsd - body));
    size_t wsdInfoBlock = b.grow(8);
    b.block(wsd, 0, 0x6800, wsdInfoBlock);
    size_t wsdInfo = wsdInfoBlock + 8;
    b.grow(16);
    size_t ids = b.grow(4 + 8 * 2);
    b.ref(wsdInfo, 0x0100, static_cast<int32_t>(ids - wsdInfo));
    put32(b.v, ids, 2);
    put32(b.v, ids + 4, 0);
    put32(b.v, ids + 8, 0);
    put32(b.v, ids + 12, 0);
    put32(b.v, ids + 16, 1);
    size_t entries = b.grow(4 + 8 * 3);
    b.ref(wsdInfo + 8, 0x0101, static_cast<int32_t>(entries - wsdInfo));
    put32(b.v, entries, 3);
    struct Entry {
        float pitch;
        uint32_t wave;
    } specs2[] = { { 1.0f, 0 }, { 1.0f, 1 }, { 0.5f, 0 } };
    for (int i = 0; i < 3; ++i) {
        size_t data = b.grow(24);
        b.ref(entries + 4 + 8 * i, 0x4900, static_cast<int32_t>(data - entries));
        size_t waveInfo = b.grow(8);
        b.ref(data, 0x4901, static_cast<int32_t>(waveInfo - data));
        put32(b.v, waveInfo, 2);
        uint32_t bits;
        memcpy(&bits, &specs2[i].pitch, 4);
        put32(b.v, waveInfo + 4, bits);
        size_t notes = b.grow(12);
        b.ref(data + 16, 0x0101, static_cast<int32_t>(notes - data));
        put32(b.v, notes, 1);
        size_t note = b.grow(4);
        b.ref(notes + 4, 0x4902, static_cast<int32_t>(note - notes));
        put32(b.v, note, specs2[i].wave);
    }

    align(b.v, 0x20);
    size_t war = b.header("FWAR", 2);
    put32(b.v, fileLocations[1] + 4, static_cast<uint32_t>(war - body));
    size_t warInfoBlock = b.grow(8 + 4 + 12 * 2);
    b.block(war, 0, 0x6800, warInfoBlock);
    put32(b.v, warInfoBlock + 8, 2);
    size_t warFile = b.grow(8);
    b.block(war, 1, 0x6801, warFile);
    size_t warData = warFile + 8;

    // Wave 0: PCM16, 8 frames, 1000 * (i + 1), 32 kHz.
    align(b.v, 0x20);
    size_t wav0 = b.header("FWAV", 2);
    put32(b.v, warInfoBlock + 8 + 4 + 4, static_cast<uint32_t>(wav0 - warData));
    size_t wav0Info = b.grow(8 + 0x14 + 4 + 8);
    b.block(wav0, 0, 0x7000, wav0Info);
    b.v[wav0Info + 8] = 1;
    put32(b.v, wav0Info + 8 + 4, 32000);
    put32(b.v, wav0Info + 8 + 12, 8);
    size_t channels0 = wav0Info + 8 + 0x14;
    put32(b.v, channels0, 1);
    size_t channel0 = b.grow(16);
    b.ref(channels0 + 4, 0x7100, static_cast<int32_t>(channel0 - channels0));
    size_t wav0Data = b.grow(8 + 16);
    b.block(wav0, 1, 0x7001, wav0Data);
    b.ref(channel0, 0x1f00, 0);
    for (int i = 0; i < 8; ++i)
        put16(b.v, wav0Data + 8 + 2 * i, static_cast<uint16_t>(1000 * (i + 1)));

    // Wave 1: DSP-ADPCM, 14 frames, zero coefficients, scale 1 << 3, nibbles 1 then -1.
    align(b.v, 0x20);
    size_t wav1 = b.header("FWAV", 2);
    put32(b.v, warInfoBlock + 8 + 4 + 12 + 4, static_cast<uint32_t>(wav1 - warData));
    size_t wav1Info = b.grow(8 + 0x14 + 4 + 8);
    b.block(wav1, 0, 0x7000, wav1Info);
    b.v[wav1Info + 8] = 2;
    put32(b.v, wav1Info + 8 + 4, 48000);
    put32(b.v, wav1Info + 8 + 12, 14);
    size_t channels1 = wav1Info + 8 + 0x14;
    put32(b.v, channels1, 1);
    size_t channel1 = b.grow(16);
    b.ref(channels1 + 4, 0x7100, static_cast<int32_t>(channel1 - channels1));
    size_t dsp = b.grow(40);
    b.ref(channel1 + 8, 0x0300, static_cast<int32_t>(dsp - channel1));
    size_t wav1Data = b.grow(8 + 8);
    b.block(wav1, 1, 0x7001, wav1Data);
    b.ref(channel1, 0x1f00, 0);
    b.v[wav1Data + 8] = 0x03;
    for (int i = 0; i < 7; ++i)
        b.v[wav1Data + 9 + i] = 0x1f;

    put32(b.v, fsar + 12, static_cast<uint32_t>(b.v.size()));
    return b.v;
}

void testSounds()
{
    Bytes archive = makeBfsar();
    std::vector<std::string> names;
    std::string why;
    check(soundNames(archive.data(), archive.size(), names, why), "sound names read");
    check(names.size() == 4 && names[0] == "SE_PCM" && names[3] == "SE_MUTED", "sound names in order");

    std::vector<RenderedSound> sounds;
    std::vector<std::string> skipped;
    check(renderSounds(archive.data(), archive.size(), { "SE_PCM", "SE_ADPCM", "SE_HALF", "SE_MUTED", "SE_NONE" }, sounds, skipped, why),
        "sounds render");
    check(sounds.size() == 3, "three sounds render");
    check(skipped.size() == 2, "muted and missing are skipped");
    if (sounds.size() == 3) {
        check(sounds[0].name == "SE_PCM" && sounds[0].rate == 32000 && sounds[0].samples.size() == 8, "PCM16 wave shape");
        check(sounds[0].samples[0] == 1000 && sounds[0].samples[7] == 8000, "PCM16 samples");
        // Each nibble times 8 << 11, plus 1024, shifted down 11: 8 or -8, no history with zero
        // coefficients.
        bool adpcm = sounds[1].rate == 48000 && sounds[1].samples.size() == 14;
        for (size_t i = 0; adpcm && i < 14; ++i)
            adpcm = sounds[1].samples[i] == (i % 2 ? -8 : 8);
        check(adpcm, "ADPCM decodes");
        // Pitch 0.5 gives a 16 kHz clip of the same samples.
        check(sounds[2].rate == 16000 && sounds[2].samples.size() == 8 && sounds[2].samples[3] == 4000, "pitched wave rate");
    }

    // Every cut and every one-byte change: no crash, and either a sound or a reason.
    size_t rendered = 0;
    for (size_t cut = 0; cut < archive.size(); ++cut) {
        renderSounds(archive.data(), cut, { "SE_PCM", "SE_ADPCM", "SE_HALF" }, sounds, skipped, why);
        rendered += sounds.size();
    }
    check(rendered < 3 * archive.size(), "cut archives don't all render");
    for (size_t at = 0; at < archive.size(); ++at) {
        Bytes broken = archive;
        broken[at] ^= 0xa5;
        renderSounds(broken.data(), broken.size(), { "SE_PCM", "SE_ADPCM", "SE_HALF" }, sounds, skipped, why);
        for (const RenderedSound& sound : sounds)
            check(sound.samples.size() <= kMaxSoundFrames, "corrupted sound stays under the frame cap");
    }
    Bytes big(kMaxSoundArchive + 1, 0);
    check(!renderSounds(big.data(), big.size(), { "SE_PCM" }, sounds, skipped, why), "oversized archive refused");
}

// A BFSAR with two sequence sounds on one looped wave (100 frames at 1 kHz, 1000 for the first 50 and 2000
// for the last 50, looping from frame 50). SE_HELD holds one note for 96 ticks, a second at the default tempo,
// and SE_SHORT holds it for 3 ticks, less than the wave. With a steep pitch, SE_HELD plays key 60 for 3 ticks
// first and then key 61, which the bank plays at that pitch, for the 96.
Bytes makeSequenceBfsar(float steep = 0)
{
    Builder b;
    size_t fsar = b.header("FSAR", 3);
    const char* names[] = { "SE_HELD", "SE_SHORT" };

    size_t strg = b.grow(8);
    memcpy(b.v.data() + strg, "STRG", 4);
    size_t strgRef = b.grow(8);
    size_t table = b.here();
    b.ref(strgRef, 0x2400, static_cast<int32_t>(table - (strg + 8)));
    b.grow(4 + 12 * 2);
    put32(b.v, table, 2);
    for (int i = 0; i < 2; ++i) {
        size_t text = b.here();
        size_t length = strlen(names[i]) + 1;
        b.grow(length);
        memcpy(b.v.data() + text, names[i], length);
        put32(b.v, table + 4 + 12 * i + 4, static_cast<uint32_t>(text - table));
        put32(b.v, table + 4 + 12 * i + 8, static_cast<uint32_t>(length));
    }
    align(b.v, 4);
    b.block(fsar, 0, 0x2000, strg);

    size_t infoBlock = b.grow(8);
    memcpy(b.v.data() + infoBlock, "INFO", 4);
    size_t info = b.grow(8 * 8);
    auto tableAt = [&](int slot, uint16_t type, int count) {
        size_t at = b.grow(4 + 8 * count);
        put32(b.v, at, static_cast<uint32_t>(count));
        b.ref(info + 8 * slot, type, static_cast<int32_t>(at - info));
        return at;
    };
    size_t sounds = tableAt(0, 0x2100, 2);
    size_t banks = tableAt(1, 0x2101, 1);
    size_t wars = tableAt(2, 0x2103, 1);
    size_t files = tableAt(3, 0x2106, 3);
    // file 0 the sequence, 1 the bank, 2 the wave archive
    const uint32_t starts[] = { 0, steep ? 7u : 4u };
    for (int i = 0; i < 2; ++i) {
        size_t entry = b.grow(0x1c);
        b.ref(sounds + 4 + 8 * i, 0x2200, static_cast<int32_t>(entry - sounds));
        put32(b.v, entry, 0);
        b.v[entry + 8] = 127;
        size_t detail = b.grow(24);
        size_t bankTable = b.grow(8);
        put32(b.v, bankTable, 1);
        put32(b.v, bankTable + 4, 0);
        b.ref(detail, 0x0100, static_cast<int32_t>(bankTable - detail));
        put32(b.v, detail + 12, 1);
        put32(b.v, detail + 16, starts[i]);
        b.ref(entry + 0xc, 0x2203, static_cast<int32_t>(detail - entry));
        put32(b.v, entry + 0x14, 1);
        put32(b.v, entry + 0x18, static_cast<uint32_t>(i));
    }
    size_t bankInfo = b.grow(4);
    put32(b.v, bankInfo, 1);
    b.ref(banks + 4, 0x2205, static_cast<int32_t>(bankInfo - banks));
    size_t warInfo = b.grow(4);
    put32(b.v, warInfo, 2);
    b.ref(wars + 4, 0x2207, static_cast<int32_t>(warInfo - wars));
    std::vector<size_t> fileLocations;
    for (int i = 0; i < 3; ++i) {
        size_t fileInfo = b.grow(8);
        size_t location = b.grow(8);
        b.ref(fileInfo, 0x220c, static_cast<int32_t>(location - fileInfo));
        b.ref(files + 4 + 8 * i, 0x220a, static_cast<int32_t>(fileInfo - files));
        fileLocations.push_back(location);
    }
    b.block(fsar, 1, 0x2001, infoBlock);

    size_t fileBlock = b.grow(8);
    memcpy(b.v.data() + fileBlock, "FILE", 4);
    size_t body = fileBlock + 8;
    b.block(fsar, 2, 0x2002, fileBlock);

    // The sequence: a note of key 60 and velocity 127, held 96 ticks, and another held 3, each then ends.
    align(b.v, 0x20);
    size_t fseq = b.header("FSEQ", 1);
    put32(b.v, fileLocations[0] + 4, static_cast<uint32_t>(fseq - body));
    size_t seqBlock = b.grow(8 + (steep ? 12 : 8));
    b.block(fseq, 0, 0x5000, seqBlock);
    const uint8_t program[] = { 0x3c, 0x7f, 0x60, 0xff, 0x3c, 0x7f, 0x03, 0xff };
    const uint8_t steepProgram[] = { 0x3c, 0x7f, 0x03, 0x3d, 0x7f, 0x60, 0xff, 0x3c, 0x7f, 0x03, 0xff };
    if (steep)
        memcpy(b.v.data() + seqBlock + 8, steepProgram, sizeof(steepProgram));
    else
        memcpy(b.v.data() + seqBlock + 8, program, sizeof(program));

    // The bank: one instrument, every key and velocity on wave 0, key 60 at volume 127.
    align(b.v, 0x20);
    size_t fbnk = b.header("FBNK", 1);
    put32(b.v, fileLocations[1] + 4, static_cast<uint32_t>(fbnk - body));
    size_t bankBlock = b.grow(8);
    b.block(fbnk, 0, 0x5800, bankBlock);
    size_t bankBody = bankBlock + 8;
    b.grow(16);
    size_t ids = b.grow(4 + 8);
    b.ref(bankBody, 0x0100, static_cast<int32_t>(ids - bankBody));
    put32(b.v, ids, 1);
    put32(b.v, ids + 4, 0);
    put32(b.v, ids + 8, 0);
    size_t instruments = b.grow(4 + 8);
    b.ref(bankBody + 8, 0x0101, static_cast<int32_t>(instruments - bankBody));
    put32(b.v, instruments, 1);
    size_t instrument = b.grow(8);
    b.ref(instruments + 4, 0x6000, static_cast<int32_t>(instrument - instruments));
    if (steep) {
        // Two key ranges: up to 60 at pitch 1, up to 127 at the steep pitch, both on wave 0.
        size_t ranges = b.grow(4 + 4 + 16);
        b.ref(instrument, 0x6001, static_cast<int32_t>(ranges - instrument));
        put32(b.v, ranges, 2);
        b.v[ranges + 4] = 60;
        b.v[ranges + 5] = 127;
        const float pitches[] = { 1.0f, steep };
        for (int i = 0; i < 2; ++i) {
            size_t keyRegion = b.grow(8);
            b.ref(ranges + 8 + 8 * i, 0x6000, static_cast<int32_t>(keyRegion - ranges));
            size_t velocityChunk = b.grow(8);
            b.ref(keyRegion, 0x6000, static_cast<int32_t>(velocityChunk - keyRegion));
            size_t velocityRegion = b.grow(8 + 12);
            b.ref(velocityChunk, 0x6000, static_cast<int32_t>(velocityRegion - velocityChunk));
            put32(b.v, velocityRegion, 0);
            put32(b.v, velocityRegion + 4, 1 | 2 | 8);
            put32(b.v, velocityRegion + 8, 60);
            put32(b.v, velocityRegion + 12, 127);
            uint32_t bits;
            memcpy(&bits, &pitches[i], 4);
            put32(b.v, velocityRegion + 16, bits);
        }
    }
    size_t keyChunk = b.grow(8);
    if (!steep)
        b.ref(instrument, 0x6000, static_cast<int32_t>(keyChunk - instrument));
    size_t keyRegion = b.grow(8);
    b.ref(keyChunk, 0x6000, static_cast<int32_t>(keyRegion - keyChunk));
    size_t velocityChunk = b.grow(8);
    b.ref(keyRegion, 0x6000, static_cast<int32_t>(velocityChunk - keyRegion));
    size_t velocityRegion = b.grow(8 + 8);
    b.ref(velocityChunk, 0x6000, static_cast<int32_t>(velocityRegion - velocityChunk));
    put32(b.v, velocityRegion, 0);
    put32(b.v, velocityRegion + 4, 3);
    put32(b.v, velocityRegion + 8, 60);
    put32(b.v, velocityRegion + 12, 127);

    // The wave archive: PCM16, 100 frames at 1 kHz, looping from frame 50.
    align(b.v, 0x20);
    size_t war = b.header("FWAR", 2);
    put32(b.v, fileLocations[2] + 4, static_cast<uint32_t>(war - body));
    size_t warInfoBlock = b.grow(8 + 4 + 12);
    b.block(war, 0, 0x6800, warInfoBlock);
    put32(b.v, warInfoBlock + 8, 1);
    size_t warFile = b.grow(8);
    b.block(war, 1, 0x6801, warFile);
    size_t warData = warFile + 8;
    align(b.v, 0x20);
    size_t wav = b.header("FWAV", 2);
    put32(b.v, warInfoBlock + 8 + 4 + 4, static_cast<uint32_t>(wav - warData));
    size_t wavInfo = b.grow(8 + 0x14 + 4 + 8);
    b.block(wav, 0, 0x7000, wavInfo);
    b.v[wavInfo + 8] = 1;
    b.v[wavInfo + 8 + 1] = 1;
    put32(b.v, wavInfo + 8 + 4, 1000);
    put32(b.v, wavInfo + 8 + 8, 50);
    put32(b.v, wavInfo + 8 + 12, 100);
    size_t channels = wavInfo + 8 + 0x14;
    put32(b.v, channels, 1);
    size_t channel = b.grow(16);
    b.ref(channels + 4, 0x7100, static_cast<int32_t>(channel - channels));
    size_t wavData = b.grow(8 + 200);
    b.block(wav, 1, 0x7001, wavData);
    b.ref(channel, 0x1f00, 0);
    for (int i = 0; i < 100; ++i)
        put16(b.v, wavData + 8 + 2 * i, i < 50 ? 1000 : 2000);

    put32(b.v, fsar + 12, static_cast<uint32_t>(b.v.size()));
    return b.v;
}

void testHeldLoop()
{
    Bytes archive = makeSequenceBfsar();
    std::vector<RenderedSound> sounds;
    std::vector<std::string> skipped;
    std::string why;
    check(renderSounds(archive.data(), archive.size(), { "SE_HELD", "SE_SHORT" }, sounds, skipped, why), "sequence sounds render");
    if (sounds.size() != 2) {
        check(false, "both sequence sounds render");
        return;
    }
    const RenderedSound& held = sounds[0];
    const RenderedSound& brief = sounds[1];
    // A note shorter than its wave plays the wave once.
    check(brief.rate == 1000 && brief.samples.size() == 100, "a short note plays its wave once");
    check(brief.samples[0] == 1000 && brief.samples[99] == 2000, "a short note's samples are the wave's");
    // A note held a second goes on for a second: the wave, then its loop over and over, the last 30 ms fading.
    check(held.samples.size() >= 990 && held.samples.size() <= 1000, "a held note lasts as long as it's held");
    check(held.samples[0] == 1000 && held.samples[49] == 1000 && held.samples[50] == 2000, "a held note starts as its wave");
    bool sustained = held.samples.size() > 970;
    for (size_t i = 100; sustained && i < 960; ++i)
        sustained = held.samples[i] == 2000;
    check(sustained, "a held note repeats the loop, no silence");
    size_t quiet = 0;
    for (int16_t sample : held.samples)
        quiet += std::abs(sample) <= 2;
    check(quiet == 0, "a held note has no silent frames");
    bool fades = held.samples.size() > 970;
    for (size_t i = held.samples.size() - 28; fades && i < held.samples.size(); ++i)
        fades = held.samples[i] < held.samples[i - 1];
    check(fades, "a held note fades out over its last 30 ms");
}

// A held note pitched far above the sound's rate: the loop is read straight into the note's frames,
// so it renders a second's worth or says why, without first repeating the loop step times over.
void testSteepHeldLoop()
{
    std::vector<RenderedSound> sounds;
    std::vector<std::string> skipped;
    std::string why;
    Bytes archive = makeSequenceBfsar(1.0e12f);
    bool rendered = renderSounds(archive.data(), archive.size(), { "SE_HELD" }, sounds, skipped, why);
    check(rendered && sounds.size() == 1, "a steep held note renders");
    if (rendered && sounds.size() == 1)
        check(sounds[0].rate == 1000 && sounds[0].samples.size() >= 1000 && sounds[0].samples.size() <= 1040, "a steep held note lasts its 3 ticks wait and its second");
    archive = makeSequenceBfsar(3.0e38f);
    check(!renderSounds(archive.data(), archive.size(), { "SE_HELD" }, sounds, skipped, why) || sounds.empty(),
        "a held note too steep to read is refused");
}

void testPack()
{
    Bytes texture = makeBflim(4, 4, 0x33);
    Bytes sarc = makeSarc({ { "blyt/MainDrc.bflyt", filled(40, 1) }, { "timg/BgTile^s.bflim", texture } });
    Bytes blob = makePackBlob({ { "layouts/bodies/MainDrc.arc", sarc }, { "g3ds/models/MiiBodyMid.bfres", filled(64, 2) } });
    std::vector<PackEntry> table;
    std::string why;
    check(readPackTable(blob.data(), blob.size(), table, why) && table.size() == 2, "pack table reads");
    check(table.size() == 2 && table[0].name == "layouts/bodies/MainDrc.arc" && table[0].size == sarc.size(), "pack entry");
    std::vector<PackEntry> entries;
    check(readSarc(sarc.data(), sarc.size(), entries, why) && entries.size() == 2, "SARC reads");
    check(entries.size() == 2 && entries[1].name == "timg/BgTile^s.bflim" && entries[1].size == texture.size(), "SARC entry");
    check(entries.size() == 2 && !memcmp(sarc.data() + entries[1].offset, texture.data(), texture.size()), "SARC entry bytes");

    Bytes packed = deflated(blob);
    Bytes out;
    check(inflateBounded(packed.data(), packed.size(), kMaxPackInflated, out, why) && out == blob, "pack inflates");
    check(!inflateBounded(packed.data(), packed.size(), blob.size() - 1, out, why), "inflate refuses past its cap");
    check(inflateBounded(packed.data(), packed.size(), blob.size(), out, why), "inflate to exactly the cap");
    check(!inflateBounded(packed.data(), packed.size() / 2, kMaxPackInflated, out, why) && why == "stream is cut short", "cut stream");
    Bytes notZlib(64, 0x42);
    check(!inflateBounded(notZlib.data(), notZlib.size(), kMaxPackInflated, out, why), "not a zlib stream");

    for (size_t cut = 0; cut < sarc.size(); ++cut)
        check(!readSarc(sarc.data(), cut, entries, why), "cut SARC refused");
    for (size_t at = 0; at < sarc.size(); ++at) {
        Bytes broken = sarc;
        broken[at] ^= 0xff;
        if (readSarc(broken.data(), broken.size(), entries, why)) {
            for (const PackEntry& entry : entries)
                check(entry.offset + entry.size <= broken.size(), "corrupted SARC entries stay inside");
        }
    }
    for (size_t cut = 0; cut + 1 < blob.size(); cut += 7) {
        if (readPackTable(blob.data(), cut, table, why)) {
            for (const PackEntry& entry : table)
                check(entry.offset + entry.size <= cut, "cut pack entries stay inside");
        }
    }
    // Each field near the table set huge in turn.
    for (size_t i = blob.size() > 160 ? (blob.size() - 160) & ~static_cast<size_t>(3) : 0; i + 4 <= blob.size(); i += 4) {
        Bytes probe = blob;
        put32(probe, i, 0x7fffffff);
        if (readPackTable(probe.data(), probe.size(), table, why)) {
            for (const PackEntry& entry : table)
                check(entry.offset + entry.size <= probe.size(), "pack entries with a bad field stay inside");
        }
    }

    BflimInfo info;
    check(readBflim(texture.data(), texture.size(), info), "BFLIM footer reads");
    check(info.width == 4 && info.height == 4 && info.surfaceFormat == 0x1a && info.tileMode == 4 && info.swizzle == 0x100
            && info.imageSize == 64 && info.compMap == 0x00010203,
        "BFLIM surface settings");
    check(!readBflim(texture.data(), 0x27, info), "short BFLIM refused");
    Bytes wrongSize = texture;
    put32(wrongSize, wrongSize.size() - 4, 0x10000);
    check(!readBflim(wrongSize.data(), wrongSize.size(), info), "BFLIM image past its file refused");
}

// The title and the packed folder in memory. Counts begin and end, and any read outside them.
class MemoryFiles : public AssetFiles {
public:
    std::map<std::string, Bytes> files;
    bool open = true;
    bool begun = false;
    int begins = 0;
    int ends = 0;
    int readsOutside = 0;
    std::vector<std::string> asked;
    std::vector<std::string> readPaths;

    bool begin(std::string& why) override
    {
        ++begins;
        if (!open) {
            why = "no way in";
            return false;
        }
        begun = true;
        return true;
    }
    int64_t size(const std::string& path) override
    {
        asked.push_back(path);
        if (!begun)
            ++readsOutside;
        auto found = files.find(path);
        return found == files.end() ? -6 : static_cast<int64_t>(found->second.size());
    }
    int read(const std::string& path, size_t cap, Bytes& out) override
    {
        out.clear();
        readPaths.push_back(path);
        if (!begun)
            ++readsOutside;
        auto found = files.find(path);
        if (found == files.end())
            return -6;
        if (found->second.size() > cap)
            return kAssetTooBig;
        out = found->second;
        return 0;
    }
    int list(const std::string& path, std::vector<std::string>& names) override
    {
        names.clear();
        std::string prefix = path + "/";
        for (const auto& [name, data] : files) {
            if (name.compare(0, prefix.size(), prefix))
                continue;
            std::string rest = name.substr(prefix.size());
            rest = rest.substr(0, rest.find('/'));
            if (names.empty() || names.back() != rest)
                names.push_back(rest);
        }
        return names.empty() ? -6 : 0;
    }
    void end() override
    {
        ++ends;
        begun = false;
    }
    const char* route() const override { return name; }
    const char* name = "";
};

struct TitleContent {
    Bytes initial;
    Bytes preload;
};

TitleContent makeTitleContent()
{
    Bytes main = makeSarc({ { "blyt/MainDrc.bflyt", filled(40, 1) }, { "timg/BgTile^s.bflim", makeBflim(4, 4, 0x10) },
        { "timg/BgLine^s.bflim", makeBflim(8, 4, 0x11) } });
    Bytes toolbar = makeSarc({ { "blyt/Toolbar.bflyt", filled(40, 1) }, { "timg/BtnBack^t.bflim", makeBflim(4, 8, 0x12) } });
    Bytes start = makeSarc({ { "timg/DummyFavicon^o.bflim", makeBflim(4, 4, 0x13) }, { "anim/BmStartPage_Select.bflan", filled(12, 3) } });
    TitleContent content;
    content.initial = deflated(makePackBlob({ { "message/US_English/surf.msbt", filled(32, 4) }, { "layouts/bodies/MainDrc.arc", main } }));
    content.preload = deflated(makePackBlob({ { "g3ds/models/MiiBodyMid.bfres", filled(96, 5) }, { "layouts/parts/Toolbar.arc", toolbar },
        { "layouts/parts/BmStartPage.arc", start }, { "g3ds/models/MiiAnim.bfres", filled(80, 6) } }));
    return content;
}

void addTitle(MemoryFiles& files, const char* id, const TitleContent& content)
{
    std::string base = std::string(id) + "/content/";
    files.files[base + "initial.oma"] = content.initial;
    files.files[base + "preload.oma"] = content.preload;
    files.files[base + "layouts/parts/CanvasMpInline.arc"] = deflated(makeSarc({ { "timg/Play^s.bflim", makeBflim(4, 4, 0x14) } }));
    files.files[base + "sound/wiiu_surf.bfsar"] = makeBfsar();
    files.files[base + "browser/Skin.dat"] = filled(300, 7);
    files.files[base + "browser/UserCss.dat"] = Bytes { 'd', 'a', 't', 'a', ':' };
    files.files[base + "browser/error.html"] = Bytes { '<', 'p', '>', '%', 's' };
    files.files[base + "mediaplayer/AudioOnly.gtx"] = Bytes { 'G', 'f', 'x', '2' };
}

void addPacked(MemoryFiles& files)
{
    files.files["ui/layouts/MainDrc/timg/BgTile^s.bflim"] = makeBflim(4, 4, 0x20);
    files.files["ui/layouts/Other/timg/Thing^s.bflim"] = makeBflim(4, 4, 0x21);
    files.files["browser/Skin.dat"] = filled(200, 8);
    files.files["browser/UserCss.dat"] = Bytes { 'p' };
    files.files["browser/error.html"] = Bytes { 'p' };
    files.files["browser/DummyFavicon.png"] = Bytes { 0x89, 'P', 'N', 'G' };
    files.files["mediaplayer/AudioOnly.gtx"] = Bytes { 'G', 'f', 'x', '2' };
    // A one-entry sound pack, SE_PACKED at 32 kHz, 2 frames.
    Bytes pack(12 + 48, 0);
    memcpy(pack.data(), "BSND", 4);
    put32(pack, 4, 1);
    put32(pack, 8, 1);
    memcpy(pack.data() + 12, "SE_PACKED", 9);
    put32(pack, 12 + 32, 32000);
    put32(pack, 12 + 36, 2);
    put32(pack, 12 + 40, 64);
    pack.resize(64 + 4, 0);
    put16(pack, 64, 0x0102);
    put16(pack, 66, 0xfffe);
    files.files["browser/sounds.bin"] = pack;
}

struct Run {
    MemoryFiles title;
    MemoryFiles packed;
    std::vector<std::string> lines;
    NativeAssets assets { title, packed };

    // With cache, the title cache is on and gets those bytes first.
    void load(AssetSource source, std::vector<std::string> layouts = {}, const Bytes* cache = nullptr)
    {
        if (cache)
            assets.useCache(*cache);
        NativeAssetsConfig config;
        config.source = source;
        config.layouts = std::move(layouts);
        config.log = [this](const std::string& line) { lines.push_back(line); };
        assets.load(config);
    }
    bool logged(const char* text) const
    {
        for (const std::string& line : lines) {
            if (line.find(text) != std::string::npos)
                return true;
        }
        return false;
    }
    void dump() const
    {
        for (const std::string& line : lines)
            printf("  %s\n", line.c_str());
    }
};

void testTitleOrder()
{
    TitleContent content = makeTitleContent();
    {
        Run run;
        addTitle(run.title, "1001210a", content);
        addTitle(run.title, "1001220a", content);
        run.load(AssetSource::Title);
        check(run.assets.titleId() == 0x1001210a && !strcmp(run.assets.region(), "US"), "US first");
        check(run.logged("title 1001210a (US)"), "US logged");
    }
    {
        Run run;
        addTitle(run.title, "1001220a", content);
        addTitle(run.title, "1001200a", content);
        run.load(AssetSource::Title);
        check(run.assets.titleId() == 0x1001220a && !strcmp(run.assets.region(), "EU"), "EU before JP");
        check(run.logged("title 1001220a (EU), before it US -6"), "EU logged with US's status");
    }
    {
        Run run;
        addTitle(run.title, "1001200a", content);
        run.load(AssetSource::Title);
        check(run.assets.titleId() == 0x1001200a, "JP last");
        check(run.logged("before it US -6, EU -6"), "JP logged with both statuses");
        check(run.title.asked.size() >= 3 && run.title.asked[0] == "1001210a/content/preload.oma"
                && run.title.asked[1] == "1001220a/content/preload.oma" && run.title.asked[2] == "1001200a/content/preload.oma",
            "titles tried US, EU, JP");
    }
    {
        Run run;
        run.load(AssetSource::Title);
        check(run.assets.titleId() == 0, "no title");
        check(run.logged("no browser title (US -6, EU -6, JP -6)"), "missing title logged");
        check(!run.assets.open("skin") && !run.assets.open("favicon"), "nothing found without a title");
        check(run.assets.report(AssetFamily::Skin).source == "none", "family reports none");
        check(run.logged("skin not found (title: no browser title)"), "not found logged with why");
        check(run.title.ends == 1 && run.packed.begins == 0, "title closed, packed never opened");
    }
}

void testTitleSource()
{
    Run run;
    addTitle(run.title, "1001210a", makeTitleContent());
    addPacked(run.packed);
    run.load(AssetSource::Title);
    check(run.title.begins == 1 && run.title.ends == 1, "title begun and ended once");
    check(run.packed.begins == 0, "packed folder not touched");
    std::vector<std::string> textures = run.assets.names(AssetFamily::Texture);
    check(textures.size() == 5, "every layout's textures");
    const Asset* tile = run.assets.open("layouts/MainDrc/timg/BgTile^s.bflim");
    check(tile && tile->format == AssetFormat::Bflim && tile->fromTitle && tile->bytes == makeBflim(4, 4, 0x10), "texture by name");
    check(run.assets.open("layouts/CanvasMpInline/timg/Play^s.bflim"), "loose archive's texture");
    const Asset* favicon = run.assets.open("favicon");
    check(favicon && favicon->format == AssetFormat::Bflim && favicon->bytes == makeBflim(4, 4, 0x13), "favicon from the title");
    const Asset* body = run.assets.open("g3ds/models/MiiBodyMid.bfres");
    check(body && body->format == AssetFormat::Bfres && body->bytes == filled(96, 5), "Mii body");
    check(run.assets.names(AssetFamily::Mii).size() == 2, "only the Mii files there");
    const Asset* skin = run.assets.open("skin");
    check(skin && skin->bytes == filled(300, 7), "skin from the title");
    check(run.assets.open("usercss") && run.assets.open("error") && run.assets.open("audioonly"), "loose files");
    check(run.assets.names(AssetFamily::Sound).size() == 3, "every event but the muted one");
    const Asset* pcm = run.assets.open("sound/SE_PCM");
    check(pcm && pcm->format == AssetFormat::Pcm16 && pcm->rate == 32000 && pcm->samples.size() == 8, "sound by name");
    check(run.title.readsOutside == 0, "no title read outside begin and end");
    check(run.logged("textures from title 1001210a, 5,"), "texture family line");
    check(run.logged("sounds from title 1001210a, 3,"), "sound family line");
    check(run.logged("title 1001210a preload.oma: ") && run.logged("4 files, 2 archives, 4 entries"), "pack line");
    // open() after load only looks in memory.
    run.title.files.clear();
    check(run.assets.open("skin") != nullptr, "open after the title is gone");
}

// The title's two routes: the first can't begin, the second may. Mocha-then-plain on the console.
void testFallbackRoute()
{
    TitleContent content = makeTitleContent();
    {
        MemoryFiles mocha, plain, packed;
        mocha.name = "mocha";
        plain.name = "plain";
        mocha.open = false;
        addTitle(plain, "1001210a", content);
        FallbackFiles routes(mocha, plain);
        NativeAssets assets(routes, packed);
        std::vector<std::string> lines;
        NativeAssetsConfig config;
        config.source = AssetSource::Title;
        config.log = [&](const std::string& line) { lines.push_back(line); };
        assets.load(config);
        bool routeLine = false;
        for (const std::string& line : lines)
            routeLine = routeLine || line == "assets: title 1001210a (US) through plain files";
        check(routeLine, "plain route named in the title line");
        check(mocha.begins == 1 && mocha.ends == 0 && plain.begins == 1 && plain.ends == 1, "mocha tried, plain begun and ended");
        check(assets.open("skin") != nullptr && assets.names(AssetFamily::Texture).size() == 5, "everything read through plain files");
        check(plain.readsOutside == 0, "no plain read outside begin and end");
    }
    {
        MemoryFiles mocha, plain, packed;
        mocha.name = "mocha";
        plain.name = "plain";
        addTitle(mocha, "1001210a", content);
        addTitle(plain, "1001210a", content);
        FallbackFiles routes(mocha, plain);
        NativeAssets assets(routes, packed);
        std::vector<std::string> lines;
        NativeAssetsConfig config;
        config.source = AssetSource::Title;
        config.log = [&](const std::string& line) { lines.push_back(line); };
        assets.load(config);
        bool routeLine = false;
        for (const std::string& line : lines)
            routeLine = routeLine || line == "assets: title 1001210a (US) through mocha files";
        check(routeLine, "mocha route first and named");
        check(plain.begins == 0 && mocha.ends == 1, "plain never opened when mocha works");
    }
    {
        // Plain begins but its reads fail: not found, with the status, and the plain route still ends.
        MemoryFiles mocha, plain, packed;
        mocha.name = "mocha";
        plain.name = "plain";
        mocha.open = false;
        FallbackFiles routes(mocha, plain);
        NativeAssets assets(routes, packed);
        std::vector<std::string> lines;
        NativeAssetsConfig config;
        config.source = AssetSource::Title;
        config.log = [&](const std::string& line) { lines.push_back(line); };
        assets.load(config);
        bool missing = false;
        for (const std::string& line : lines)
            missing = missing || line.find("no browser title (US -6, EU -6, JP -6)") != std::string::npos;
        check(missing, "failing plain reads log the statuses");
        check(!assets.open("skin") && plain.ends == 1, "nothing found, plain ended");
    }
    {
        MemoryFiles mocha, plain, packed;
        mocha.open = false;
        plain.open = false;
        FallbackFiles routes(mocha, plain);
        NativeAssets assets(routes, packed);
        std::vector<std::string> lines;
        NativeAssetsConfig config;
        config.source = AssetSource::Title;
        config.log = [&](const std::string& line) { lines.push_back(line); };
        assets.load(config);
        bool both = false;
        for (const std::string& line : lines)
            both = both || line == "assets: title source off: no way in; no way in";
        check(both, "both failing logs both reasons");
        check(assets.titleId() == 0 && !assets.open("skin"), "nothing without either route");
        check(mocha.ends == 0 && plain.ends == 0, "no end without a begin");
    }
}

void testPackedAndAuto()
{
    {
        Run run;
        addTitle(run.title, "1001210a", makeTitleContent());
        addPacked(run.packed);
        run.load(AssetSource::Packed);
        check(run.title.begins == 0, "packed source never opens the title");
        check(run.assets.names(AssetFamily::Texture).size() == 2, "packed textures");
        const Asset* favicon = run.assets.open("favicon");
        check(favicon && favicon->format == AssetFormat::Png && !favicon->fromTitle, "packed favicon is the PNG");
        const Asset* sound = run.assets.open("sound/SE_PACKED");
        check(sound && sound->rate == 32000 && sound->samples.size() == 2 && sound->samples[0] == 0x0102 && sound->samples[1] == -2,
            "packed sound");
        check(run.logged("textures from packed, 2,"), "packed family line");
        check(run.logged("Mii models not found (packed: g3ds/models/MiiBodyMid.bfres -6"), "packed miss logged");
    }
    {
        // No title: everything comes from the packed folder.
        Run run;
        addPacked(run.packed);
        run.load(AssetSource::Auto);
        check(run.assets.open("skin") && run.assets.open("skin")->bytes == filled(200, 8), "auto falls back to packed");
        check(run.assets.report(AssetFamily::Skin).source == "packed", "auto reports packed");
    }
    {
        // The title has no skin: that family alone comes from the packed folder.
        Run run;
        addTitle(run.title, "1001210a", makeTitleContent());
        run.title.files.erase("1001210a/content/browser/Skin.dat");
        addPacked(run.packed);
        run.load(AssetSource::Auto);
        check(run.assets.report(AssetFamily::Skin).source == "packed", "missing family from packed");
        check(run.assets.report(AssetFamily::Texture).source == "title 1001210a", "the rest from the title");
        check(run.assets.names(AssetFamily::Texture).size() == 5, "packed textures not mixed in");
        check(run.packed.begins == 1 && run.packed.ends == 1, "packed begun and ended once");
    }
    {
        // No Mocha: the title source is off, and auto uses the packed folder.
        Run run;
        run.title.open = false;
        addTitle(run.title, "1001210a", makeTitleContent());
        addPacked(run.packed);
        run.load(AssetSource::Auto);
        check(run.logged("title source off: no way in"), "title source off logged");
        check(run.title.ends == 0, "no end without a begin");
        check(run.assets.report(AssetFamily::Texture).source == "packed", "packed when the title is off");
    }
    {
        // Neither has it.
        Run run;
        run.load(AssetSource::Auto);
        check(!run.assets.open("layouts/MainDrc/timg/BgTile^s.bflim") && !run.assets.open("sound/SE_PCM"), "not found from both");
        check(run.logged("textures not found (title: no browser title; packed: ui/layouts -6)"), "both misses logged");
    }
}

void testFiltersAndBounds()
{
    {
        Run run;
        addTitle(run.title, "1001210a", makeTitleContent());
        run.load(AssetSource::Title, { "Toolbar" });
        check(run.assets.names(AssetFamily::Texture).size() == 1, "layout filter");
        check(run.assets.open("favicon") != nullptr, "favicon kept outside the filter");
    }
    {
        // Families left out of the request keep nothing from the title's packs.
        auto only = [](unsigned families) {
            auto run = std::make_unique<Run>();
            addTitle(run->title, "1001210a", makeTitleContent());
            NativeAssetsConfig config;
            config.source = AssetSource::Title;
            config.families = families;
            config.log = [raw = run.get()](const std::string& line) { raw->lines.push_back(line); };
            run->assets.load(config);
            return run;
        };
        auto favicon = only(assetFamilyBit(AssetFamily::Favicon));
        check(favicon->assets.open("favicon") && favicon->assets.names(AssetFamily::Texture).empty()
                && !favicon->assets.open("g3ds/models/MiiBodyMid.bfres"),
            "favicon only keeps no layout textures or models");
        auto mii = only(assetFamilyBit(AssetFamily::Mii));
        check(mii->assets.open("g3ds/models/MiiBodyMid.bfres") && mii->assets.names(AssetFamily::Texture).empty() && !mii->assets.open("favicon"),
            "models only keeps no textures or favicon");
        auto font = only(assetFamilyBit(AssetFamily::Font));
        check(font->assets.names(AssetFamily::Texture).empty() && !font->assets.open("favicon") && !font->assets.open("g3ds/models/MiiBodyMid.bfres"),
            "fonts only keeps no textures, favicon or models");
    }
    {
        // The Layout family keeps the listed layouts' BFLYT and BFLAN files, from the title or the packed folder.
        auto layouts = [](AssetSource source, unsigned families) {
            auto run = std::make_unique<Run>();
            addTitle(run->title, "1001210a", makeTitleContent());
            run->packed.files["ui/layouts/Toolbar/blyt/Toolbar.bflyt"] = filled(24, 30);
            run->packed.files["ui/layouts/Toolbar/anim/Toolbar_In.bflan"] = filled(16, 31);
            run->packed.files["ui/layouts/Toolbar/timg/Note.txt"] = filled(4, 32);
            run->packed.files["ui/layouts/MainDrc/blyt/MainDrc.bflyt"] = filled(24, 33);
            NativeAssetsConfig config;
            config.source = source;
            config.families = families;
            config.layouts = { "Toolbar", "BmStartPage" };
            config.log = [raw = run.get()](const std::string& line) { raw->lines.push_back(line); };
            run->assets.load(config);
            return run;
        };
        auto plain = layouts(AssetSource::Title, kAllAssetFamilies);
        check(plain->assets.names(AssetFamily::Layout).empty() && !plain->assets.open("layouts/Toolbar/blyt/Toolbar.bflyt"),
            "layout files stay out unless the family is asked for");
        auto title = layouts(AssetSource::Title, kAllAssetFamilies | assetFamilyBit(AssetFamily::Layout));
        const Asset* file = title->assets.open("layouts/Toolbar/blyt/Toolbar.bflyt");
        check(file && file->family == AssetFamily::Layout && file->format == AssetFormat::Bytes && file->fromTitle && file->bytes == filled(40, 1),
            "a listed layout's BFLYT from the title");
        check(title->assets.open("layouts/BmStartPage/anim/BmStartPage_Select.bflan") && !title->assets.open("layouts/MainDrc/blyt/MainDrc.bflyt"),
            "its animations too, and only the listed layouts'");
        check(title->assets.names(AssetFamily::Layout).size() == 2 && title->logged("layouts from title 1001210a, 2,"), "layout files reported");
        check(title->assets.open("layouts/Toolbar/timg/BtnBack^t.bflim"), "textures still come with them");
        auto packed = layouts(AssetSource::Packed, assetFamilyBit(AssetFamily::Layout));
        const Asset* packedFile = packed->assets.open("layouts/Toolbar/blyt/Toolbar.bflyt");
        check(packedFile && !packedFile->fromTitle && packedFile->bytes == filled(24, 30) && packed->assets.open("layouts/Toolbar/anim/Toolbar_In.bflan"),
            "a listed layout's files from the packed folder");
        check(packed->assets.names(AssetFamily::Layout).size() == 2 && packed->assets.names(AssetFamily::Texture).empty(),
            "only blyt and anim files, and only the listed layouts'");
    }
    {
        // The Message family keeps the listed packs, from initial.oma or the packed folder.
        auto messages = [](AssetSource source, unsigned families, std::vector<std::string> packs) {
            auto run = std::make_unique<Run>();
            addTitle(run->title, "1001210a", makeTitleContent());
            run->packed.files["browser/messages/US_English.msbt"] = filled(20, 40);
            run->packed.files["browser/messages/EU_German.msbt"] = filled(20, 41);
            NativeAssetsConfig config;
            config.source = source;
            config.families = families;
            config.messagePacks = std::move(packs);
            config.log = [raw = run.get()](const std::string& line) { raw->lines.push_back(line); };
            run->assets.load(config);
            return run;
        };
        auto plain = messages(AssetSource::Title, kAllAssetFamilies, { });
        check(plain->assets.names(AssetFamily::Message).empty(), "message packs stay out unless the family is asked for");
        auto title = messages(AssetSource::Title, assetFamilyBit(AssetFamily::Message), { "US_English" });
        const Asset* pack = title->assets.open("message/US_English/surf.msbt");
        check(pack && pack->family == AssetFamily::Message && pack->fromTitle && pack->bytes == filled(32, 4)
                && title->logged("message packs from title 1001210a, 1,"),
            "a listed pack from initial.oma");
        auto other = messages(AssetSource::Title, assetFamilyBit(AssetFamily::Message), { "EU_German" });
        check(other->assets.names(AssetFamily::Message).empty() && other->logged("message packs not found"), "an unlisted pack stays out");
        auto packed = messages(AssetSource::Packed, assetFamilyBit(AssetFamily::Message), { });
        const Asset* packedPack = packed->assets.open("message/EU_German/surf.msbt");
        check(packedPack && !packedPack->fromTitle && packedPack->bytes == filled(20, 41) && packed->assets.names(AssetFamily::Message).size() == 2,
            "every pack the packed folder has, when none are listed");
    }
    {
        // A layout archive that doesn't decode is the Layout family's why too, when it's asked for.
        Run run;
        TitleContent content = makeTitleContent();
        Bytes broken = filled(64, 7);
        memcpy(broken.data(), "SARC", 4);
        content.preload = deflated(makePackBlob({ { "layouts/parts/Toolbar.arc", broken } }));
        content.initial = deflated(makePackBlob({ { "message/US_English/surf.msbt", filled(32, 4) } }));
        addTitle(run.title, "1001210a", content);
        NativeAssetsConfig config;
        config.source = AssetSource::Title;
        config.families = assetFamilyBit(AssetFamily::Layout);
        config.log = [&run](const std::string& line) { run.lines.push_back(line); };
        run.assets.load(config);
        check(run.logged("layouts not found (title 1001210a: Toolbar SARC is broken"), "a broken layout archive is the layouts' why");
    }
    {
        // Two archives whose layout has the same name: the second is StartPage_2.
        Run run;
        TitleContent content = makeTitleContent();
        Bytes first = makeSarc({ { "blyt/StartPage.bflyt", filled(8, 1) }, { "timg/A^s.bflim", makeBflim(4, 4, 1) } });
        Bytes second = makeSarc({ { "blyt/StartPage.bflyt", filled(8, 1) }, { "timg/A^s.bflim", makeBflim(4, 4, 2) } });
        content.preload = deflated(makePackBlob({ { "layouts/bodies/StartPage.arc", first }, { "layouts/parts/StartPage.arc", second } }));
        addTitle(run.title, "1001210a", content);
        run.load(AssetSource::Title, { "StartPage_2" });
        const Asset* texture = run.assets.open("layouts/StartPage_2/timg/A^s.bflim");
        check(texture && texture->bytes == makeBflim(4, 4, 2), "second layout of a name is _2");
        check(!run.assets.open("layouts/StartPage/timg/A^s.bflim"), "first one filtered out");
    }
    {
        // A cut pack: preload's textures and models are gone, initial's stay.
        Run run;
        TitleContent content = makeTitleContent();
        content.preload.resize(content.preload.size() / 2);
        addTitle(run.title, "1001210a", content);
        run.load(AssetSource::Title);
        check(run.assets.open("layouts/MainDrc/timg/BgTile^s.bflim") && !run.assets.open("layouts/Toolbar/timg/BtnBack^t.bflim"),
            "cut pack loses only its own");
        check(run.logged("preload.oma stream is cut short"), "cut pack logged");
        check(!run.assets.open("g3ds/models/MiiBodyMid.bfres"), "cut pack's models gone");
    }
    {
        // A pack whose table points outside.
        Run run;
        TitleContent content = makeTitleContent();
        Bytes blob = makePackBlob({ { "layouts/parts/Toolbar.arc", makeSarc({ { "timg/A^s.bflim", makeBflim(4, 4, 1) } }) } });
        size_t table = blob.size() - (4 + 16 + strlen("layouts/parts/Toolbar.arc") + 1);
        put32(blob, table + 4 + 8, 0x7ffffff0);
        content.preload = deflated(blob);
        addTitle(run.title, "1001210a", content);
        run.load(AssetSource::Title);
        check(run.logged("preload.oma no file table"), "bad offset refused");
    }
    {
        // A texture over its cap and a skin over the read cap.
        Run run;
        TitleContent content = makeTitleContent();
        Bytes huge = makeSarc({ { "timg/Huge^s.bflim", filled((4u << 20) + 1, 9) }, { "timg/Small^s.bflim", makeBflim(4, 4, 1) } });
        content.preload = deflated(makePackBlob({ { "layouts/parts/Huge.arc", huge } }));
        addTitle(run.title, "1001210a", content);
        run.title.files["1001210a/content/browser/Skin.dat"] = filled((2u << 20) + 1, 1);
        run.load(AssetSource::Title);
        check(!run.assets.open("layouts/Huge/timg/Huge^s.bflim") && run.assets.open("layouts/Huge/timg/Small^s.bflim"), "oversize entry skipped");
        check(!run.assets.open("skin") && run.logged("skin not found (title 1001210a: browser/Skin.dat too big)"), "oversize file refused");
    }
    {
        // A pack that inflates past 64 MiB.
        Run run;
        TitleContent content = makeTitleContent();
        content.preload = deflated(Bytes(kMaxPackInflated + 4096, 0));
        addTitle(run.title, "1001210a", content);
        run.load(AssetSource::Title);
        check(run.logged("preload.oma inflates past"), "inflate bomb refused");
    }
}

// The title cache: written after a read of the title, taken next time instead of the packs, and
// refused when the title's files, the request or the bytes don't match.
void testCache()
{
    TitleContent content = makeTitleContent();
    Bytes none;
    Bytes cache;
    std::map<std::string, Bytes> textures;
    {
        Run run;
        addTitle(run.title, "1001210a", content);
        run.load(AssetSource::Title, { }, &none);
        check(!run.assets.fromCache() && run.logged("cache: none yet, so the title's files"), "no cache at first");
        cache = run.assets.freshCache();
        check(!cache.empty() && run.logged("cache: 15 assets, "), "cache made from the title");
        for (const std::string& name : run.assets.names(AssetFamily::Texture))
            textures[name] = run.assets.open(name)->bytes;
    }
    {
        Run run;
        addTitle(run.title, "1001210a", content);
        run.load(AssetSource::Title, { }, &cache);
        check(run.assets.fromCache() && run.logged("cache: 15 assets from the last read of the title"), "cache taken");
        check(run.assets.freshCache().empty(), "a cache that held isn't written again");
        check(run.title.readPaths.empty(), "no title file read with the cache");
        check(run.title.begins == 1 && run.title.ends == 1 && run.title.readsOutside == 0, "title still begun for the sizes");
        std::vector<std::string> names = run.assets.names(AssetFamily::Texture);
        check(names.size() == textures.size(), "every texture back");
        bool same = true;
        for (const std::string& name : names)
            same = same && textures.count(name) && run.assets.open(name)->bytes == textures[name];
        check(same, "texture bytes the same");
        const Asset* pcm = run.assets.open("sound/SE_PCM");
        check(pcm && pcm->format == AssetFormat::Pcm16 && pcm->rate == 32000 && pcm->samples.size() == 8 && pcm->fromTitle, "sound back");
        const Asset* skin = run.assets.open("skin");
        check(skin && skin->bytes == filled(300, 7) && skin->fromTitle, "skin back");
        check(run.assets.open("favicon") && run.assets.open("g3ds/models/MiiBodyMid.bfres"), "favicon and models back");
        check(run.assets.report(AssetFamily::Texture).source == "title 1001210a" && run.assets.report(AssetFamily::Texture).count == 5,
            "texture report from the title");
        check(run.assets.report(AssetFamily::Sound).count == 3, "sound report");
    }
    {
        // A title update changes a file's size.
        Run run;
        addTitle(run.title, "1001210a", content);
        run.title.files["1001210a/content/browser/Skin.dat"] = filled(301, 7);
        run.load(AssetSource::Title, { }, &cache);
        check(!run.assets.fromCache() && run.logged("cache: not used, the title's files or the request changed"), "changed title refused");
        check(run.assets.open("skin")->bytes == filled(301, 7), "new skin read");
        check(!run.assets.freshCache().empty(), "a new cache made");
    }
    {
        Run run;
        addTitle(run.title, "1001210a", content);
        run.load(AssetSource::Title, { "Toolbar" }, &cache);
        check(!run.assets.fromCache() && run.logged("request changed"), "changed request refused");
        check(run.assets.names(AssetFamily::Texture).size() == 1, "filter still holds");
    }
    {
        Bytes cut(cache.begin(), cache.end() - 3);
        Run run;
        addTitle(run.title, "1001210a", content);
        run.load(AssetSource::Title, { }, &cut);
        check(!run.assets.fromCache() && run.logged("cache: not used, cut short"), "cut cache refused");
        check(run.assets.names(AssetFamily::Texture).size() == 5 && run.assets.report(AssetFamily::Texture).count == 5,
            "title read whole after a cut cache");
    }
    {
        Bytes other = cache;
        other[4] ^= 0xff;
        Run run;
        addTitle(run.title, "1001210a", content);
        run.load(AssetSource::Title, { }, &other);
        check(!run.assets.fromCache() && run.logged("not a cache this build reads"), "other byte order refused");
    }
    {
        // A file that's there and doesn't read leaves no cache behind.
        Run run;
        addTitle(run.title, "1001210a", content);
        run.title.files["1001210a/content/browser/Skin.dat"] = filled((2u << 20) + 1, 1);
        run.load(AssetSource::Title, { }, &none);
        check(run.assets.freshCache().empty() && run.logged("cache: not written, 1 of the title's files didn't read"), "no cache after an error");
    }
    {
        // A file that reads and doesn't decode leaves no cache behind, since putting it right
        // can keep its size.
        Run run;
        TitleContent cut = content;
        cut.preload.resize(cut.preload.size() / 2);
        addTitle(run.title, "1001210a", cut);
        run.load(AssetSource::Title, { }, &none);
        check(run.assets.freshCache().empty() && run.logged("cache: not written, 1 of the title's files didn't decode"),
            "no cache after a decode error");
        Run sounds;
        addTitle(sounds.title, "1001210a", content);
        sounds.title.files["1001210a/content/sound/wiiu_surf.bfsar"] = filled(64, 3);
        sounds.load(AssetSource::Title, { }, &none);
        check(sounds.assets.freshCache().empty() && sounds.logged("didn't decode"), "no cache after a sound archive that doesn't parse");
    }
    {
        // Off unless asked, and only for one load.
        Run run;
        addTitle(run.title, "1001210a", content);
        run.load(AssetSource::Title);
        check(run.assets.freshCache().empty() && !run.logged("cache:"), "cache off by default");
        run.load(AssetSource::Title, { }, &none);
        run.load(AssetSource::Title);
        check(run.assets.freshCache().empty() && !run.assets.fromCache(), "off again after the load that asked");
    }
    {
        // A file the title doesn't have is in the key, and Auto still takes it from the packed
        // folder next to the cache.
        Run run;
        addTitle(run.title, "1001210a", content);
        run.title.files.erase("1001210a/content/mediaplayer/AudioOnly.gtx");
        addPacked(run.packed);
        run.load(AssetSource::Auto, { }, &none);
        Bytes partial = run.assets.freshCache();
        check(!partial.empty(), "cache made without a file the title lacks");
        Run again;
        addTitle(again.title, "1001210a", content);
        again.title.files.erase("1001210a/content/mediaplayer/AudioOnly.gtx");
        addPacked(again.packed);
        again.load(AssetSource::Auto, { }, &partial);
        const Asset* audioOnly = again.assets.open("audioonly");
        check(again.assets.fromCache() && audioOnly && !audioOnly->fromTitle, "the packed folder fills in next to the cache");
        check(again.assets.report(AssetFamily::Skin).source == "title 1001210a", "the rest from the cached title");
    }
}

} // namespace

// The bitmap fonts: kept only when asked for by name, from the title's pack or the packed folder, and
// through the cache.
void testFonts()
{
    Bytes main = makeSarc({ { "blyt/MainDrc.bflyt", filled(40, 1) }, { "timg/BgTile^s.bflim", makeBflim(4, 4, 0x10) } });
    TitleContent content;
    content.initial = deflated(makePackBlob({ { "layouts/bodies/MainDrc.arc", main }, { "font/barimonoM.bffnt", filled(120, 9) },
        { "font/barimonoL.bffnt", filled(150, 10) }, { "font/other.bffnt", filled(60, 11) } }));
    content.preload = deflated(makePackBlob({ { "g3ds/models/MiiBodyMid.bfres", filled(96, 5) } }));
    auto config = [](Run& run, unsigned families, std::vector<std::string> fonts) {
        NativeAssetsConfig result;
        result.source = AssetSource::Title;
        result.families = families;
        result.fontFiles = std::move(fonts);
        result.log = [&run](const std::string& line) { run.lines.push_back(line); };
        return result;
    };
    const std::vector<std::string> both { "font/barimonoM.bffnt", "font/barimonoL.bffnt" };
    Bytes cache;
    {
        Run run;
        addTitle(run.title, "1001210a", content);
        run.assets.load(config(run, kAllAssetFamilies, both));
        check(run.assets.names(AssetFamily::Font).empty() && !run.logged("fonts"), "fonts stay out unless the family is asked for");
    }
    {
        Run run;
        addTitle(run.title, "1001210a", content);
        run.assets.useCache(Bytes());
        run.assets.load(config(run, kAllAssetFamilies | assetFamilyBit(AssetFamily::Font), both));
        const Asset* medium = run.assets.open("font/barimonoM.bffnt");
        check(medium && medium->format == AssetFormat::Bffnt && medium->fromTitle && medium->bytes == filled(120, 9), "font by name");
        check(run.assets.open("font/barimonoL.bffnt") && !run.assets.open("font/other.bffnt"), "only the fonts named");
        check(run.assets.report(AssetFamily::Font).count == 2 && run.logged("fonts from title 1001210a, 2, 270 bytes"), "fonts reported");
        cache = run.assets.freshCache();
    }
    {
        Run run;
        addTitle(run.title, "1001210a", content);
        run.assets.useCache(cache);
        run.assets.load(config(run, kAllAssetFamilies | assetFamilyBit(AssetFamily::Font), both));
        const Asset* large = run.assets.open("font/barimonoL.bffnt");
        check(run.assets.fromCache() && large && large->format == AssetFormat::Bffnt && large->bytes == filled(150, 10), "fonts come back from the cache");
    }
    {
        Run run;
        addTitle(run.title, "1001210a", content);
        run.assets.useCache(cache);
        run.assets.load(config(run, kAllAssetFamilies | assetFamilyBit(AssetFamily::Font), { "font/barimonoM.bffnt" }));
        check(!run.assets.fromCache() && run.logged("cache: not used"), "a different font list reads the title again");
    }
    {
        Run run;
        addTitle(run.title, "1001210a", content);
        run.packed.files["font/barimonoM.bffnt"] = filled(70, 12);
        NativeAssetsConfig packed = config(run, assetFamilyBit(AssetFamily::Font), both);
        packed.source = AssetSource::Packed;
        run.assets.load(packed);
        const Asset* medium = run.assets.open("font/barimonoM.bffnt");
        check(medium && !medium->fromTitle && medium->bytes == filled(70, 12), "font from the packed folder");
        check(!run.assets.open("font/barimonoL.bffnt") && run.logged("fonts from packed, 1, 70 bytes"), "a missing packed font just isn't there");
    }
}

// StdioAssetFiles on a temp folder: sizes and reads, a file past the cap, and a missing file or a
// folder both missing.
void testStdioFiles()
{
    std::string folder = std::string(getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp") + "/native-assets-XXXXXX";
    if (!mkdtemp(folder.data())) {
        check(false, "a temp folder for StdioAssetFiles");
        return;
    }
    mkdir((folder + "/sub").c_str(), 0700);
    check(Present::writeFile(folder + "/five.bin", "12345"), "a file to read");
    Present::StdioAssetFiles files(folder + "/");
    std::vector<uint8_t> out { 9 };
    check(files.size("five.bin") == 5, "stdio size of a file");
    check(files.size("none.bin") == Present::kAssetMissing, "stdio size of a missing file");
    check(files.size("sub") == Present::kAssetMissing, "stdio size of a folder");
    check(files.read("five.bin", 5, out) == 0 && out == std::vector<uint8_t>({ '1', '2', '3', '4', '5' }), "stdio read of a whole file");
    check(files.read("five.bin", 4, out) == Present::kAssetTooBig && out.empty(), "stdio read past the cap");
    check(files.read("none.bin", 5, out) == Present::kAssetMissing && out.empty(), "stdio read of a missing file");
    check(files.read("sub", 5, out) == Present::kAssetMissing && out.empty(), "stdio read of a folder");
    unlink((folder + "/five.bin").c_str());
    rmdir((folder + "/sub").c_str());
    rmdir(folder.c_str());
}

int main()
{
    testStdioFiles();
    testPack();
    testSounds();
    testHeldLoop();
    testSteepHeldLoop();
    testTitleOrder();
    testTitleSource();
    testFallbackRoute();
    testPackedAndAuto();
    testFiltersAndBounds();
    testCache();
    testFonts();
    if (failures) {
        printf("%d failed\n", failures);
        return 1;
    }
    printf("native assets: all %d checks passed\n", checks);
    return 0;
}
