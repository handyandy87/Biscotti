// Runs MPEG-TS segments, the way Twitch serves most live channels, through Media::TsDemuxer on the
// Mac and checks what comes out:
//
//   ts-test segment...
//
// The segments go in one after another, each flushed at its end, first whole and then 997 bytes at
// a time, which splits packets, and both passes have to give the same samples. There has to be one
// H.264 track and one AAC track, each track's samples have to follow on from each other across
// segments with no gap, every segment has to start its video with a keyframe that carries its SPS
// and PPS, and the video's size has to be the one its SPS gives.
//
// Every video sample has to start with a start code. Twitch's muxer carries the last bytes of some
// pictures into the next PES packet, so the samples only do when the demuxer puts those bytes back.
// Then the video gets packed into PES packets again with the picture ends moved: some carried into
// the next packet, one with the next picture's start code cut in two, and one picture split over a
// second packet with no time. That has to give the same samples, byte for byte. Exits 1 on any
// failure.
//
//   ts-test --sync tone.ac3 five-one.eac3 [ac3|eac3 rate channels segment]...
//
// Checks AC-3 and E-AC-3. Each segment goes to its own demuxer, whole and 997 bytes at a time, and
// has to give one audio track of the codec, rate and channels named before it, with sync frames that follow on from
// each other to within a frame. Then the frames from the two raw files get packed into streams under each way a PMT
// can mark them: stream types 0x81 and 0x87, and 0x06 with DVB's AC-3 or enhanced AC-3 descriptor
// or a registration descriptor. A 0x06 stream with none of those has to be left alone and noted, an E-AC-3
// dependent frame has to go out with the frame in front of it, and a PES time has to go to the
// first frame that starts in that packet.

#include "H264.h"
#include "TsDemuxer.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

