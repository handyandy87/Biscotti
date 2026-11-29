#include "SoundArchive.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <deque>
#include <map>
#include <utility>

namespace Present {

namespace {

// Offsets are 64-bit so an offset plus a 32-bit field never wraps on the console's 32-bit size_t.
// kNone stays past any buffer with fields added to it, so a read through a null reference fails.
using Off = uint64_t;
constexpr Off kNone = static_cast<Off>(1) << 62;

constexpr int kDefaultTempo = 120;
constexpr int kDefaultTimebase = 48;
constexpr int kSilence = 2;
constexpr uint32_t kMaxTable = 1u << 16;
constexpr unsigned kMaxBlocks = 16;
constexpr unsigned kMaxChannels = 8;
constexpr uint32_t kMaxBanks = 16;
constexpr uint32_t kMaxRanges = 128;
constexpr int kMaxSteps = 10000;
constexpr size_t kMaxTracks = 16;
constexpr size_t kMaxCalls = 16;
constexpr size_t kMaxEvents = 4096;
constexpr int kMaxVarLength = 5;
constexpr size_t kMaxMix = kMaxSoundFrames * 2;
// A held note's sustain fades over its last milliseconds, so the next note or the end doesn't click.
constexpr double kSustainFadeMs = 30;
// A tied note sets the voice's volume without a new attack, ramped over one AX frame.
constexpr double kTieRampMs = 3;

struct Ref {
    uint16_t type { 0 };
    // kNone for a null entry.
    Off at { kNone };
};

struct Wave {
    uint32_t rate { 0 };
    // The wave repeats from loopStart to its end while a note is held.
    bool looped { false };
    uint32_t loopStart { 0 };
    std::vector<std::vector<int16_t>> channels;
};

struct Note {
    int64_t tick { 0 };
    uint32_t war { 0 };
    uint32_t index { 0 };
    double pitch { 1 };
    double gain { 1 };
    // How long the sequence holds the note, in ticks. 0 plays the wave once.
    int64_t length { 0 };
    // Set when the track had tie on, and which track played it.
    bool tie { false };
    unsigned track { 0 };
};

struct Sound {
    std::string name;
    uint32_t file { 0 };
    uint8_t volume { 0 };
    uint16_t kind { 0 };
    int tempo { kDefaultTempo };
    int timebase { kDefaultTimebase };
    std::vector<Note> notes;
    // The first backward jump: the tick it jumps to and the tick it jumps from.
    bool looped { false };
    int64_t loopTick { 0 };
    int64_t loopEndTick { 0 };
};

struct Event {
    int64_t tick { 0 };
    int key { 0 };
    int velocity { 0 };
    uint32_t program { 0 };
    double trackGain { 1 };
    int64_t length { 0 };
    bool tie { false };
    unsigned track { 0 };
};

struct Track {
    Off pc { 0 };
    int64_t tick { 0 };
};

struct SequenceState {
    int tempo { kDefaultTempo };
    int timebase { kDefaultTimebase };
    int main { 127 };
    bool looped { false };
    int64_t loopTick { 0 };
    int64_t loopEndTick { 0 };
    unsigned tracks { 0 };
};

// Reads through a buffer, every read checked. The first failure is kept as why(), and any read
// after it returns 0, so a caller checks once at the end of a step.
class Reader {
public:
    Reader(const uint8_t* data, size_t size)
        : m_data(data)
        , m_size(size)
    {
    }

    bool ok() const { return m_why.empty(); }
    const std::string& why() const { return m_why; }
    void clear() { m_why.clear(); }

    void fail(const std::string& what)
    {
        if (m_why.empty())
            m_why = what;
    }

    bool inside(Off at, Off length)
    {
        if (at > m_size || length > m_size - at) {
            fail("read past the end");
            return false;
        }
        return true;
    }

    uint8_t u8(Off at) { return inside(at, 1) ? m_data[at] : 0; }
    int8_t s8(Off at) { return static_cast<int8_t>(u8(at)); }
    uint16_t u16(Off at) { return inside(at, 2) ? static_cast<uint16_t>(m_data[at] << 8 | m_data[at + 1]) : 0; }
    int16_t s16(Off at) { return static_cast<int16_t>(u16(at)); }

    uint32_t u32(Off at)
    {
        if (!inside(at, 4))
            return 0;
        const uint8_t* p = m_data + at;
        return static_cast<uint32_t>(p[0]) << 24 | static_cast<uint32_t>(p[1]) << 16 | static_cast<uint32_t>(p[2]) << 8 | p[3];
    }

    float f32(Off at)
    {
        uint32_t bits = u32(at);
        float value;
        memcpy(&value, &bits, sizeof(value));
        return value;
    }

    // base plus a signed offset, or kNone and a failure when that lands outside.
    Off add(Off base, int64_t offset)
    {
        Off at = quietAdd(base, offset);
        if (at == kNone)
            fail("offset points outside");
        return at;
    }

