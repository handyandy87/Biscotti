// The reader in VodReader.h, and the blocks a file gets read through.

#include "VodReader.h"

#include "FfmpegDemuxer.h"
#include "H264.h"
#include "Mpeg2.h"
#include "RangeFetcher.h"
#include "Retry.h"
#include "TsDemuxer.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <thread>

namespace Media {

namespace {

// A file's Range requests ask for this much at a time until its bitrate is known. avformat reads
// 32 KB at a go, mostly in order, so one request serves many of its reads. The least used block
// goes when a new one comes. The first request is smaller, so the header comes in sooner.
constexpr size_t kBlock = 1024 * 1024;
constexpr size_t kFirstBlock = 256 * 1024;
constexpr size_t kBlocks = 4;
// Once the file's open, a request asks for this many seconds of it at its average bitrate, within
// kBlock and kBlockMost, so a fast clip isn't one round trip a third of a second.
constexpr double kRangeSeconds = 3;
constexpr size_t kBlockMost = 3 * 1024 * 1024;
// A file the server sends whole in place of a range is kept whole up to this much, the most a page's
// MSE track may have queued (FfmpegBackend's pushBytes), so that one answer serves every read. A
// longer one gets each block cut from a new answer, which downloads everything before it again.
constexpr size_t kWholeMost = 8 * 1024 * 1024;
// The HLS stream's rule: tries for a request that gets no answer or a 5xx with nothing buffered,
// and how much of a failed answer the page gets.
constexpr int kTries = 3;
constexpr size_t kBodyKept = 4096;
// Samples read at open to find where the file starts, which takes one from each track.
constexpr int kStartSamples = 64;
// Boxes looked through for the header's length.
constexpr int kHeaderBoxes = 64;

uint32_t be32(const uint8_t* at)
{
    return static_cast<uint32_t>(at[0]) << 24 | static_cast<uint32_t>(at[1]) << 16 | static_cast<uint32_t>(at[2]) << 8 | at[3];
}

uint64_t be64(const uint8_t* at)
{
    return static_cast<uint64_t>(be32(at)) << 32 | be32(at + 4);
}

// A language as ISO 639-1, lowercase, from a BCP 47 tag ("pt-BR") or a container's ISO 639-2 code
// ("fra", "fre"). Codes it doesn't know stay as they are.
std::string primaryLanguage(const std::string& tag)
{
    static const char* const kCodes[][3] = { { "eng", "eng", "en" }, { "fra", "fre", "fr" }, { "deu", "ger", "de" },
        { "spa", "spa", "es" }, { "ita", "ita", "it" }, { "jpn", "jpn", "ja" }, { "por", "por", "pt" },
        { "rus", "rus", "ru" }, { "zho", "chi", "zh" }, { "kor", "kor", "ko" }, { "nld", "dut", "nl" },
        { "swe", "swe", "sv" }, { "pol", "pol", "pl" } };
    std::string out = tag.substr(0, tag.find_first_of("-_"));
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    for (auto& code : kCodes) {
        if (out == code[0] || out == code[1])
            return code[2];
    }
    return out;
}

} // namespace

// A file over Range requests, read the way FfmpegDemuxer's ReadAt reads, through a few blocks kept
// in memory.
class RangeFile {
public:
    RangeFile(RangeFetcher& fetcher, std::string url, const std::atomic<bool>& stop, VodReader::Retries retries)
        : m_fetcher(fetcher)
        , m_url(std::move(url))
        , m_stop(stop)
        , m_retries(std::move(retries))
    {
    }

    // Up to size bytes from offset on: how many, 0 past the end, -1 when the request failed.
    int64_t read(int64_t offset, uint8_t* buffer, size_t size)
    {
        if (m_size >= 0 && offset >= m_size)
            return 0;
        const Block* block = nullptr;
        for (auto& candidate : m_blocks) {
            if (offset >= candidate.start && offset < candidate.start + static_cast<int64_t>(candidate.bytes.size())) {
                candidate.used = ++m_uses;
                block = &candidate;
                break;
            }
        }
        if (!block) {
            m_ended = false;
            block = fetch(offset);
            if (!block)
                return m_ended ? 0 : -1;
        }
        size_t at = static_cast<size_t>(offset - block->start);
        size_t count = std::min(size, block->bytes.size() - at);
        memcpy(buffer, block->bytes.data() + at, count);
        return static_cast<int64_t>(count);
    }