namespace {

int failures = 0;

void check(bool ok, const char* what)
{
    printf("  %s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok)
        ++failures;
}

std::vector<uint8_t> readFile(const char* path)
{
    std::vector<uint8_t> bytes;
    FILE* file = fopen(path, "rb");
    if (!file)
        return bytes;
    uint8_t buffer[65536];
    size_t read;
    while ((read = fread(buffer, 1, sizeof(buffer), file)))
        bytes.insert(bytes.end(), buffer, buffer + read);
    fclose(file);
    return bytes;
}

struct Got {
    uint32_t track;
    int64_t decodeTime;
    int64_t presentationTime;
    uint32_t duration;
    bool keyframe;
    std::vector<uint8_t> data;
    // The segment it came out of.
    size_t segment;
};

bool operator==(const Got& a, const Got& b)
{
    return a.track == b.track && a.decodeTime == b.decodeTime && a.presentationTime == b.presentationTime
        && a.duration == b.duration && a.keyframe == b.keyframe && a.data == b.data;
}

struct Pass {
    std::vector<Got> samples;
    std::vector<Media::Track> tracks;
    // Each segment's first video sample: whether it's a keyframe with an SPS and a PPS in front,
    // and the size that SPS gives.
    std::vector<bool> startsWell;
    uint32_t spsWidth { 0 };
    uint32_t spsHeight { 0 };
    std::string error;
    std::vector<std::string> notes;
};

// With fresh, each segment goes to a new demuxer, the way StreamPlayer starts one at every
// discontinuity.
Pass run(const std::vector<std::vector<uint8_t>>& segments, size_t chunk, bool fresh = false)
{
    Pass pass;
    std::unique_ptr<Media::TsDemuxer> demuxer;
    bool firstVideo = false;
    size_t segment = 0;
    auto onSample = [&](Media::Sample&& sample) {
        const Media::Track* track = demuxer->track(sample.trackId);
        bool video = track && track->kind == Media::TrackKind::Video;
        if (video && firstVideo) {
            firstVideo = false;
            bool sps = false;
            bool pps = false;
            Media::H264::eachNal(sample.data.data(), sample.data.size(), [&](uint8_t type, const uint8_t*, size_t) {
                sps = sps || type == 7;
                pps = pps || type == 8;
            });
            pass.startsWell.push_back(sample.keyframe && sps && pps);
            if (!pass.spsWidth)
                Media::H264::pictureSizeIn(sample.data.data(), sample.data.size(), pass.spsWidth, pass.spsHeight);
        }
        pass.samples.push_back({ sample.trackId, sample.decodeTime, sample.presentationTime, sample.duration, sample.keyframe,
            std::move(sample.data), segment });
    };
    for (; segment < segments.size(); ++segment) {
        auto& bytes = segments[segment];
        if (!demuxer || fresh)
            demuxer = std::make_unique<Media::TsDemuxer>(onSample);
        firstVideo = true;
        for (size_t at = 0; at < bytes.size(); at += chunk) {
            if (!demuxer->append(bytes.data() + at, std::min(chunk, bytes.size() - at))) {
                pass.error = demuxer->error();
                return pass;
            }
        }
        demuxer->flush();
        for (auto& note : demuxer->takeNotes())
            pass.notes.push_back(note);
    }
    if (demuxer)
        pass.tracks = demuxer->tracks();
    return pass;
}

bool startsWithStartCode(const std::vector<uint8_t>& data)
{
    return (data.size() >= 3 && !data[0] && !data[1] && data[2] == 1)
        || (data.size() >= 4 && !data[0] && !data[1] && !data[2] && data[3] == 1);
}

// A PES time field: 33 bits spread over five bytes, each part followed by a marker bit.
void putTime(std::vector<uint8_t>& out, uint8_t prefix, int64_t time)
{
    time &= (int64_t(1) << 33) - 1;
    out.push_back(static_cast<uint8_t>(prefix | ((time >> 29) & 0x0e) | 1));
    out.push_back(static_cast<uint8_t>(time >> 22));
    out.push_back(static_cast<uint8_t>(((time >> 14) & 0xfe) | 1));
    out.push_back(static_cast<uint8_t>(time >> 7));
    out.push_back(static_cast<uint8_t>(((time << 1) & 0xfe) | 1));
}

// A PES packet in TS packets on pid, the last one filled out with an adaptation field. A negative
// pts leaves the time out. Stream id 0xe0 is video, 0xbd private data.
void packPes(std::vector<uint8_t>& out, uint16_t pid, uint8_t& counter, int64_t pts, int64_t dts,
    const std::vector<uint8_t>& payload, uint8_t streamId = 0xe0)
{
    std::vector<uint8_t> pes = { 0, 0, 1, streamId, 0, 0, 0x80 };
    if (pts < 0) {
        pes.push_back(0x00);
        pes.push_back(0);
    } else if (dts == pts) {
        pes.push_back(0x80);
        pes.push_back(5);
        putTime(pes, 0x20, pts);
    } else {
        pes.push_back(0xc0);
        pes.push_back(10);
        putTime(pes, 0x30, pts);
        putTime(pes, 0x10, dts);
    }
    pes.insert(pes.end(), payload.begin(), payload.end());
    for (size_t at = 0; at < pes.size();) {
        uint8_t packet[188];
        size_t take = std::min<size_t>(184, pes.size() - at);
        packet[0] = 0x47;
        packet[1] = static_cast<uint8_t>((at ? 0 : 0x40) | (pid >> 8));
        packet[2] = static_cast<uint8_t>(pid);
        size_t offset = 4;
        if (take < 184) {
            size_t fill = 183 - take;
            packet[3] = static_cast<uint8_t>(0x30 | counter);
            packet[4] = static_cast<uint8_t>(fill);
            if (fill) {
                packet[5] = 0;
                memset(packet + 6, 0xff, fill - 1);
            }
            offset = 5 + fill;
        } else
            packet[3] = static_cast<uint8_t>(0x10 | counter);
        memcpy(packet + offset, pes.data() + at, take);
        out.insert(out.end(), packet, packet + sizeof(packet));
        counter = (counter + 1) & 15;
        at += take;
    }
}

// The segments again, their video packed from the samples with the picture ends moved. Every
// packet that isn't video stays as it was, and the video's packets follow them.
std::vector<std::vector<uint8_t>> packAgain(const std::vector<std::vector<uint8_t>>& segments, const Pass& pass,
    uint16_t pid)
{
    std::vector<std::vector<uint8_t>> packed(segments.size());
    uint8_t counter = 0;
    bool cutStartCode = false;
    bool timeless = false;
    for (size_t segment = 0; segment < segments.size(); ++segment) {
        auto& out = packed[segment];
        auto& bytes = segments[segment];
        for (size_t at = 0; at + 188 <= bytes.size(); at += 188) {
            if ((((bytes[at + 1] & 0x1f) << 8) | bytes[at + 2]) != pid)
                out.insert(out.end(), bytes.begin() + at, bytes.begin() + at + 188);
        }
        std::vector<const Got*> pictures;
        for (auto& sample : pass.samples) {
            if (sample.track == pid && sample.segment == segment)
                pictures.push_back(&sample);
        }
        // Bytes of the picture before that go at the front of the next packet.
        std::vector<uint8_t> carried;
        for (size_t index = 0; index < pictures.size(); ++index) {
            const Got& picture = *pictures[index];
            bool last = index + 1 == pictures.size();
            std::vector<uint8_t> payload = std::move(carried);
            carried.clear();
            size_t keep = picture.data.size();
            if (!last && index % 5 == 1)
                keep -= std::min<size_t>(keep - 1, 16 + index % 150);
            payload.insert(payload.end(), picture.data.begin(), picture.data.begin() + keep);
            carried.assign(picture.data.begin() + keep, picture.data.end());
            if (!last && !cutStartCode && index % 5 == 3) {
                // The next picture's start code, cut after its first two bytes.
                cutStartCode = true;
                payload.insert(payload.end(), pictures[index + 1]->data.begin(), pictures[index + 1]->data.begin() + 2);
                packPes(out, pid, counter, picture.presentationTime, picture.decodeTime, payload);
                std::vector<uint8_t> rest(pictures[index + 1]->data.begin() + 2, pictures[index + 1]->data.end());
                ++index;
                const Got& next = *pictures[index];
                packPes(out, pid, counter, next.presentationTime, next.decodeTime, rest);
                continue;
            }
            if (!timeless && picture.keyframe && payload.size() > 1000) {
                // A keyframe over two packets, the second with no time.
                timeless = true;
                std::vector<uint8_t> second(payload.begin() + payload.size() / 2, payload.end());
                payload.resize(payload.size() / 2);
                packPes(out, pid, counter, picture.presentationTime, picture.decodeTime, payload);
                packPes(out, pid, counter, -1, -1, second);
                continue;
            }
            packPes(out, pid, counter, picture.presentationTime, picture.decodeTime, payload);
        }
    }
    return packed;
}

using Bytes = std::vector<uint8_t>;

// A PAT or PMT section in one TS packet, with a CRC of zeros, which the demuxer doesn't check.
void packTable(Bytes& out, uint16_t pid, uint8_t tableId, const Bytes& body)
{
    size_t length = body.size() + 4;
    Bytes section = { tableId, static_cast<uint8_t>(0xb0 | (length >> 8)), static_cast<uint8_t>(length) };
    section.insert(section.end(), body.begin(), body.end());
    section.insert(section.end(), 4, 0);
    uint8_t packet[188];
    memset(packet, 0xff, sizeof(packet));
    packet[0] = 0x47;
    packet[1] = static_cast<uint8_t>(0x40 | (pid >> 8));
    packet[2] = static_cast<uint8_t>(pid);
    packet[3] = 0x10;
    packet[4] = 0;
    memcpy(packet + 5, section.data(), section.size());
    out.insert(out.end(), packet, packet + sizeof(packet));
}

const uint16_t kPmtPid = 0x1000;
const uint16_t kAudioPid = 0x101;

// A PAT and a PMT with one stream on kAudioPid.
Bytes tables(uint8_t type, const Bytes& descriptors)
{
    Bytes out;
    packTable(out, 0, 0x00, { 0, 1, 0xc1, 0, 0, 0, 1, static_cast<uint8_t>(0xe0 | (kPmtPid >> 8)), static_cast<uint8_t>(kPmtPid) });
    Bytes pmt = { 0, 1, 0xc1, 0, 0, static_cast<uint8_t>(0xe0 | (kAudioPid >> 8)), static_cast<uint8_t>(kAudioPid), 0xf0, 0,
        type, static_cast<uint8_t>(0xe0 | (kAudioPid >> 8)), static_cast<uint8_t>(kAudioPid),
        static_cast<uint8_t>(0xf0 | (descriptors.size() >> 8)), static_cast<uint8_t>(descriptors.size()) };
    pmt.insert(pmt.end(), descriptors.begin(), descriptors.end());
    packTable(out, kPmtPid, 0x02, pmt);
    return out;
}

// The sync frames in a raw AC-3 or E-AC-3 file at 48 kHz.
std::vector<Bytes> syncFrames(const Bytes& file)
{
    static const uint16_t kbps[] = { 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 384, 448, 512, 576, 640 };
    std::vector<Bytes> frames;
    for (size_t at = 0; at + 6 <= file.size();) {
        if (file[at] != 0x0b || file[at + 1] != 0x77)
            return {};
        size_t length;
        if ((file[at + 5] >> 3) <= 10) {
            uint8_t code = file[at + 4] & 0x3f;
            if ((file[at + 4] >> 6) || code / 2 >= sizeof(kbps) / sizeof(kbps[0]))
                return {};
            length = kbps[code / 2] * 4;
        } else
            length = ((((file[at + 2] & 7) << 8) | file[at + 3]) + 1) * 2;
        if (at + length > file.size())
            return {};
        frames.emplace_back(file.begin() + at, file.begin() + at + length);
        at += length;
    }
    return frames;
}

// The E-AC-3 frame again as a dependent substream.
Bytes dependent(Bytes frame)
{
    frame[2] = static_cast<uint8_t>((frame[2] & 0x3f) | 0x40);
    return frame;
}

Bytes cat(std::initializer_list<const Bytes*> parts)
{
    Bytes out;
    for (auto part : parts)
        out.insert(out.end(), part->begin(), part->end());
    return out;
}

const Media::Track* audioTrack(const Pass& pass)
{
    for (auto& track : pass.tracks) {
        if (track.kind == Media::TrackKind::Audio)
            return &track;
    }
    return nullptr;
}

std::vector<Got> audioSamples(const Pass& pass, const Media::Track* track)
{
    std::vector<Got> samples;
    for (auto& sample : pass.samples) {
        if (track && sample.track == track->id)
            samples.push_back(sample);
    }
    return samples;
}

const int64_t kStart = 900000;
const uint32_t kFrameTicks = 1536 * 90000 / 48000;

// The AC-3 frame again with bsid 9 or 10, the half- and quarter-rate forms.
Bytes reducedRate(Bytes frame, uint8_t bsid)
{
    frame[5] = static_cast<uint8_t>((bsid << 3) | (frame[5] & 7));
    return frame;
}

// One PES packet per frame, every one timed, under a PMT with type and descriptors. The samples
// have to be the frames back, one each, in the codec asked for at rate, 97 bytes at a time too.
void packed(const char* name, uint8_t type, const Bytes& descriptors, const std::vector<Bytes>& frames,
    Media::AudioCodec codec, uint32_t channels, uint32_t rate = 48000)
{
    const uint32_t frameTicks = 1536 * 90000 / rate;
    Bytes stream = tables(type, descriptors);
    uint8_t counter = 0;
    for (size_t index = 0; index < frames.size(); ++index) {
        int64_t time = kStart + int64_t(index) * frameTicks;
        packPes(stream, kAudioPid, counter, time, time, frames[index], 0xbd);
    }
    Pass whole = run({ stream }, SIZE_MAX);
    Pass pieces = run({ stream }, 97);
    const Media::Track* track = audioTrack(whole);
    auto samples = audioSamples(whole, track);
    bool same = samples.size() == frames.size();
    for (size_t index = 0; same && index < frames.size(); ++index) {
        same = samples[index].data == frames[index] && samples[index].decodeTime == kStart + int64_t(index) * frameTicks
            && samples[index].duration == frameTicks;
    }
    std::string what = std::string(name) + ": one " + Media::codecLabel(codec) + " track at " + std::to_string(rate) + " Hz, "
        + std::to_string(channels) + " ch, each frame a sample at its time";
    check(whole.error.empty() && track && track->audioCodec == codec && track->sampleRate == rate && track->channels == channels
            && same && pieces.samples == whole.samples,
        what.c_str());
}

// Ten seconds of 44.1 kHz ADTS frames, a frame's length that isn't a whole number of ticks, cut
// into PES packets a frame and a half long, so each packet but the first starts inside a frame and
// its frames go on from the last packet's. Every frame has to start within a tick of its exact time.
void adtsStraddled()
{
    const uint32_t kRate = 44100;
    const size_t kFrames = 431;
    const size_t kLength = 107;
    Bytes frames;
    for (size_t index = 0; index < kFrames; ++index) {
        Bytes frame = { 0xff, 0xf1, (1 << 6) | (4 << 2), static_cast<uint8_t>((2 << 6) | (kLength >> 11)),
            static_cast<uint8_t>(kLength >> 3), static_cast<uint8_t>(((kLength & 7) << 5) | 0x1f), 0xfc };
        frame.resize(kLength, static_cast<uint8_t>(index & 0x7f));
        frames.insert(frames.end(), frame.begin(), frame.end());
    }
    auto exact = [&](size_t frame) { return kStart + static_cast<int64_t>(frame * 1024 * 90000 / kRate); };
    Bytes stream = tables(0x0f, {});
    uint8_t counter = 0;
    const size_t piece = kLength * 3 / 2;
    for (size_t at = 0; at < frames.size(); at += piece) {
        Bytes payload(frames.begin() + at, frames.begin() + std::min(at + piece, frames.size()));
        int64_t time = exact((at + kLength - 1) / kLength);
        packPes(stream, kAudioPid, counter, time, time, payload, 0xc0);
    }
    Pass pass = run({ stream }, SIZE_MAX);
    auto samples = audioSamples(pass, audioTrack(pass));
    int64_t worst = 0;
    for (size_t index = 0; index < samples.size(); ++index)
        worst = std::max(worst, std::llabs(samples[index].decodeTime - exact(index)));
    printf("%zu ADTS frames at 44.1 kHz across packets, %lld ticks off at worst\n", samples.size(), static_cast<long long>(worst));
    check(samples.size() == kFrames && worst <= 1, "AAC frames that straddle packets keep their exact times");
}

int syncMain(int argc, char** argv)
{
    if (argc < 4 || argc % 4) {
        fprintf(stderr, "ts-test --sync tone.ac3 five-one.eac3 [ac3|eac3 rate channels segment]...\n");
        return 2;
    }
    Bytes ac3File = readFile(argv[2]);
    Bytes eac3File = readFile(argv[3]);
    auto ac3 = syncFrames(ac3File);
    auto eac3 = syncFrames(eac3File);
    if (ac3.size() < 5 || eac3.size() < 5) {
        fprintf(stderr, "can't read the sync frames in %s or %s\n", argv[2], argv[3]);
        return 2;
    }

    for (int index = 4; index + 3 < argc; index += 4) {
        auto codec = strcmp(argv[index], "eac3") ? Media::AudioCodec::Ac3 : Media::AudioCodec::Eac3;
        uint32_t rate = static_cast<uint32_t>(strtoul(argv[index + 1], nullptr, 10));
        uint32_t channels = static_cast<uint32_t>(strtoul(argv[index + 2], nullptr, 10));
        Bytes segment = readFile(argv[index + 3]);
        printf("%s\n", argv[index + 3]);
        Pass whole = run({ segment }, SIZE_MAX);
        Pass pieces = run({ segment }, 997);
        const Media::Track* track = audioTrack(whole);
        auto samples = audioSamples(whole, track);
        bool frames = !samples.empty();
        unsigned gaps = 0;
        for (size_t at = 0; at < samples.size(); ++at) {
            auto& data = samples[at].data;
            frames = frames && data.size() > 2 && data[0] == 0x0b && data[1] == 0x77;
            // The times are the PES packets', which wander a little off the frame count.
            if (at && std::llabs(samples[at].decodeTime - samples[at - 1].decodeTime - samples[at - 1].duration) >= samples[at - 1].duration)
                ++gaps;
        }
        if (track)
            printf("  %s %u Hz, %u ch, %zu samples\n", Media::codecLabel(track->audioCodec), track->sampleRate, track->channels,
                samples.size());
        std::string what = std::string("one ") + Media::codecLabel(codec) + " track at " + std::to_string(rate) + " Hz, "
            + std::to_string(channels) + " ch";
        check(whole.error.empty() && track && track->audioCodec == codec && track->sampleRate == rate && track->channels == channels,
            what.c_str());
        check(frames, "every audio sample starts with a sync word");
        check(!gaps, "each audio sample starts within a frame of where the one before ends");
        check(pieces.error.empty() && pieces.samples == whole.samples, "997 bytes at a time gives the same samples");
    }

    printf("packed\n");
    packed("0x81", 0x81, {}, ac3, Media::AudioCodec::Ac3, 2);
    packed("0x87", 0x87, {}, eac3, Media::AudioCodec::Eac3, 6);
    packed("0x06 with the AC-3 descriptor", 0x06, { 0x6a, 1, 0 }, ac3, Media::AudioCodec::Ac3, 2);
    packed("0x06 with the enhanced AC-3 descriptor", 0x06, { 0x7a, 1, 0 }, eac3, Media::AudioCodec::Eac3, 6);
    packed("0x06 registered as AC-3", 0x06, { 0x05, 4, 'A', 'C', '-', '3' }, ac3, Media::AudioCodec::Ac3, 2);
    packed("0x06 registered as EAC3", 0x06, { 0x05, 4, 'E', 'A', 'C', '3' }, eac3, Media::AudioCodec::Eac3, 6);
    for (uint8_t bsid : { 9, 10 }) {
        std::vector<Bytes> frames;
        for (auto& frame : ac3)
            frames.push_back(reducedRate(frame, bsid));
        std::string name = "bsid " + std::to_string(bsid);
        packed(name.c_str(), 0x81, {}, frames, Media::AudioCodec::Ac3, 2, bsid == 9 ? 24000 : 12000);
    }

    {
        // A language descriptor only.
        Bytes stream = tables(0x06, { 0x0a, 4, 'e', 'n', 'g', 0 });
        uint8_t counter = 0;
        packPes(stream, kAudioPid, counter, kStart, kStart, ac3[0], 0xbd);
        Pass pass = run({ stream }, SIZE_MAX);
        check(pass.error.empty() && pass.tracks.empty() && pass.samples.empty(), "0x06 with no AC-3 descriptor is left alone");
        check(pass.notes.size() == 1 && pass.notes[0] == "pid 257: stream type 0x06 isn't played", "and noted once");
    }

    {
        // F0 D1 | D1 F2 D3 | F4, the second packet timed off the frame count.
        Bytes d1 = dependent(eac3[1]);
        Bytes d3 = dependent(eac3[3]);
        Bytes first = eac3[0];
        first.insert(first.end(), d1.begin(), d1.begin() + d1.size() / 2);
        Bytes second(d1.begin() + d1.size() / 2, d1.end());
        second.insert(second.end(), eac3[2].begin(), eac3[2].end());
        second.insert(second.end(), d3.begin(), d3.end());
        const int64_t secondTime = kStart + kFrameTicks + 7;
        Bytes stream = tables(0x87, {});
        uint8_t counter = 0;
        packPes(stream, kAudioPid, counter, kStart, kStart, first, 0xbd);
        packPes(stream, kAudioPid, counter, secondTime, secondTime, second, 0xbd);
        packPes(stream, kAudioPid, counter, secondTime + kFrameTicks, secondTime + kFrameTicks, eac3[4], 0xbd);
        Pass whole = run({ stream }, SIZE_MAX);
        Pass pieces = run({ stream }, 97);
        auto samples = audioSamples(whole, audioTrack(whole));
        bool ok = samples.size() == 3 && samples[0].data == cat({ &eac3[0], &d1 }) && samples[0].decodeTime == kStart
            && samples[1].data == cat({ &eac3[2], &d3 }) && samples[1].decodeTime == secondTime
            && samples[2].data == eac3[4] && samples[2].decodeTime == secondTime + kFrameTicks;
        if (!ok) {
            for (auto& sample : samples)
                printf("  %zu bytes at %lld\n", sample.data.size(), static_cast<long long>(sample.decodeTime));
        }
        check(ok, "dependent frames go with the frame in front, and a PES time goes to the first frame starting in it");
        check(pieces.samples == whole.samples, "97 bytes at a time gives the same samples");
    }

    {
        // D1 F2 F3 F4 in one packet, where D1 is a dependent frame with nothing in front of it and
        // an independent frame's header 20 bytes into it. D1 goes whole, header and all.
        Bytes d1 = dependent(eac3[1]);
        std::copy(eac3[0].begin(), eac3[0].begin() + 8, d1.begin() + 20);
        Bytes stream = tables(0x87, {});
        uint8_t counter = 0;
        packPes(stream, kAudioPid, counter, kStart, kStart, cat({ &d1, &eac3[2], &eac3[3], &eac3[4] }), 0xbd);
        Pass whole = run({ stream }, SIZE_MAX);
        Pass pieces = run({ stream }, 97);
        auto samples = audioSamples(whole, audioTrack(whole));
        bool ok = samples.size() == 3 && samples[0].data == eac3[2] && samples[1].data == eac3[3] && samples[2].data == eac3[4];
        if (!ok) {
            for (auto& sample : samples)
                printf("  %zu bytes at %lld\n", sample.data.size(), static_cast<long long>(sample.decodeTime));
        }
        check(ok, "a dependent frame with nothing in front of it is stepped over whole");
        check(pieces.samples == whole.samples, "97 bytes at a time gives the same samples");
    }

    {
        // F0 | D1 F1 | F2 under 0x81: an AC-3 frame with an E-AC-3 dependent frame after it, in the
        // next packet.
        Bytes d1 = dependent(eac3[1]);
        Bytes stream = tables(0x81, {});
        uint8_t counter = 0;
        packPes(stream, kAudioPid, counter, kStart, kStart, ac3[0], 0xbd);
        packPes(stream, kAudioPid, counter, kStart + kFrameTicks, kStart + kFrameTicks, cat({ &d1, &ac3[1] }), 0xbd);
        packPes(stream, kAudioPid, counter, kStart + 2 * kFrameTicks, kStart + 2 * kFrameTicks, ac3[2], 0xbd);
        Pass whole = run({ stream }, SIZE_MAX);
        Pass pieces = run({ stream }, 97);
        auto samples = audioSamples(whole, audioTrack(whole));
        bool ok = samples.size() == 3 && samples[0].data == cat({ &ac3[0], &d1 }) && samples[1].data == ac3[1]
            && samples[2].data == ac3[2];
        if (!ok) {
            for (auto& sample : samples)
                printf("  %zu bytes at %lld\n", sample.data.size(), static_cast<long long>(sample.decodeTime));
        }
        check(ok, "an AC-3 stream's frame waits for the dependent frame in the next packet");
        check(pieces.samples == whole.samples, "97 bytes at a time gives the same samples");
    }

    printf(failures ? "%d FAILED\n" : "all passed\n", failures);
    return failures ? 1 : 0;
}

} // namespace

int main(int argc, char** argv)
{
    if (argc > 1 && !strcmp(argv[1], "--sync"))
        return syncMain(argc, argv);
    if (argc < 2) {
        fprintf(stderr, "ts-test segment...\n");
        return 2;
    }
    adtsStraddled();
    std::vector<std::vector<uint8_t>> segments;
    for (int index = 1; index < argc; ++index) {
        segments.push_back(readFile(argv[index]));
        if (segments.back().empty()) {
            fprintf(stderr, "can't read %s\n", argv[index]);
            return 2;
        }
        check(Media::TsDemuxer::sniff(segments.back().data(), segments.back().size()), "looks like a transport stream");
    }

    Pass whole = run(segments, SIZE_MAX);
    Pass pieces = run(segments, 997);
    check(whole.error.empty() && pieces.error.empty(), "every segment read");
    const Media::Track* video = nullptr;
    const Media::Track* audio = nullptr;
    for (auto& track : whole.tracks) {
        if (track.kind == Media::TrackKind::Video && !video)
            video = &track;
        else if (track.kind == Media::TrackKind::Audio && !audio)
            audio = &track;
    }
    check(whole.tracks.size() == 2 && video && audio, "one H.264 track and one AAC track");
    if (!video || !audio)
        return 1;
    printf("  video %ux%u, audio %u Hz, %u channels, config %02x %02x\n", video->width, video->height, audio->sampleRate,
        audio->channels, audio->audioConfig.size() > 0 ? audio->audioConfig[0] : 0,
        audio->audioConfig.size() > 1 ? audio->audioConfig[1] : 0);
    check(video->width && video->width == whole.spsWidth && video->height == whole.spsHeight, "the video's size is its SPS's");
    check(audio->audioConfig.size() == 2 && audio->sampleRate && audio->channels, "the audio's config came from ADTS");

    check(whole.samples == pieces.samples, "997 bytes at a time gives the same samples");
    // A discontinuity that isn't a real break, which Twitch's live playlists have now and then.
    Pass fresh = run(segments, SIZE_MAX, true);
    bool sameTracks = fresh.tracks.size() == whole.tracks.size();
    for (size_t index = 0; sameTracks && index < fresh.tracks.size(); ++index) {
        auto& a = fresh.tracks[index];
        auto& b = whole.tracks[index];
        sameTracks = a.id == b.id && a.kind == b.kind && a.audioConfig == b.audioConfig && a.timescale == b.timescale;
    }
    check(fresh.error.empty() && fresh.samples == whole.samples && sameTracks,
        "a new demuxer for each segment gives the same samples and tracks");

    unsigned badStarts = 0;
    for (auto& sample : whole.samples)
        badStarts += sample.track == video->id && !startsWithStartCode(sample.data);
    if (badStarts)
        printf("  %u video samples start partway into a NAL unit\n", badStarts);
    check(!badStarts, "every video sample starts with a start code");

    Pass again = run(packAgain(segments, whole, static_cast<uint16_t>(video->id)), SIZE_MAX);
    std::vector<Got> videoWhole;
    std::vector<Got> videoAgain;
    for (auto& sample : whole.samples) {
        if (sample.track == video->id)
            videoWhole.push_back(sample);
    }
    for (auto& sample : again.samples) {
        if (sample.track == video->id)
            videoAgain.push_back(sample);
    }
    check(again.error.empty() && videoAgain == videoWhole,
        "packed again with the picture ends moved, the video gives the same samples");

    bool startsWell = whole.startsWell.size() == segments.size();
    for (bool well : whole.startsWell)
        startsWell = startsWell && well;
    check(startsWell, "each segment's video starts with a keyframe carrying its SPS and PPS");

    // Half a video frame either way.
    const int64_t slack = 90000 / 120;
    unsigned videoSamples = 0;
    unsigned audioSamples = 0;
    unsigned gaps = 0;
    int64_t next[2] = { -1, -1 };
    for (auto& sample : whole.samples) {
        int kind = sample.track == video->id ? 0 : 1;
        (kind ? audioSamples : videoSamples) += 1;
        if (next[kind] >= 0 && std::llabs(sample.decodeTime - next[kind]) > slack) {
            printf("  %s jumps %lld ticks at %lld\n", kind ? "audio" : "video", static_cast<long long>(sample.decodeTime - next[kind]),
                static_cast<long long>(sample.decodeTime));
            ++gaps;
        }
        next[kind] = sample.decodeTime + sample.duration;
    }
    printf("  %u video and %u audio samples\n", videoSamples, audioSamples);
    check(videoSamples && audioSamples, "samples on both tracks");
    check(!gaps, "each track follows on with no gap, across segments too");

    printf(failures ? "%d FAILED\n" : "all passed\n", failures);
    return failures ? 1 : 0;
}