    // The same without counting it as a failure.
    Off quietAdd(Off base, int64_t offset) const
    {
        if (base >= m_size || (offset < 0 && static_cast<Off>(-offset) > base) || base + offset >= m_size)
            return kNone;
        return base + offset;
    }

    // A reference is u16 type, u16 pad, s32 offset from some base the caller knows.
    uint16_t refType(Off at) { return u16(at); }
    int32_t refOffset(Off at) { return static_cast<int32_t>(u32(at + 4)); }
    Off follow(Off base, Off refAt) { return add(base, refOffset(refAt)); }

    // u32 count, then references relative to the table itself.
    std::vector<Ref> table(Off at)
    {
        std::vector<Ref> out;
        uint32_t count = u32(at);
        if (count > kMaxTable || !inside(at + 4, static_cast<Off>(count) * 8)) {
            fail("reference table is too big");
            return out;
        }
        for (uint32_t i = 0; i < count; ++i) {
            Off entry = at + 4 + 8 * static_cast<Off>(i);
            int32_t offset = refOffset(entry);
            out.push_back({ refType(entry), offset == -1 ? kNone : add(at, offset) });
        }
        return out;
    }

    // A Nintendo F-file header: magic, BOM, header size, version, size, u16 block count, then (u16
    // type, pad, u32 offset, u32 size) a block. Pairs of block type and where the block starts.
    std::vector<std::pair<uint16_t, Off>> blocks(Off at, const char* magic)
    {
        std::vector<std::pair<uint16_t, Off>> out;
        if (!inside(at, 20) || memcmp(m_data + at, magic, 4) != 0) {
            fail(std::string("no ") + magic + " where one should be");
            return out;
        }
        if (u16(at + 4) != 0xfeff) {
            fail(std::string(magic) + " isn't big-endian");
            return out;
        }
        unsigned count = u16(at + 16);
        if (count > kMaxBlocks) {
            fail(std::string(magic) + " has too many blocks");
            return out;
        }
        for (unsigned i = 0; i < count; ++i) {
            Off entry = at + 20 + 12 * i;
            out.push_back({ u16(entry), add(at, u32(entry + 4)) });
        }
        return out;
    }

    Off block(const std::vector<std::pair<uint16_t, Off>>& blocks, uint16_t type)
    {
        for (auto it = blocks.rbegin(); it != blocks.rend(); ++it) {
            if (it->first == type)
                return it->second;
        }
        char text[48];
        snprintf(text, sizeof(text), "missing block 0x%x", static_cast<unsigned>(type));
        fail(text);
        return kNone;
    }

    // Optional fields: one u32 for each flag bit set, in bit order.
    void params(Off at, uint32_t flags, Off (&fields)[32])
    {
        for (int bit = 0; bit < 32; ++bit) {
            fields[bit] = kNone;
            if (flags & (1u << bit)) {
                fields[bit] = at;
                at += 4;
            }
        }
    }

    const uint8_t* bytes(Off at) const { return m_data + at; }

private:
    const uint8_t* m_data;
    size_t m_size;
    std::string m_why;
};

class Archive : public Reader {
public:
    using Reader::Reader;

    bool open();
    std::string name(size_t index);
    bool sound(size_t index, Sound&);
    bool render(const Sound&, RenderedSound&);

    std::vector<Ref> sounds;

private:
    Off file(uint32_t id);
    const Wave* wave(uint32_t war, uint32_t index);
    bool decode(Off at, Wave&);
    void adpcm(Off start, uint32_t frames, Off info, std::vector<int16_t>& out);
    Note waveSound(uint32_t file, uint32_t index);
    void sequenceSound(Sound&, Off detail);
    bool runSequence(Off base, Off start, std::vector<Event>&, SequenceState&);
    // Empty when the track ended, otherwise why it stopped.
    std::string runTrack(Off base, Track, SequenceState&, std::vector<Event>&, std::deque<Track>&, size_t& tracksMade);
    Off region(Off at, int value);
    Note instrument(uint32_t bank, uint32_t program, int key, int velocity, int& originalKey, uint32_t& volume);