    // The whole of size bytes from offset, or false.
    bool readAll(int64_t offset, uint8_t* buffer, size_t size)
    {
        size_t got = 0;
        while (got < size) {
            int64_t count = read(offset + static_cast<int64_t>(got), buffer + got, size - got);
            if (count <= 0)
                return false;
            got += static_cast<size_t>(count);
        }
        return true;
    }

    // mvhd's duration in seconds, from the top-level moov wherever it sits, or 0.
    double movieDuration()
    {
        int64_t at = 0;
        int64_t end = m_size >= 0 ? m_size : std::numeric_limits<int64_t>::max();
        bool inMovie = false;
        for (int boxes = 0; boxes < kHeaderBoxes && end - at >= 8; ++boxes) {
            uint8_t head[16];
            if (!readAll(at, head, 8))
                return 0;
            uint64_t size = be32(head);
            int64_t header = 8;
            if (size == 1) {
                if (!readAll(at + 8, head + 8, 8))
                    return 0;
                size = be64(head + 8);
                header = 16;
            } else if (!size)
                size = static_cast<uint64_t>(end - at);
            if (size < static_cast<uint64_t>(header) || size > static_cast<uint64_t>(end - at))
                return 0;
            if (!inMovie && !memcmp(head + 4, "moov", 4)) {
                inMovie = true;
                end = at + static_cast<int64_t>(size);
                at += header;
                continue;
            }
            if (inMovie && !memcmp(head + 4, "mvhd", 4)) {
                // Version and flags, then two times, the timescale and the duration, 64 bits
                // each for version 1 and 32 for version 0.
                uint8_t body[32];
                if (!readAll(at + header, body, 20))
                    return 0;
                bool wide = body[0] == 1;
                if (wide && !readAll(at + header, body, 32))
                    return 0;
                uint32_t timescale = be32(body + (wide ? 20 : 12));
                uint64_t duration = wide ? be64(body + 24) : be32(body + 16);
                bool unknown = wide ? duration == std::numeric_limits<uint64_t>::max() : duration == 0xffffffff;
                return timescale && !unknown ? static_cast<double>(duration) / timescale : 0;
            }
            at += static_cast<int64_t>(size);
        }
        return 0;
    }

    int64_t size() const { return m_size; }
    size_t block() const { return m_block; }
    void setBlock(size_t bytes) { m_block = bytes; }

    VodReader::Failure failure;
    unsigned requests { 0 };
    // The server answered a range with the whole file, and whether it's kept whole here.
    bool rangeIgnored { false };
    bool keptWhole { false };
    // A read ended because stop was set, partway through whatever avformat was reading.
    bool stopped { false };
    // The last new connection's socket receive buffer as the system reports it, 0 before one.
    int receiveBuffer { 0 };

private:
    struct Block {
        int64_t start { 0 };
        std::vector<uint8_t> bytes;
        unsigned used { 0 };
    };

    const Block* fetch(int64_t offset)
    {
        size_t want = m_block;
        if (m_size >= 0)
            want = static_cast<size_t>(std::min<int64_t>(static_cast<int64_t>(m_block), m_size - offset));
        RangeResponse response;
        bool linkChecked = false;
        for (int attempt = 1;; ++attempt) {
            // Once a whole answer has been too long to keep, the rest ask for ranges alone.
            response = m_fetcher.getRangeOrWhole(m_url, offset, want, rangeIgnored ? 0 : kWholeMost, m_stop);
            ++requests;
            if (response.receiveBuffer > 0)
                receiveBuffer = response.receiveBuffer;
            if (m_stop) {
                stopped = true;
                return nullptr;
            }
            if (response.fileSize >= 0)
                m_size = response.fileSize;
            rangeIgnored = rangeIgnored || response.status == 200;
            if (response.whole)
                return keepWhole(std::move(response.body), offset);
            if (response.status == 416 || (response.ok() && response.body.empty() && response.error.empty())) {
                m_ended = true;
                return nullptr;
            }
            // A short answer still counts: what came gets used, and the rest gets asked for when
            // it's read.
            if (response.ok() && !response.body.empty())
                break;
            bool mayPass = Media::mayPass(response.status) || response.ok();
            double ahead = mayPass && m_retries.ahead ? m_retries.ahead() : 0;
            double wait = mayPass ? retryWait(attempt, kTries, ahead) : -1;
            // Past the last try, one that nothing answered gets one more when the link was down and
            // came back.
            bool linkBack = false;
            if (wait < 0 && mayPass && !response.status && !linkChecked) {
                linkChecked = true;
                linkBack = checkLink() == Link::Back;
                if (m_stop) {
                    stopped = true;
                    return nullptr;
                }
                if (linkBack)
                    wait = 0;
            }
            if (wait < 0) {
                size_t kept = std::min(response.body.size(), kBodyKept);
                failure.status = response.status;
                failure.body.assign(response.body.begin(), response.body.begin() + kept);
                failure.message = response.error.empty() ? "HTTP " + std::to_string(response.status) : response.error;
                return nullptr;
            }
            if (m_retries.retrying)
                m_retries.retrying(attempt, wait, ahead, linkBack);
            if (wait > 0 && !pause(wait)) {
                stopped = true;
                return nullptr;
            }
        }
        if (m_blocks.size() >= kBlocks) {
            auto least = std::min_element(
                m_blocks.begin(), m_blocks.end(), [](const Block& a, const Block& b) { return a.used < b.used; });
            m_blocks.erase(least);
        }
        m_blocks.push_back({ offset, std::move(response.body), ++m_uses });
        return &m_blocks.back();
    }

