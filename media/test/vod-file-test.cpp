// Runs files through Media::VodReader on the Mac, read from memory through a RangeFetcher that keeps
// what each request asked for:
//
//   vod-file-test <folder> <ffmpeg-sets.txt> <an app's CMakeLists.txt or Makefile>
//
// The folder is what make-vod-fixtures.sh makes. The checks: which audio track VodReader::pickAudio
// picks; that a file with two audio tracks hands out the chosen one's units only, with one decoder
// opened, and the other one's after chooseAudio and a seek; that an H.264 and AAC transport stream
// opens, with a keyframe and the picture size from the SPS, and that avformat's pick for it is in
// the set the app links; that Matroska with two AAC tracks opens with the default picked, its
// length, a seek to a keyframe and the other track, and that 5.1 AC-3 in Matroska decodes; that MPEG audio in a transport stream, Layer II under stream type 0x03 and
// Layer III at 24 kHz under 0x04, reads as a file and as an HLS segment and decodes; that packed
// audio segments of AAC, MP2, MP3 and AC-3 behind an ID3 timestamp read with the ID3 time, one with
// no time following on, the same whole or 97 bytes at a time; and that the first request is 256 KB
// and the ones after the open are sized to the file's bitrate. Exits 1 on any failure.

#include "AudioDecoder.h"
#include "Demuxer.h"
#include "RangeFetcher.h"
#include "TsDemuxer.h"
#include "VodReader.h"