    std::vector<std::string> m_names;
    std::vector<Ref> m_banks;
    std::vector<Ref> m_wars;
    std::vector<Ref> m_files;
    Off m_fileBody { kNone };
    std::map<std::pair<uint32_t, uint32_t>, Wave> m_waves;
};

bool Archive::open()
{
    auto top = blocks(0, "FSAR");
    Off strings = block(top, 0x2000);
    Off info = block(top, 0x2001);
    Off body = block(top, 0x2002);
    if (!ok())
        return false;
    Off stringTable = add(strings + 8, refOffset(strings + 8));
    uint32_t count = u32(stringTable);
    if (count > kMaxTable) {
        fail("string table is too big");
        return false;
    }
    for (uint32_t i = 0; i < count && ok(); ++i) {
        Off entry = stringTable + 4 + 12 * static_cast<Off>(i);
        Off at = stringTable + u32(entry + 4);
        uint32_t size = u32(entry + 8);
        if (!inside(at, size))
            break;
        const char* text = reinterpret_cast<const char*>(bytes(at));
        size_t length = size;
        while (length && !text[length - 1])
            --length;
        if (std::any_of(text, text + length, [](char c) { return static_cast<unsigned char>(c) >= 0x80; }))
            fail("a name isn't ASCII");
        m_names.emplace_back(text, length);
    }
    info += 8;
    m_fileBody = body + 8;
    Off tables[0x10] = {};
    std::fill(std::begin(tables), std::end(tables), kNone);
    for (int i = 0; i < 8; ++i) {
        uint16_t type = refType(info + 8 * i);
        Off at = quietAdd(info, refOffset(info + 8 * i));
        if (type >= 0x2100 && type < 0x2110)
            tables[type - 0x2100] = at;
    }
    if (!ok())
        return false;
    for (int needed : { 0x0, 0x1, 0x3, 0x6 }) {
        if (tables[needed] == kNone) {
            fail("missing an info table");
            return false;
        }
    }
    sounds = table(tables[0x0]);
    m_banks = table(tables[0x1]);
    m_wars = table(tables[0x3]);
    m_files = table(tables[0x6]);
    return ok();
}

std::string Archive::name(size_t index)
{
    Off at = sounds[index].at;
    if (at == kNone) {
        fail("a sound entry is empty");
        return {};
    }
    Off fields[32];
    params(at + 0x18, u32(at + 0x14), fields);
    if (fields[0] == kNone) {
        char text[32];
        snprintf(text, sizeof(text), "SOUND_%u", static_cast<unsigned>(index));
        return text;
    }
    uint32_t id = u32(fields[0]);
    if (id >= m_names.size()) {
        fail("a sound's name is out of range");
        return {};
    }
    return m_names[id];
}

Off Archive::file(uint32_t id)
{
    if (id >= m_files.size()) {
        fail("file id out of range");
        return kNone;
    }
    Off info = m_files[id].at;
    Off location = follow(info, info);
    if (refType(info) != 0x220c) {
        fail("a file isn't inside the archive");
        return kNone;
    }
    return add(m_fileBody, u32(location + 4));
}

void Archive::adpcm(Off start, uint32_t frames, Off info, std::vector<int16_t>& out)
{
    // 8-byte frames: a predictor and scale byte, then 14 signed nibbles.
    int16_t coefficients[16];
    for (int i = 0; i < 16; ++i)
        coefficients[i] = s16(info + 2 * i);
    int64_t history1 = s16(info + 34);
    int64_t history2 = s16(info + 36);
    Off at = start;
    out.reserve(frames);
    while (out.size() < frames && ok()) {
        uint8_t header = u8(at);
        unsigned predictor = header >> 4;
        if (predictor > 7) {
            fail("ADPCM predictor out of range");
            return;
        }
        int64_t scale = 1 << (header & 15);
        int64_t c1 = coefficients[predictor * 2];
        int64_t c2 = coefficients[predictor * 2 + 1];
        for (int i = 0; i < 14 && out.size() < frames; ++i) {
            uint8_t byte = u8(at + 1 + i / 2);
            int nibble = i % 2 == 0 ? byte >> 4 : byte & 15;
            if (nibble >= 8)
                nibble -= 16;
            int64_t sample = ((nibble * scale) * 2048) + 1024 + c1 * history1 + c2 * history2;
            sample >>= 11;
            sample = std::clamp<int64_t>(sample, -32768, 32767);
            out.push_back(static_cast<int16_t>(sample));
            history2 = history1;
            history1 = sample;
        }
        at += 8;
    }
}

bool Archive::decode(Off at, Wave& wave)
{
    auto found = blocks(at, "FWAV");
    Off info = block(found, 0x7000) + 8;
    Off data = block(found, 0x7001) + 8;
    if (!ok())
        return false;
    uint8_t encoding = u8(info);
    wave.rate = u32(info + 4);
    uint32_t frames = u32(info + 12);
    wave.looped = u8(info + 1) != 0;
    wave.loopStart = u32(info + 8);
    if (frames > kMaxSoundFrames) {
        fail("wave is too long");
        return false;
    }
    std::vector<Ref> channels = table(info + 0x14);
    if (channels.size() > kMaxChannels) {
        fail("wave has too many channels");
        return false;
    }
    for (const Ref& channel : channels) {
        Off start = follow(data, channel.at);
        std::vector<int16_t> samples;
        if (encoding == 0) {
            if (inside(start, frames)) {
                for (uint32_t i = 0; i < frames; ++i)
                    samples.push_back(static_cast<int16_t>(s8(start + i) * 256));
            }
        } else if (encoding == 1) {
            if (inside(start, static_cast<Off>(frames) * 2)) {
                for (uint32_t i = 0; i < frames; ++i)
                    samples.push_back(s16(start + 2 * static_cast<Off>(i)));
            }
        } else if (encoding == 2) {
            if (refType(channel.at + 8) != 0x0300) {
                fail("ADPCM channel has no DSP info");
                return false;
            }
            adpcm(start, frames, add(channel.at, refOffset(channel.at + 8)), samples);
        } else {
            fail("wave uses an encoding it can't decode");
            return false;
        }
        if (!ok())
            return false;
        wave.channels.push_back(std::move(samples));
    }
    return true;
}

const Wave* Archive::wave(uint32_t war, uint32_t index)
{
    std::pair<uint32_t, uint32_t> key { war & 0xffffff, index };
    auto cached = m_waves.find(key);
    if (cached != m_waves.end())
        return &cached->second;
    if (key.first >= m_wars.size()) {
        fail("wave archive id out of range");
        return nullptr;
    }
    Off archive = file(u32(m_wars[key.first].at));
    auto found = blocks(archive, "FWAR");
    Off entry = block(found, 0x6800) + 8 + 4 + 12 * static_cast<Off>(index);
    Off data = block(found, 0x6801) + 8;
    Off at = add(data, u32(entry + 4));
    Wave decoded;
    if (!ok() || !decode(at, decoded))
        return nullptr;
    return &m_waves.emplace(key, std::move(decoded)).first->second;
}

Note Archive::waveSound(uint32_t file, uint32_t index)
{
    // One entry of a wave sound set: pitch from its info, wave from its first note.
    Note note;
    Off at = this->file(file);
    Off info = block(blocks(at, "FWSD"), 0x6800) + 8;
    if (!ok())
        return note;
    Off ids = follow(info, info);
    std::vector<Ref> entries = table(follow(info, info + 8));
    if (!ok())
        return note;
    if (index >= entries.size() || entries[index].at == kNone) {
        fail("wave sound entry out of range");
        return note;
    }
    Off data = entries[index].at;
    Off waveInfo = follow(data, data);
    Off fields[32];
    params(waveInfo + 4, u32(waveInfo), fields);
    note.pitch = fields[1] != kNone ? f32(fields[1]) : 1.0;
    std::vector<Ref> notes = table(follow(data, data + 16));
    if (!ok())
        return note;
    if (notes.empty() || notes[0].at == kNone) {
        fail("wave sound has no note");
        return note;
    }
    Off id = u32(notes[0].at);
    note.war = u32(ids + 4 + 8 * id);
    note.index = u32(ids + 8 + 8 * id);
    return note;
}

Off Archive::region(Off at, int value)
{
    // A region chunk is direct, a list of ranges, or an index.
    uint16_t type = refType(at);
    Off chunk = follow(at, at);
    if (!ok())
        return kNone;
    if (type == 0x6000)
        return follow(chunk, chunk);
    if (type == 0x6001) {
        // u32 count, each range's top value as a u8 padded to 4, then references from the chunk.
        uint32_t count = u32(chunk);
        if (count > kMaxRanges) {
            fail("too many ranges");
            return kNone;
        }
        Off references = chunk + 4 + ((count + 3) & ~3u);
        for (uint32_t i = 0; i < count && ok(); ++i) {
            if (value <= u8(chunk + 4 + i))
                return follow(chunk, references + 8 * static_cast<Off>(i));
        }
        fail("no region for a key or velocity");
        return kNone;
    }
    if (type == 0x6002) {
        int low = u8(chunk);
        int high = u8(chunk + 1);
        if (high < low) {
            fail("index region runs backward");
            return kNone;
        }
        value = std::min(std::max(value, low), high);
        return follow(chunk, chunk + 4 + 8 * static_cast<Off>(value - low));
    }
    fail("unknown region chunk");
    return kNone;
}

Note Archive::instrument(uint32_t bank, uint32_t program, int key, int velocity, int& originalKey, uint32_t& volume)
{
    // The bank instrument's region for this key and velocity: its wave, original key, volume and
    // pitch.
    Note note;
    if (bank >= m_banks.size()) {
        fail("bank out of range");
        return note;
    }
    Off at = file(u32(m_banks[bank].at));
    Off info = block(blocks(at, "FBNK"), 0x5800) + 8;
    if (!ok())
        return note;
    Off ids = follow(info, info);
    std::vector<Ref> instruments = table(follow(info, info + 8));
    if (!ok())
        return note;
    if (program >= instruments.size() || instruments[program].at == kNone) {
        fail("bank has no such instrument");
        return note;
    }
    Off keyRegion = region(instruments[program].at, key);
    Off velocityRegion = region(keyRegion, velocity);
    if (!ok())
        return note;
    Off id = u32(velocityRegion);
    Off fields[32];
    params(velocityRegion + 8, u32(velocityRegion + 4), fields);
    note.war = u32(ids + 4 + 8 * id);
    note.index = u32(ids + 8 + 8 * id);
    originalKey = fields[0] != kNone ? static_cast<int>(u32(fields[0])) : 60;
    volume = fields[1] != kNone ? u32(fields[1]) : 127;
    note.pitch = fields[3] != kNone ? f32(fields[3]) : 1.0;
    return note;
}

bool readVarLength(Reader& reader, Off base, Off& pc, uint32_t& value)
{
    value = 0;
    for (int i = 0; i < kMaxVarLength; ++i) {
        uint8_t byte = reader.u8(base + pc);
        ++pc;
        value = (value << 7) | (byte & 0x7f);
        if (byte < 0x80)
            return true;
    }
    return false;
}

std::string Archive::runTrack(Off base, Track track, SequenceState& state, std::vector<Event>& events, std::deque<Track>& tracks,
    size_t& tracksMade)
{
    Off pc = track.pc;
    int64_t tick = track.tick;
    uint32_t program = 0;
    int transpose = 0;
    int volume = 127;
    int volume2 = 127;
    bool wait = true;
    bool tie = false;
    unsigned id = state.tracks++;
    std::vector<Off> calls;
    std::map<Off, int64_t> ticksAt;
    for (int step = 0; step < kMaxSteps; ++step) {
        ticksAt.emplace(pc, tick);
        uint8_t op = u8(base + pc);
        ++pc;
        if (!ok())
            return {};
        if (op >= 0xa0 && op <= 0xa5)
            return "random, variable, if or time prefix";
        if (op < 0x80) {
            int velocity = u8(base + pc);
            uint32_t length;
            ++pc;
            if (!readVarLength(*this, base, pc, length))
                return "length too long";
            if (events.size() >= kMaxEvents)
                return "too many notes";
            Event event;
            event.tick = tick;
            event.key = op + transpose;
            event.velocity = velocity;
            event.program = program;
            event.trackGain = volume / 127.0 * volume2 / 127.0;
            event.length = length;
            event.tie = tie;
            event.track = id;
            events.push_back(event);
            if (wait)
                tick += length;
        } else if (op == 0x80) {
            uint32_t length;
            if (!readVarLength(*this, base, pc, length))
                return "wait too long";
            tick += length;
        } else if (op == 0x81) {
            if (!readVarLength(*this, base, pc, program))
                return "program too long";
        } else if (op == 0x88) {
            if (++tracksMade > kMaxTracks)
                return "too many tracks";
            Off start = static_cast<Off>(u8(base + pc + 1)) << 16 | static_cast<Off>(u8(base + pc + 2)) << 8 | u8(base + pc + 3);
            tracks.push_back({ start, tick });
            pc += 4;
        } else if (op == 0x89 || op == 0x8a) {
            Off destination = static_cast<Off>(u8(base + pc)) << 16 | static_cast<Off>(u8(base + pc + 1)) << 8 | u8(base + pc + 2);
            pc += 3;
            if (op == 0x8a) {
                if (calls.size() >= kMaxCalls)
                    return "calls nest too deep";
                calls.push_back(pc);
            } else if (destination < pc) {
                auto target = ticksAt.find(destination);
                if (!state.looped && target != ticksAt.end()) {
                    state.looped = true;
                    state.loopTick = target->second;
                    state.loopEndTick = tick;
                }
                return {};
            }
            pc = destination;
        } else if (op >= 0xb0 && op <= 0xdf) {
            uint8_t value = u8(base + pc);
            ++pc;
            if (op == 0xb0)
                state.timebase = value;
            else if (op == 0xc1)
                volume = value;
            else if (op == 0xc2)
                state.main = value;
            else if (op == 0xc3)
                transpose = value >= 128 ? value - 256 : value;
            else if (op == 0xc7)
                wait = value != 0;
            else if (op == 0xc8)
                tie = value != 0;
            else if (op == 0xd5)
                volume2 = value;
        } else if (op >= 0xe0 && op <= 0xe4) {
            if (op == 0xe1)
                state.tempo = s16(base + pc);
            pc += 2;
        } else if (op == 0xf0) {
            return "extended command";
        } else if (op == 0xfb || op == 0xfc) {
        } else if (op == 0xfd) {
            if (calls.empty())
                return {};
            pc = calls.back();
            calls.pop_back();
        } else if (op == 0xfe) {
            pc += 2;
        } else if (op == 0xff) {
            return {};
        } else {
            return "unknown sequence command";
        }
    }
    return "sequence never ends";
}

bool Archive::runSequence(Off base, Off start, std::vector<Event>& events, SequenceState& state)
{
    // Tracks run one after another, each opened track queued behind the ones before it. A command
    // it can't follow keeps the first note, unless there's none.
    std::deque<Track> tracks;
    tracks.push_back({ start, 0 });
    size_t tracksMade = 1;
    std::string stopped;
    while (!tracks.empty() && stopped.empty()) {
        Track track = tracks.front();
        tracks.pop_front();
        stopped = runTrack(base, track, state, events, tracks, tracksMade);
        if (!ok())
            return false;
    }
    if (!stopped.empty()) {
        if (events.empty()) {
            fail(stopped);
            return false;
        }
        events.resize(1);
    }
    for (Event& event : events)
        event.trackGain *= state.main / 127.0;
    std::stable_sort(events.begin(), events.end(), [](const Event& a, const Event& b) { return a.tick < b.tick; });
    return true;
}

void Archive::sequenceSound(Sound& sound, Off detail)
{
    Off bankTable = follow(detail, detail);
    uint32_t bankCount = u32(bankTable);
    if (bankCount > kMaxBanks) {
        fail("too many banks");
        return;
    }
    std::vector<uint32_t> banks;
    for (uint32_t k = 0; k < bankCount; ++k)
        banks.push_back(u32(bankTable + 4 + 4 * static_cast<Off>(k)) & 0xffffff);
    Off fields[32];
    params(detail + 16, u32(detail + 12), fields);
    Off start = fields[0] != kNone ? u32(fields[0]) : 0;
    Off sequence = block(blocks(file(sound.file), "FSEQ"), 0x5000) + 8;
    if (!ok())
        return;
    std::vector<Event> events;
    SequenceState state;
    if (!runSequence(sequence, start, events, state))
        return;
    sound.tempo = state.tempo;
    sound.timebase = state.timebase;
    sound.looped = state.looped;
    sound.loopTick = state.loopTick;
    sound.loopEndTick = state.loopEndTick;
    for (const Event& event : events) {
        unsigned slot = (event.program >> 16) & 3;
        if (slot >= banks.size()) {
            fail("a note uses a bank slot the sound doesn't have");
            return;
        }
        int originalKey = 60;
        uint32_t volume = 127;
        Note note = instrument(banks[slot], event.program & 0xffff, event.key, event.velocity, originalKey, volume);
        if (!ok())
            return;
        int semitones = event.key - originalKey;
        note.tick = event.tick;
        note.length = event.length;
        note.tie = event.tie;
        note.track = event.track;
        note.pitch = note.pitch * std::pow(2.0, semitones / 12.0);
        note.gain = static_cast<double>(event.velocity) / 127 * event.trackGain * volume / 127;
        sound.notes.push_back(note);
    }
}

bool Archive::sound(size_t index, Sound& sound)
{
    Off at = sounds[index].at;
    sound.name = name(index);
    sound.file = u32(at);
    sound.volume = u8(at + 8);
    sound.kind = refType(at + 0xc);
    Off detail = follow(at, at + 0xc);
    if (!ok())
        return false;
    if (sound.kind == 0x2202)
        sound.notes.push_back(waveSound(sound.file, u32(detail)));
    else if (sound.kind == 0x2203)
        sequenceSound(sound, detail);
    return ok();
}

std::vector<double> resample(std::vector<double> samples, double step)
{
    // Linear, reading the source step samples for each one out.
    if (std::fabs(step - 1.0) < 1e-6)
        return samples;
    std::vector<double> out;
    size_t count = static_cast<size_t>(samples.size() / step);
    out.reserve(count);
    size_t last = samples.size() - 1;
    for (size_t i = 0; i < count; ++i) {
        double x = i * step;
        size_t j = static_cast<size_t>(x);
        double fraction = x - j;
        double a = samples[j];
        double b = j < last ? samples[j + 1] : a;
        out.push_back(a + (b - a) * fraction);
    }
    return out;
}

// The wave with its loop repeated over its end to length samples, read step samples for each one
// out the way resample reads, at most frames out. Only the output is made, so the memory is frames
// long whatever the step. length has to be finite and under 2^53, so every index is a whole double.
std::vector<double> sustainResample(const std::vector<double>& samples, size_t loopStart, double length, double step, size_t frames)
{
    double size = static_cast<double>(samples.size());
    double span = size - loopStart;
    length = std::max(length, size);
    auto at = [&](double k) {
        if (k < size)
            return samples[static_cast<size_t>(k)];
        return samples[loopStart + static_cast<size_t>(std::fmod(k - size, span))];
    };
    bool same = std::fabs(step - 1.0) < 1e-6;
    double count = same ? length : std::floor(length / step);
    size_t out = count < frames ? static_cast<size_t>(count) : frames;
    std::vector<double> result;
    result.reserve(out);
    for (size_t i = 0; i < out; ++i) {
        if (same) {
            result.push_back(at(static_cast<double>(i)));
            continue;
        }
        double x = i * step;
        double j = std::floor(x);
        double fraction = x - j;
        double a = at(j);
        double b = j < length - 1 ? at(j + 1) : a;
        result.push_back(a + (b - a) * fraction);
    }
    return result;
}

void fadeEnd(std::vector<double>& samples, size_t frames)
{
    // Ramps the last frames down to zero.
    frames = std::min(frames, samples.size() / 2);
    for (size_t i = 0; i < frames; ++i)
        samples[samples.size() - frames + i] *= static_cast<double>(frames - 1 - i) / frames;
}

// Notes a track ties together are one voice: a tied note that starts while the track's last note is still
// held and plays the same wave at the same pitch carries that voice on without a new attack.
std::vector<std::vector<const Note*>> voices(const std::vector<Note>& notes)
{
    std::vector<std::vector<const Note*>> out;
    std::map<unsigned, size_t> last;
    for (const Note& note : notes) {
        auto open = last.find(note.track);
        if (note.tie && open != last.end()) {
            const Note& before = *out[open->second].back();
            if (before.tick + before.length >= note.tick && before.war == note.war && before.index == note.index
                && before.pitch == note.pitch) {
                out[open->second].push_back(&note);
                continue;
            }
        }
        last[note.track] = out.size();
        out.push_back({ &note });
    }
    return out;
}

bool Archive::render(const Sound& sound, RenderedSound& out)
{
    // Mixes the notes into one mono clip at the first note's rate.
    const Wave* first = wave(sound.notes[0].war, sound.notes[0].index);
    if (!first)
        return false;
    double rate = std::nearbyint(first->rate * sound.notes[0].pitch);
    if (!(rate >= 1 && rate <= 1e6) || sound.tempo * sound.timebase == 0) {
        fail("rate or tempo out of range");
        return false;
    }
    double secondsPerTick = 60.0 / (sound.tempo * sound.timebase);
    double volume = sound.volume / 127.0;
    std::vector<double> mix;
    bool cut = false;
    size_t cutAt = 0;
    for (const std::vector<const Note*>& chain : voices(sound.notes)) {
        const Note& note = *chain.front();
        const Wave* source = wave(note.war, note.index);
        if (!source)
            return false;
        std::vector<double> mono;
        if (!source->channels.empty()) {
            size_t length = source->channels[0].size();
            for (const auto& channel : source->channels)
                length = std::min(length, channel.size());
            mono.resize(length);
            for (size_t i = 0; i < length; ++i) {
                int64_t sum = 0;
                for (const auto& channel : source->channels)
                    sum += channel[i];
                mono[i] = static_cast<double>(sum) / source->channels.size();
            }
        }
        double step = source->rate * note.pitch / rate;
        if (!(step > 0) || !std::isfinite(step) || mono.size() / step > kMaxMix) {
            fail("note pitch out of range");
            return false;
        }
        double startFrame = std::nearbyint(note.tick * secondsPerTick * rate);
        int64_t endTick = chain.back()->tick + chain.back()->length;
        double heldFrames = std::nearbyint((endTick - note.tick) * secondsPerTick * rate);
        if (!(startFrame >= 0) || !(heldFrames >= 0) || startFrame + heldFrames > kMaxMix) {
            fail("sound runs too long");
            return false;
        }
        size_t held = static_cast<size_t>(heldFrames);
        // A note held longer than its wave plays repeats the wave's loop until the sequence lets go.
        bool sustain = source->looped && source->loopStart < mono.size() && held > mono.size() / step;
        // A voice held through the sequence's own loop repeats the wave loop an exact number of times between
        // the loop's start and end, so the wave is at the same place when the sound wraps.
        double period = sustain ? (mono.size() - source->loopStart) / step : 0;
        bool wraps = sustain && sound.looped && chain.size() > 1 && note.tick <= sound.loopTick && endTick == sound.loopEndTick
            && std::fabs(step - 1) < 1e-6 && period >= 1;
        size_t at = static_cast<size_t>(startFrame);
        if (wraps) {
            double fromFrame = std::nearbyint(sound.loopTick * secondsPerTick * rate);
            double passes = std::max(1.0, std::nearbyint((startFrame + heldFrames - fromFrame) / period));
            double wholeHeld = fromFrame + passes * std::nearbyint(period) - startFrame;
            if (!(wholeHeld > 0) || startFrame + wholeHeld > kMaxMix) {
                fail("sound runs too long");
                return false;
            }
            held = static_cast<size_t>(wholeHeld);
            cut = true;
            cutAt = at + held;
        }
        if (sustain) {
            double length = std::ceil(held * step);
            if (!(length < 9007199254740992.0)) {
                fail("note pitch out of range");
                return false;
            }
            mono = sustainResample(mono, source->loopStart, length, step, held);
            if (!wraps)
                fadeEnd(mono, static_cast<size_t>(rate * kSustainFadeMs / 1000 + 0.5));
        } else
            mono = resample(std::move(mono), step);
        if (at + mono.size() > kMaxMix) {
            fail("sound runs too long");
            return false;
        }
        if (mix.size() < at + mono.size())
            mix.resize(at + mono.size(), 0.0);
        if (chain.size() == 1) {
            double gain = volume * note.gain;
            for (size_t i = 0; i < mono.size(); ++i)
                mix[at + i] += mono[i] * gain;
            continue;
        }
        // Each tied note sets the voice's volume from its tick on, ramped over an AX frame.
        size_t ramp = std::max<size_t>(1, static_cast<size_t>(std::nearbyint(rate * kTieRampMs / 1000)));
        std::vector<double> env(mono.size(), 0.0);
        std::vector<int64_t> starts;
        for (const Note* tied : chain)
            starts.push_back(static_cast<int64_t>(std::nearbyint(tied->tick * secondsPerTick * rate)) - static_cast<int64_t>(at));
        for (size_t k = 0; k < chain.size(); ++k) {
            int64_t from = std::max<int64_t>(0, starts[k]);
            int64_t to = k + 1 < chain.size() ? starts[k + 1] : static_cast<int64_t>(mono.size());
            to = std::min<int64_t>(to, mono.size());
            double gain = volume * chain[k]->gain;
            for (int64_t i = from; i < to; ++i)
                env[i] = gain;
            if (k) {
                double before = volume * chain[k - 1]->gain;
                for (int64_t i = from; i < std::min<int64_t>(from + ramp, mono.size()); ++i)
                    env[i] = before + (gain - before) * (i - from + 1) / ramp;
            }
        }
        if (wraps && !mono.empty()) {
            // The last frames lead into the gain the sound repeats from.
            double target = env.back();
            for (const Note* tied : chain) {
                if (tied->tick >= sound.loopTick) {
                    target = volume * tied->gain;
                    break;
                }
            }
            size_t from = mono.size() > ramp ? mono.size() - ramp : 0;
            double base = from ? env[from - 1] : env[0];
            for (size_t i = from; i < mono.size(); ++i)
                env[i] = base + (target - base) * (i - from + 1) / (mono.size() - from);
        }
        for (size_t i = 0; i < mono.size(); ++i)
            mix[at + i] += mono[i] * env[i];
    }
    size_t end = mix.size();
    out.samples.resize(end);
    for (size_t i = 0; i < end; ++i)
        out.samples[i] = static_cast<int16_t>(std::clamp(std::nearbyint(mix[i]), -32768.0, 32767.0));
    if (cut && cutAt < end)
        end = cutAt;
    while (!cut && end > 1 && std::abs(out.samples[end - 1]) <= kSilence)
        --end;
    if (end > kMaxSoundFrames) {
        fail("sound runs too long");
        return false;
    }
    out.samples.resize(end);
    out.name = sound.name;
    out.rate = static_cast<uint32_t>(rate);
    return true;
}

} // namespace

bool soundNames(const uint8_t* data, size_t size, std::vector<std::string>& names, std::string& reason)
{
    names.clear();
    if (size > kMaxSoundArchive) {
        reason = "archive is too big";
        return false;
    }
    Archive archive(data, size);
    if (!archive.open()) {
        reason = archive.why();
        return false;
    }
    for (size_t i = 0; i < archive.sounds.size(); ++i) {
        std::string name = archive.name(i);
        if (!archive.ok()) {
            reason = archive.why();
            names.clear();
            return false;
        }
        names.push_back(std::move(name));
    }
    return true;
}

bool renderSounds(const uint8_t* data, size_t size, const std::vector<std::string>& names, std::vector<RenderedSound>& sounds,
    std::vector<std::string>& skipped, std::string& reason)
{
    sounds.clear();
    skipped.clear();
    std::vector<std::string> all;
    if (!soundNames(data, size, all, reason))
        return false;
    Archive archive(data, size);
    archive.open();
    for (const std::string& wanted : names) {
        auto found = std::find(all.begin(), all.end(), wanted);
        if (found == all.end()) {
            skipped.push_back(wanted + ": not in the archive");
            continue;
        }
        archive.clear();
        Sound sound;
        if (!archive.sound(static_cast<size_t>(found - all.begin()), sound)) {
            skipped.push_back(wanted + ": " + archive.why());
            continue;
        }
        if (sound.volume == 0 || sound.notes.empty()) {
            skipped.push_back(wanted + (sound.notes.empty() ? ": a stream" : ": muted"));
            continue;
        }
        RenderedSound rendered;
        if (!archive.render(sound, rendered)) {
            skipped.push_back(wanted + ": " + archive.why());
            continue;
        }
        sounds.push_back(std::move(rendered));
    }
    return true;
}

} // namespace Present