    // The whole file as the one block, which every read after finds.
    const Block* keepWhole(std::vector<uint8_t>&& bytes, int64_t offset)
    {
        keptWhole = true;
        m_blocks.clear();
        m_blocks.push_back({ 0, std::move(bytes), ++m_uses });
        if (offset >= m_size) {
            m_ended = true;
            return nullptr;
        }
        return &m_blocks.back();
    }

    bool pause(double seconds)
    {
        auto until = std::chrono::steady_clock::now() + std::chrono::duration<double>(seconds);
        while (!m_stop && std::chrono::steady_clock::now() < until)
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        return !m_stop;
    }

    RangeFetcher& m_fetcher;
    std::string m_url;
    const std::atomic<bool>& m_stop;
    VodReader::Retries m_retries;
    int64_t m_size { -1 };
    // The last fetch found the end of the file.
    bool m_ended { false };
    std::vector<Block> m_blocks;
    unsigned m_uses { 0 };
    size_t m_block { kFirstBlock };
};

int VodReader::pickAudio(const std::vector<Track>& audio, const std::string& language)
{
    if (audio.empty())
        return -1;
    std::string wanted = language.empty() ? std::string() : primaryLanguage(language);
    auto speaks = [&](const Track& track) { return !wanted.empty() && primaryLanguage(track.language) == wanted; };
    int firstDefault = -1;
    for (size_t index = 0; index < audio.size(); ++index) {
        if (!audio[index].isDefault)
            continue;
        if (speaks(audio[index]))
            return static_cast<int>(index);
        if (firstDefault < 0)
            firstDefault = static_cast<int>(index);
    }
    if (firstDefault >= 0)
        return firstDefault;
    for (size_t index = 0; index < audio.size(); ++index) {
        if (speaks(audio[index]))
            return static_cast<int>(index);
    }
    return 0;
}

VodReader::VodReader(UnitHandler onUnit, bool audioOnly)
    : m_onUnit(std::move(onUnit))
    , m_audioOnly(audioOnly)
{
}

VodReader::~VodReader() = default;

bool VodReader::fail(std::string message)
{
    if (m_error.empty())
        m_error = message.empty() ? "the media didn't read" : std::move(message);
    return false;
}

bool VodReader::segment(const uint8_t* data, size_t size, bool init, bool discontinuity)
{
    auto onSample = [this](Sample&& sample) { take(std::move(sample)); };
    if (init) {
        m_demuxer = std::make_unique<FfmpegDemuxer>(onSample);
        m_transportStream = false;
        m_packedAudio = false;
    } else if (TsDemuxer::sniff(data, size) && (!m_transportStream || discontinuity)) {
        // A transport stream's clock can start over at a discontinuity, and a new demuxer won't
        // take that for a wrap.
        m_demuxer = std::make_unique<TsDemuxer>(onSample);
        m_transportStream = true;
        m_packedAudio = false;
    } else if (!m_transportStream && TsDemuxer::sniffPacked(data, size) && (!m_packedAudio || discontinuity)) {
        // Packed audio: AAC, MP3 or AC-3 frames behind an ID3 tag with their time on TS's clock.
        m_demuxer = std::make_unique<TsDemuxer>(onSample, TsDemuxer::Input::PackedAudio);
        m_packedAudio = true;
    } else if (!m_demuxer)
        // A segment with its own moov, which FfmpegDemuxer keeps as the init.
        m_demuxer = std::make_unique<FfmpegDemuxer>(onSample);
    m_file = nullptr;
    if (!m_demuxer->append(data, size))
        return fail(m_demuxer->error());
    if (!init) {
        m_demuxer->flush();
        if (!m_demuxer->error().empty())
            return fail(m_demuxer->error());
    }
    return true;
}

std::vector<std::string> VodReader::takeNotes()
{
    return m_demuxer ? m_demuxer->takeNotes() : std::vector<std::string> { };
}

bool VodReader::openFile(RangeFetcher& fetcher, const std::string& url, const std::atomic<bool>& stop, Retries retries)
{
    m_range = std::make_unique<RangeFile>(fetcher, url, stop, std::move(retries));
    RangeFile* range = m_range.get();
    // The first block says how long the file is, which avformat wants before it reads.
    uint8_t first;
    if (!range->readAll(0, &first, 1))
        return fail(range->failure.message.empty() ? "the file is empty" : range->failure.message);
    m_duration = range->movieDuration();
    auto readAt = [range](int64_t offset, uint8_t* buffer, size_t size) { return range->read(offset, buffer, size); };
    // avformat picks the demuxer from the first bytes: mov for MP4 and M4A, mp3 or aac for a bare
    // sound file.
    auto file = std::make_unique<FfmpegDemuxer>([this](Sample&& sample) { take(std::move(sample)); }, readAt, range->size(), nullptr);
    m_file = file.get();
    m_demuxer = std::move(file);
    m_transportStream = false;
    m_packedAudio = false;
    if (!m_file->open())
        return fail(range->failure.message.empty() ? m_file->error() : range->failure.message);
    if (m_duration <= 0)
        m_duration = m_file->duration();
    if (m_audioOnly)
        m_file->skipVideo();
    m_audio.clear();
    for (auto& track : m_file->tracks()) {
        if (track.kind == TrackKind::Audio)
            m_audio.push_back(track);
    }
    m_audioChosen = pickAudio(m_audio, m_audioLanguage);
    if (m_audioChosen >= 0)
        m_file->keepAudio(m_audio[m_audioChosen].id);
    // Ranges sized to the file's bitrate from here on.
    if (range->size() > 0 && m_duration > 0) {
        m_bytesPerSecond = static_cast<double>(range->size()) / m_duration;
        double bytes = std::clamp(m_bytesPerSecond * kRangeSeconds, static_cast<double>(kBlock), static_cast<double>(kBlockMost));
        range->setBlock(static_cast<size_t>(bytes) / 65536 * 65536);
    } else
        range->setBlock(kBlock);

    m_holding = true;
    m_held.clear();
    m_heldNext = 0;
    bool videoSeen = !hasVideo();
    bool audioSeen = !hasAudio();
    for (int count = 0; count < kStartSamples && !(videoSeen && audioSeen); ++count) {
        size_t before = m_held.size();
        if (!m_file->next())
            break;
        for (size_t index = before; index < m_held.size(); ++index)
            (m_held[index].video ? videoSeen : audioSeen) = true;
    }
    m_holding = false;
    if (!m_file->error().empty())
        return fail(range->failure.message.empty() ? m_file->error() : range->failure.message);
    if (m_held.empty())
        return fail("the file has nothing to play");
    m_start = std::numeric_limits<double>::infinity();
    for (auto& unit : m_held)
        m_start = std::min(m_start, unit.time);
    m_fileOpen = true;
    return true;
}

bool VodReader::next()
{
    if (m_heldNext < m_held.size()) {
        m_onUnit(std::move(m_held[m_heldNext++]));
        if (m_heldNext == m_held.size()) {
            m_held.clear();
            m_heldNext = 0;
        }
        return true;
    }
    if (!m_file)
        return fail("no file is open");
    if (m_file->next())
        return true;
    // Not the file's error, and seek() reads again.
    if (m_range && m_range->stopped)
        return false;
    if (!m_file->error().empty())
        fail(m_range && !m_range->failure.message.empty() ? m_range->failure.message : m_file->error());
    return false;
}

bool VodReader::seek(double seconds)
{
    if (!m_file)
        return fail("no file is open");
    m_held.clear();
    m_heldNext = 0;
    // The first audio frame after it carries the config again, for a decoder that starts over.
    m_configs.clear();
    const Track* chosen = nullptr;
    for (auto& track : m_file->tracks()) {
        if (track.kind == TrackKind::Video && !chosen && !m_audioOnly)
            chosen = &track;
    }
    for (auto& track : m_file->tracks()) {
        if (track.kind == TrackKind::Audio && !chosen && (m_audioChosen < 0 || track.id == m_audio[m_audioChosen].id))
            chosen = &track;
    }
    if (!chosen)
        return fail("the file has nothing to play");
    if (m_range && m_range->stopped) {
        m_range->stopped = false;
        m_file->forgetError();
        m_error.clear();
    }
    if (m_file->seek(chosen->id, std::llround(seconds * chosen->timescale)))
        return true;
    return fail(m_range && !m_range->failure.message.empty() ? m_range->failure.message : m_file->error());
}

bool VodReader::chooseAudio(int index)
{
    if (!m_file || index < 0 || static_cast<size_t>(index) >= m_audio.size())
        return false;
    m_audioChosen = index;
    m_file->keepAudio(m_audio[index].id);
    return true;
}

std::string VodReader::audioChoice() const
{
    if (m_audioChosen < 0)
        return "no audio";
    const Track& track = m_audio[m_audioChosen];
    char line[160];
    snprintf(line, sizeof(line), "track %d of %zu (%s, %s%s), %s", m_audioChosen + 1, m_audio.size(), codecName(track.audioCodec),
        track.language.empty() ? "no language" : track.language.c_str(), track.isDefault ? ", the default" : "",
        m_audio.size() > 1 ? "the others left out" : "the only one");
    return line;
}

size_t VodReader::rangeBytes() const
{
    return m_range ? m_range->block() : 0;
}

int VodReader::receiveBuffer() const
{
    return m_range ? m_range->receiveBuffer : 0;
}

bool VodReader::readStopped() const
{
    return m_range && m_range->stopped;
}

const VodReader::Failure& VodReader::failure() const
{
    static const Failure none;
    return m_range ? m_range->failure : none;
}

unsigned VodReader::requests() const
{
    return m_range ? m_range->requests : 0;
}

bool VodReader::rangeIgnored() const
{
    return m_range && m_range->rangeIgnored;
}

bool VodReader::keptWhole() const
{
    return m_range && m_range->keptWhole;
}

bool VodReader::hasVideo() const
{
    if (!m_demuxer || m_audioOnly)
        return false;
    auto& tracks = m_demuxer->tracks();
    return std::any_of(tracks.begin(), tracks.end(), [](const Track& track) { return track.kind == TrackKind::Video; });
}

bool VodReader::hasAudio() const
{
    if (!m_demuxer)
        return false;
    auto& tracks = m_demuxer->tracks();
    return std::any_of(tracks.begin(), tracks.end(), [](const Track& track) { return track.kind == TrackKind::Audio; });
}

bool VodReader::videoRung(ClipRung& rung) const
{
    if (!m_demuxer || m_audioOnly)
        return false;
    for (auto& track : m_demuxer->tracks()) {
        if (track.kind != TrackKind::Video || track.videoCodec != VideoCodec::H264)
            continue;
        rung = ClipRung();
        rung.width = track.width;
        rung.height = track.height;
        // A transport stream's size comes from its SPS, since avformat has no H.264 parser here.
        if (!rung.width || !rung.height)
            H264::pictureSizeIn(track.parameterSets.data(), track.parameterSets.size(), rung.width, rung.height);
        rung.frameRate = track.frameRate;
        H264::SequenceInfo info;
        if (H264::sequenceInfoIn(track.parameterSets.data(), track.parameterSets.size(), info) && info.parsed)
            rung.reorder = info.reorder;
        return true;
    }
    return false;
}

std::vector<Track> VodReader::videoTracks() const
{
    std::vector<Track> video;
    if (!m_demuxer || m_audioOnly)
        return video;
    for (auto& track : m_demuxer->tracks()) {
        if (track.kind != TrackKind::Video)
            continue;
        video.push_back(track);
        Track& added = video.back();
        if ((!added.width || !added.height) && added.videoCodec == VideoCodec::H264)
            H264::pictureSizeIn(added.parameterSets.data(), added.parameterSets.size(), added.width, added.height);
    }
    return video;
}

std::string VodReader::streams() const
{
    std::string out;
    if (m_demuxer) {
        for (auto& track : m_demuxer->tracks()) {
            char line[64];
            if (track.kind == TrackKind::Video && !m_audioOnly) {
                uint32_t width = track.width;
                uint32_t height = track.height;
                if ((!width || !height) && track.videoCodec == VideoCodec::H264)
                    H264::pictureSizeIn(track.parameterSets.data(), track.parameterSets.size(), width, height);
                snprintf(line, sizeof(line), "video %s %ux%u", track.videoCodec == VideoCodec::Mpeg2 ? "mpeg2" : "h264", width, height);
            }
            else if (track.kind == TrackKind::Audio)
                snprintf(line, sizeof(line), "audio %s %u Hz %u ch", codecName(track.audioCodec), track.sampleRate, track.channels);
            else
                continue;
            out += out.empty() ? "" : ", ";
            out += line;
        }
    }
    return out.empty() ? "no streams" : out;
}

bool VodReader::makeUnit(const Track& track, uint32_t timescale, Sample&& sample, Configs& configs, Unit& unit)
{
    if (!timescale || track.kind == TrackKind::Other)
        return false;
    unit = Unit();
    unit.video = track.kind == TrackKind::Video;
    unit.time = static_cast<double>(unit.video ? sample.presentationTime : sample.decodeTime) / timescale;
    unit.duration = static_cast<double>(sample.duration) / timescale;
    unit.keyframe = sample.keyframe;
    if (unit.video)
        unit.videoCodec = track.videoCodec;
    if (unit.video && track.videoCodec == VideoCodec::Mpeg2) {
        // Every MPEG-2 unit says its type, since a B picture can be left out whatever the demuxer
        // made of it, and an I picture is a keyframe.
        PictureKind kind = Mpeg2::pictureKind(sample.data.data(), sample.data.size());
        unit.pictureType = kind.type;
        unit.reference = kind.reference;
        unit.keyframe = sample.keyframe || kind.type == 'I';
        if (!Mpeg2::pictureSizeIn(sample.data.data(), sample.data.size(), unit.width, unit.height) && unit.keyframe) {
            unit.width = track.width;
            unit.height = track.height;
        }
    } else if (unit.video && sample.keyframe) {
        H264::pictureSizeIn(sample.data.data(), sample.data.size(), unit.width, unit.height);
        int matrix = -1;
        int fullRange = -1;
        H264::colorIn(sample.data.data(), sample.data.size(), matrix, fullRange);
        unit.matrix = static_cast<int8_t>(matrix);
        unit.fullRange = static_cast<int8_t>(fullRange);
    } else if (unit.video)
        unit.reference = H264::pictureKind(sample.data.data(), sample.data.size()).reference;
    if (!unit.video) {
        unit.skipStart = sample.skipStart;
        unit.skipEnd = sample.skipEnd;
        auto known = std::find_if(configs.begin(), configs.end(), [&](const auto& entry) { return entry.track == track.id; });
        if (known == configs.end() || known->codec != track.audioCodec || known->bytes != track.audioConfig) {
            if (known == configs.end())
                configs.push_back({ track.id, track.audioCodec, track.audioConfig });
            else {
                known->codec = track.audioCodec;
                known->bytes = track.audioConfig;
            }
            unit.opensDecoder = true;
            unit.codec = track.audioCodec;
            unit.config = track.audioConfig;
            unit.sampleRate = track.sampleRate;
            unit.channels = track.channels;
        }
    }
    unit.data = std::move(sample.data);
    return true;
}

// From whichever demuxer is reading.
void VodReader::take(Sample&& sample)
{
    const Track* track = m_demuxer->track(sample.trackId);
    if (track && track->kind == TrackKind::Video && m_audioOnly)
        return;
    Unit unit;
    // Only the chosen audio track goes to the decoder, which takes one codec at a time.
    if (track && track->kind == TrackKind::Audio && m_audioChosen >= 0 && track->id != m_audio[m_audioChosen].id)
        return;
    if (!track || !makeUnit(*track, track->timescale, std::move(sample), m_configs, unit))
        return;
    if (m_holding)
        m_held.push_back(std::move(unit));
    else
        m_onUnit(std::move(unit));
}

} // namespace Media