extern "C" {
#include <libavformat/avformat.h>
#include <libavutil/log.h>
}

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace {

int failures = 0;

void check(bool ok, const char* what)
{
    printf("%s: %s\n", ok ? "ok" : "FAILED", what);
    failures += !ok;
}

std::vector<uint8_t> readFile(const std::string& path)
{
    std::ifstream in(path, std::ios::binary);
    return std::vector<uint8_t>((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

std::string readText(const std::string& path)
{
    std::ifstream in(path);
    std::stringstream text;
    text << in.rdbuf();
    return text.str();
}

// One file in memory, answering ranges the way a server that honors them does.
class MemoryFetcher final : public Media::RangeFetcher {
public:
    explicit MemoryFetcher(std::vector<uint8_t> bytes)
        : m_bytes(std::move(bytes))
    {
    }

    Media::RangeResponse getRange(const std::string&, int64_t offset, size_t length, const std::atomic<bool>&) override
    {
        lengths.push_back(length);
        Media::RangeResponse response;
        response.fileSize = static_cast<int64_t>(m_bytes.size());
        if (offset >= response.fileSize) {
            response.status = 416;
            return response;
        }
        response.status = 206;
        size_t end = std::min(m_bytes.size(), static_cast<size_t>(offset) + length);
        response.body.assign(m_bytes.begin() + offset, m_bytes.begin() + end);
        response.received = static_cast<int64_t>(response.body.size());
        return response;
    }

    std::vector<size_t> lengths;

private:
    std::vector<uint8_t> m_bytes;
};

struct Read {
    std::vector<Media::VodReader::Unit> audio;
    std::vector<Media::VodReader::Unit> video;
    double audioSeconds() const
    {
        double seconds = 0;
        for (auto& unit : audio)
            seconds += unit.duration;
        return seconds;
    }
    unsigned decodersOpened(Media::AudioCodec& codec) const
    {
        unsigned count = 0;
        for (auto& unit : audio) {
            if (unit.opensDecoder) {
                codec = unit.codec;
                ++count;
            }
        }
        return count;
    }
};

Media::Track audioTrack(const char* language, bool isDefault)
{
    Media::Track track;
    track.kind = Media::TrackKind::Audio;
    track.language = language;
    track.isDefault = isDefault;
    return track;
}

void pickRule()
{
    using Media::VodReader;
    check(VodReader::pickAudio({ audioTrack("eng", true), audioTrack("fra", false) }, "") == 0, "pick: the default, first");
    check(VodReader::pickAudio({ audioTrack("eng", false), audioTrack("fra", true) }, "") == 1, "pick: the default, second");
    check(VodReader::pickAudio({ audioTrack("eng", false), audioTrack("fra", false) }, "fr-CA") == 1, "pick: no default, the language");
    check(VodReader::pickAudio({ audioTrack("eng", false), audioTrack("fra", false) }, "") == 0, "pick: no default, no language, the first");
    check(VodReader::pickAudio({ audioTrack("eng", true), audioTrack("fre", true) }, "fr") == 1, "pick: two defaults, the language");
    check(VodReader::pickAudio({ audioTrack("", false) }, "de") == 0, "pick: one with no language");
    check(VodReader::pickAudio({ }, "en") == -1, "pick: none");
}

void twoTracks(const std::string& folder)
{
    Read read;
    std::atomic<bool> stop { false };
    MemoryFetcher fetcher(readFile(folder + "/two-audio.mp4"));
    Media::VodReader reader([&](Media::VodReader::Unit&& unit) { (unit.video ? read.video : read.audio).push_back(std::move(unit)); });
    check(reader.openFile(fetcher, "two-audio.mp4", stop), "two tracks: opens");
    while (reader.next()) { }
    check(reader.error().empty(), "two tracks: reads to the end");
    check(reader.audioTracks().size() == 2, "two tracks: lists both");
    check(reader.audioChosen() == 0, "two tracks: picks the default, the first");
    printf("  %s\n", reader.audioChoice().c_str());
    Media::AudioCodec codec {};
    check(read.decodersOpened(codec) == 1 && codec == Media::AudioCodec::Aac, "two tracks: one AAC decoder opened");
    printf("  %zu audio units, %.2f s\n", read.audio.size(), read.audioSeconds());
    check(std::fabs(read.audioSeconds() - 4) < 0.2, "two tracks: one track's 4 s of audio, not both");

    read = Read();
    check(reader.chooseAudio(1) && reader.seek(reader.start()), "two tracks: the second chosen, back to the start");
    while (reader.next()) { }
    check(read.decodersOpened(codec) == 1 && codec == Media::AudioCodec::Ac3, "two tracks: then one AC-3 decoder opened");
    check(std::fabs(read.audioSeconds() - 4) < 0.2, "two tracks: then the second's 4 s only");
    check(!reader.chooseAudio(2), "two tracks: no third");

    MemoryFetcher second(readFile(folder + "/two-audio-second.mp4"));
    Media::VodReader other([](Media::VodReader::Unit&&) { });
    check(other.openFile(second, "two-audio-second.mp4", stop) && other.audioChosen() == 1, "two tracks: picks the default, the second");
    printf("  %s\n", other.audioChoice().c_str());
}

// The set's demuxers from ffmpeg-sets.txt.
std::vector<std::string> setDemuxers(const std::string& sets, const std::string& set)
{
    std::istringstream lines(sets);
    std::string line;
    while (std::getline(lines, line)) {
        line = line.substr(0, line.find('#'));
        std::istringstream words(line);
        std::string word;
        if (!(words >> word) || word != set)
            continue;
        std::vector<std::string> out;
        bool demuxers = false;
        while (words >> word) {
            if (word.back() == ':')
                demuxers = word == "demuxer:";
            else if (demuxers)
                out.push_back(word);
        }
        return out;
    }
    return { };
}

// The set named by a CMakeLists's ffmpeg_set( line or a Makefile's FFMPEG_SET := line.
std::string appSet(const std::string& cmake)
{
    std::istringstream lines(cmake);
    std::string line;
    while (std::getline(lines, line)) {
        if (!line.rfind("FFMPEG_SET", 0)) {
            size_t assign = line.find(":=");
            size_t start = assign == std::string::npos ? assign : line.find_first_not_of(" \t", assign + 2);
            if (start != std::string::npos)
                return line.substr(start, line.find_first_of(" \t", start) - start);
        }
        if (line.rfind("ffmpeg_set(", 0))
            continue;
        size_t end = line.find(')');
        size_t space = line.rfind(' ', end);
        if (end != std::string::npos && space != std::string::npos)
            return line.substr(space + 1, end - space - 1);
    }
    return { };
}

void transportStream(const std::string& folder, const std::string& sets, const std::string& cmake)
{
    std::vector<uint8_t> bytes = readFile(folder + "/h264-aac.ts");
    // avformat's pick from every demuxer the Mac's build has. When the set has the one it picks,
    // the set alone picks it too, since nothing outside the set scored higher.
    std::vector<uint8_t> padded(bytes.begin(), bytes.begin() + std::min<size_t>(bytes.size(), 65536));
    padded.resize(padded.size() + AVPROBE_PADDING_SIZE);
    AVProbeData probe { "", padded.data(), static_cast<int>(padded.size() - AVPROBE_PADDING_SIZE), "" };
    const AVInputFormat* format = av_probe_input_format(&probe, 1);
    std::string set = appSet(cmake);
    std::vector<std::string> demuxers = setDemuxers(sets, set);
    printf("  avformat picks %s; the app links the %s set: %zu demuxers\n", format ? format->name : "nothing", set.c_str(), demuxers.size());
    check(format && std::find(demuxers.begin(), demuxers.end(), format->name) != demuxers.end(), "ts: the app's set has the demuxer");

    Read read;
    std::atomic<bool> stop { false };
    MemoryFetcher fetcher(bytes);
    Media::VodReader reader([&](Media::VodReader::Unit&& unit) { (unit.video ? read.video : read.audio).push_back(std::move(unit)); });
    bool opened = reader.openFile(fetcher, "h264-aac.ts", stop);
    printf("  %s\n", opened ? reader.streams().c_str() : reader.error().c_str());
    check(opened, "ts: opens");
    while (opened && reader.next()) { }
    check(reader.error().empty(), "ts: reads to the end");
    check(reader.streams().find("video h264 160x90") != std::string::npos, "ts: the picture size from the SPS");
    check(!read.video.empty() && read.video.front().keyframe && read.video.front().width == 160, "ts: starts on a keyframe with its size");
    size_t keyframes = std::count_if(read.video.begin(), read.video.end(), [](auto& unit) { return unit.keyframe; });
    printf("  %zu pictures, %zu keyframes, %zu audio units\n", read.video.size(), keyframes, read.audio.size());
    check(read.video.size() == 40 && keyframes == 4, "ts: 40 pictures, a keyframe every 10");
    Media::AudioCodec codec {};
    check(read.decodersOpened(codec) == 1 && codec == Media::AudioCodec::Aac && std::fabs(read.audioSeconds() - 4) < 0.2,
        "ts: 4 s of AAC");
    Media::ClipRung rung;
    check(reader.videoRung(rung) && rung.width == 160 && rung.height == 90, "ts: the clip rendition's size");
}

double decodedSeconds(const std::vector<Media::VodReader::Unit>& units);

// Matroska as Jellyfin sends an .mkv for direct play: H.264 with two AAC tracks, the second the
// default, and H.264 with 5.1 AC-3. avformat probes it, as it does every file VodReader opens.
void matroska(const std::string& folder, const std::string& sets, const std::string& cmake)
{
    std::vector<std::string> demuxers = setDemuxers(sets, appSet(cmake));
    check(std::find(demuxers.begin(), demuxers.end(), "matroska") != demuxers.end(), "mkv: the app's set has the demuxer");

    Read read;
    std::atomic<bool> stop { false };
    MemoryFetcher fetcher(readFile(folder + "/two-aac.mkv"));
    Media::VodReader reader([&](Media::VodReader::Unit&& unit) { (unit.video ? read.video : read.audio).push_back(std::move(unit)); });
    bool opened = reader.openFile(fetcher, "two-aac.mkv", stop);
    printf("  %s\n", opened ? reader.streams().c_str() : reader.error().c_str());
    check(opened, "mkv: opens");
    check(reader.streams().find("video h264 160x90") != std::string::npos, "mkv: the picture size");
    printf("  duration %.2f s, start %.2f s\n", reader.duration(), reader.start());
    check(std::fabs(reader.duration() - 4) < 0.2, "mkv: 4 s long");
    check(reader.audioTracks().size() == 2 && reader.audioChosen() == 1, "mkv: two AAC tracks, the default second one picked");
    while (opened && reader.next()) { }
    check(reader.error().empty(), "mkv: reads to the end");
    size_t keyframes = std::count_if(read.video.begin(), read.video.end(), [](auto& unit) { return unit.keyframe; });
    printf("  %zu pictures, %zu keyframes, %zu audio units, %.2f s\n", read.video.size(), keyframes, read.audio.size(), read.audioSeconds());
    check(!read.video.empty() && read.video.front().keyframe && read.video.front().width == 160, "mkv: starts on a keyframe with its size");
    check(read.video.size() == 40 && keyframes == 4, "mkv: 40 pictures, a keyframe every 10");
    Media::AudioCodec codec {};
    check(read.decodersOpened(codec) == 1 && codec == Media::AudioCodec::Aac && std::fabs(read.audioSeconds() - 4) < 0.2,
        "mkv: one track's 4 s of AAC");
    check(std::fabs(decodedSeconds(read.audio) - 4) < 0.2, "mkv: the AAC decodes");

    read = Read();
    check(reader.chooseAudio(0) && reader.seek(2), "mkv: the first track chosen, a seek to 2 s");
    while (reader.next()) { }
    double first = read.video.empty() ? -1 : read.video.front().time - reader.start();
    printf("  after the seek: first picture at %.2f s, %zu pictures, %.2f s of audio\n", first, read.video.size(), read.audioSeconds());
    check(!read.video.empty() && read.video.front().keyframe && std::fabs(first - 2) < 0.05, "mkv: the seek lands on the keyframe at 2 s");
    check(read.decodersOpened(codec) == 1 && codec == Media::AudioCodec::Aac && std::fabs(read.audioSeconds() - 2) < 0.2,
        "mkv: then the first track's last 2 s");

    Read surround;
    MemoryFetcher ac3(readFile(folder + "/surround.mkv"));
    Media::VodReader five([&](Media::VodReader::Unit&& unit) { (unit.video ? surround.video : surround.audio).push_back(std::move(unit)); });
    opened = five.openFile(ac3, "surround.mkv", stop);
    printf("  %s\n", opened ? five.streams().c_str() : five.error().c_str());
    check(opened, "mkv 5.1: opens");
    while (opened && five.next()) { }
    check(five.error().empty(), "mkv 5.1: reads to the end");
    check(surround.decodersOpened(codec) == 1 && codec == Media::AudioCodec::Ac3 && !surround.audio.empty()
        && surround.audio.front().channels == 6, "mkv 5.1: AC-3 in 6 channels");
    check(std::fabs(decodedSeconds(surround.audio) - 4) < 0.2, "mkv 5.1: the AC-3 decodes, 4 s");
}

// Decodes a run of audio units from one track, and returns the seconds that came out, or -1 when a
// unit doesn't decode.
double decodedSeconds(const std::vector<Media::VodReader::Unit>& units)
{
    if (units.empty() || !units.front().opensDecoder)
        return -1;
    auto& first = units.front();
    Media::AudioDecoder decoder;
    if (!decoder.open(first.codec, first.config, first.sampleRate, first.channels))
        return -1;
    std::vector<Media::AudioFrame> frames;
    for (auto& unit : units) {
        if (!decoder.decode(unit.data.data(), unit.data.size(), 0, frames))
            return -1;
    }
    decoder.flush(frames);
    double seconds = 0;
    for (auto& frame : frames)
        seconds += double(frame.samples) / decoder.sampleRate();
    return seconds;
}

// A transport stream with MPEG audio under stream type 0x03 or 0x04, as a file through avformat
// and as one HLS segment through TsDemuxer.
void mpegAudioInTs(const std::string& folder, const char* name, uint32_t rate, uint32_t channels)
{
    std::vector<uint8_t> bytes = readFile(folder + "/" + name);
    std::string label = name;
    for (int asSegment = 0; asSegment < 2; ++asSegment) {
        Read read;
        Media::VodReader reader([&](Media::VodReader::Unit&& unit) { (unit.video ? read.video : read.audio).push_back(std::move(unit)); });
        bool opened;
        std::string how = label + (asSegment ? " as a segment" : " as a file");
        if (asSegment)
            opened = reader.segment(bytes.data(), bytes.size(), false, true);
        else {
            std::atomic<bool> stop { false };
            MemoryFetcher fetcher(bytes);
            opened = reader.openFile(fetcher, name, stop);
            while (opened && reader.next()) { }
        }
        Media::AudioCodec codec {};
        unsigned opens = read.decodersOpened(codec);
        double decoded = decodedSeconds(read.audio);
        printf("  %s: %zu pictures, %zu audio units, %.2f s, %.2f s decoded, %u Hz %u ch%s%s\n", how.c_str(), read.video.size(),
            read.audio.size(), read.audioSeconds(), decoded, read.audio.empty() ? 0 : read.audio.front().sampleRate,
            read.audio.empty() ? 0 : read.audio.front().channels, opened ? "" : ", ", opened ? "" : reader.error().c_str());
        check(opened && reader.error().empty() && read.video.size() == 40, (how + ": opens with its pictures").c_str());
        check(opens == 1 && codec == Media::AudioCodec::Mp3 && std::fabs(read.audioSeconds() - 4) < 0.2,
            (how + ": 4 s of MPEG audio, one decoder").c_str());
        // A file's units carry no rate, which the decoder takes from the frames.
        bool format = !asSegment || (read.audio.front().sampleRate == rate && read.audio.front().channels == channels);
        check(format && std::fabs(decoded - 4) < 0.2, (how + ": decodes to 4 s with mp3float").c_str());
    }
}

// A bare audio file's frames, as avformat's raw demuxer splits them, with each one's time in 90 kHz.
struct Frame {
    std::vector<uint8_t> bytes;
    int64_t time { 0 };
};

// The test's FFmpeg has no file protocol, so avformat reads the file from memory.
struct Memory {
    std::vector<uint8_t> bytes;
    size_t at { 0 };
};

int readMemory(void* opaque, uint8_t* buffer, int size)
{
    auto* memory = static_cast<Memory*>(opaque);
    size_t count = std::min(static_cast<size_t>(size), memory->bytes.size() - memory->at);
    if (!count)
        return AVERROR_EOF;
    memcpy(buffer, memory->bytes.data() + memory->at, count);
    memory->at += count;
    return static_cast<int>(count);
}

std::vector<Frame> rawFrames(const std::string& path)
{
    std::vector<Frame> frames;
    Memory memory { readFile(path) };
    auto* buffer = static_cast<uint8_t*>(av_malloc(4096));
    AVIOContext* io = avio_alloc_context(buffer, 4096, 0, &memory, readMemory, nullptr, nullptr);
    AVFormatContext* format = avformat_alloc_context();
    format->pb = io;
    if (avformat_open_input(&format, nullptr, nullptr, nullptr) < 0) {
        av_freep(&io->buffer);
        avio_context_free(&io);
        return frames;
    }
    // ADTS has no times until the parser knows the rate.
    avformat_find_stream_info(format, nullptr);
    AVPacket* packet = av_packet_alloc();
    AVRational base = format->streams[0]->time_base;
    while (av_read_frame(format, packet) >= 0) {
        Frame frame;
        frame.bytes.assign(packet->data, packet->data + packet->size);
        frame.time = av_rescale_q(packet->pts == AV_NOPTS_VALUE ? 0 : packet->pts, base, AVRational { 1, 90000 });
        frames.push_back(std::move(frame));
        av_packet_unref(packet);
    }
    av_packet_free(&packet);
    avformat_close_input(&format);
    av_freep(&io->buffer);
    avio_context_free(&io);
    return frames;
}

// An ID3v2.4 tag with the PRIV frame HLS packed audio carries its time in, or with none when time
// is negative.
std::vector<uint8_t> id3Tag(int64_t time)
{
    static const char kOwner[] = "com.apple.streaming.transportStreamTimestamp";
    std::vector<uint8_t> frame;
    if (time >= 0) {
        uint32_t length = sizeof(kOwner) + 8;
        frame = { 'P', 'R', 'I', 'V', 0, 0, 0, static_cast<uint8_t>(length), 0, 0 };
        frame.insert(frame.end(), kOwner, kOwner + sizeof(kOwner));
        for (int shift = 56; shift >= 0; shift -= 8)
            frame.push_back(static_cast<uint8_t>(time >> shift));
    } else
        frame = { 'T', 'X', 'X', 'X', 0, 0, 0, 2, 0, 0, 3, 0 };
    std::vector<uint8_t> tag = { 'I', 'D', '3', 4, 0, 0, 0, 0, 0, static_cast<uint8_t>(frame.size()) };
    tag.insert(tag.end(), frame.begin(), frame.end());
    return tag;
}

void packedAudio(const std::string& folder, const char* name, Media::AudioCodec expected)
{
    std::vector<Frame> frames = rawFrames(folder + "/" + name);
    std::string label = std::string("packed ") + name;
    if (frames.size() < 8) {
        check(false, (label + ": the raw frames read").c_str());
        return;
    }
    // Four segments, each a quarter of the frames, from 10 s on. The third has no time.
    const int64_t start = 900000;
    std::vector<std::vector<uint8_t>> segments;
    size_t per = frames.size() / 4;
    for (size_t first = 0; first < frames.size(); first += per) {
        bool timed = segments.size() != 2;
        std::vector<uint8_t> segment = id3Tag(timed ? start + frames[first].time : -1);
        for (size_t index = first; index < std::min(frames.size(), first + per); ++index)
            segment.insert(segment.end(), frames[index].bytes.begin(), frames[index].bytes.end());
        segments.push_back(std::move(segment));
    }
    std::vector<uint8_t> ts = readFile(folder + "/h264-aac.ts");
    check(Media::TsDemuxer::sniffPacked(segments[0].data(), segments[0].size()) && !Media::TsDemuxer::sniffPacked(ts.data(), ts.size()),
        (label + ": sniffs as packed audio, and TS doesn't").c_str());

    Read read;
    Media::VodReader reader([&](Media::VodReader::Unit&& unit) { (unit.video ? read.video : read.audio).push_back(std::move(unit)); }, true);
    bool ok = true;
    std::vector<std::string> notes;
    for (size_t index = 0; index < segments.size() && ok; ++index) {
        ok = reader.segment(segments[index].data(), segments[index].size(), false, !index);
        for (auto& note : reader.takeNotes())
            notes.push_back(note);
    }
    Media::AudioCodec codec {};
    unsigned opens = read.decodersOpened(codec);
    unsigned gaps = 0;
    for (size_t index = 1; index < read.audio.size(); ++index)
        gaps += std::fabs(read.audio[index].time - read.audio[index - 1].time - read.audio[index - 1].duration) > 0.001;
    double decoded = decodedSeconds(read.audio);
    printf("  %s: %zu units from %.3f s, %.2f s, %.2f s decoded, %u gaps%s%s\n", label.c_str(), read.audio.size(),
        read.audio.empty() ? 0 : read.audio.front().time, read.audioSeconds(), decoded, gaps, ok ? "" : ", ", ok ? "" : reader.error().c_str());
    for (auto& note : notes)
        printf("    note: %s\n", note.c_str());
    check(ok && opens == 1 && codec == expected, (label + ": one track, the codec its frames say").c_str());
    check(!read.audio.empty() && std::fabs(read.audio.front().time - 10) < 0.001 && !gaps,
        (label + ": starts at the ID3 time and follows on, past a segment with none").c_str());
    check(std::fabs(read.audioSeconds() - 4) < 0.2 && std::fabs(decoded - read.audioSeconds()) < 0.2, (label + ": 4 s, all decoded").c_str());
    check(notes.size() == 2 && notes[0].find("ID3 time 10.000 s") != std::string::npos && notes[1].find("no ID3 time") != std::string::npos,
        (label + ": notes the first time and the segment with none").c_str());

    // The same through TsDemuxer 97 bytes at a time.
    auto samples = [&](size_t piece) {
        std::vector<std::pair<int64_t, std::vector<uint8_t>>> out;
        Media::TsDemuxer demuxer([&](Media::Sample&& sample) { out.emplace_back(sample.decodeTime, std::move(sample.data)); },
            Media::TsDemuxer::Input::PackedAudio);
        for (auto& segment : segments) {
            for (size_t at = 0; at < segment.size(); at += piece)
                demuxer.append(segment.data() + at, std::min(piece, segment.size() - at));
            demuxer.flush();
        }
        return out;
    };
    auto whole = samples(SIZE_MAX);
    check(!whole.empty() && whole.size() == read.audio.size() && samples(97) == whole, (label + ": the same 97 bytes at a time").c_str());
}

void rangeSizes(const std::string& folder)
{
    std::vector<uint8_t> bytes = readFile(folder + "/six-mbit.mp4");
    std::atomic<bool> stop { false };
    MemoryFetcher fetcher(bytes);
    Media::VodReader reader([](Media::VodReader::Unit&&) { });
    check(reader.openFile(fetcher, "six-mbit.mp4", stop), "ranges: opens");
    check(!fetcher.lengths.empty() && fetcher.lengths.front() == 256 * 1024, "ranges: the first asks for 256 KB");
    size_t opening = fetcher.lengths.size();
    for (int count = 0; count < 2000 && reader.next(); ++count) { }
    double expected = std::floor(reader.bytesPerSecond() * 3 / 65536) * 65536;
    printf("  %.0f KB/s, ranges %zu KB after %zu at the open, %zu requests\n", reader.bytesPerSecond() / 1024, reader.rangeBytes() / 1024,
        opening, fetcher.lengths.size());
    check(reader.rangeBytes() == expected && expected > 1024 * 1024, "ranges: 3 s at the file's bitrate");
    bool sized = fetcher.lengths.size() > opening + 1;
    for (size_t index = opening; index + 1 < fetcher.lengths.size(); ++index)
        sized = sized && fetcher.lengths[index] == reader.rangeBytes();
    check(sized, "ranges: every request after the open asks for that");
}

} // namespace

// An audio sample's priming and padding, as the demuxer read them, go with its unit to the decoder.
void unitSkips()
{
    Media::Track track;
    track.id = 2;
    track.kind = Media::TrackKind::Audio;
    Media::Sample sample;
    sample.trackId = 2;
    sample.skipStart = 1105;
    sample.skipEnd = 320;
    Media::VodReader::Configs configs;
    Media::VodReader::Unit unit;
    bool made = Media::VodReader::makeUnit(track, 44100, std::move(sample), configs, unit);
    check(made && unit.skipStart == 1105 && unit.skipEnd == 320, "an audio sample's priming and padding go with its unit");
}

int main(int argc, char** argv)
{
    if (argc != 4) {
        fprintf(stderr, "usage: vod-file-test <folder> <ffmpeg-sets.txt> <CMakeLists.txt or Makefile>\n");
        return 2;
    }
    av_log_set_level(AV_LOG_ERROR);
    std::string folder = argv[1];
    pickRule();
    unitSkips();
    twoTracks(folder);
    transportStream(folder, readText(argv[2]), readText(argv[3]));
    matroska(folder, readText(argv[2]), readText(argv[3]));
    mpegAudioInTs(folder, "h264-mp2.ts", 48000, 2);
    mpegAudioInTs(folder, "h264-mp3-lsf.ts", 24000, 1);
    packedAudio(folder, "tone.aac", Media::AudioCodec::Aac);
    packedAudio(folder, "tone.mp2", Media::AudioCodec::Mp3);
    packedAudio(folder, "tone-lsf.mp3", Media::AudioCodec::Mp3);
    packedAudio(folder, "tone.ac3", Media::AudioCodec::Ac3);
    rangeSizes(folder);
    printf("%s\n", failures ? "vod-file-test FAILED" : "vod-file-test passed");
    return failures ? 1 : 0;
}
