#include "BiscottiMedia.h"

#include "AudioDecoder.h"
#include "Demuxer.h"
#include "Fetcher.h"
#include "FfmpegVideo.h"
#include "HardwareH264.h"
#include "LeaseVideo.h"
#include "PcmConvert.h"
#include "RangeFetcher.h"
#include "Screen.h"
#include "SoftwareVideo.h"
#include "UrlLog.h"
#include "VodReader.h"

#include <coreinit/debug.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <deque>
#include <mutex>
#include <sys/stat.h>

namespace Biscotti::Media {

namespace {

Codec codecFor(::Media::AudioCodec codec)
{
    switch (codec) {
    case ::Media::AudioCodec::Mp3:
        return Codec::Mp3;
    case ::Media::AudioCodec::Ac3:
        return Codec::Ac3;
    case ::Media::AudioCodec::Eac3:
        return Codec::Eac3;
    case ::Media::AudioCodec::Opus:
        return Codec::Opus;
    case ::Media::AudioCodec::Flac:
        return Codec::Flac;
    case ::Media::AudioCodec::Vorbis:
        return Codec::Vorbis;
    default:
        return Codec::Aac;
    }
}

Codec codecFor(::Media::VideoCodec codec)
{
    return codec == ::Media::VideoCodec::Mpeg2 ? Codec::Mpeg2 : Codec::H264;
}

::Media::AudioCodec audioCodec(Codec codec)
{
    switch (codec) {
    case Codec::Mp3:
        return ::Media::AudioCodec::Mp3;
    case Codec::Ac3:
        return ::Media::AudioCodec::Ac3;
    case Codec::Eac3:
        return ::Media::AudioCodec::Eac3;
    case Codec::Opus:
        return ::Media::AudioCodec::Opus;
    case Codec::Flac:
        return ::Media::AudioCodec::Flac;
    case Codec::Vorbis:
        return ::Media::AudioCodec::Vorbis;
    default:
        return ::Media::AudioCodec::Aac;
    }
}

// A file on a local volume, answering ranges the way a server that honors them does. Never seeks
// past the end, which the console's filesystem refuses.
class FileRanges final : public ::Media::RangeFetcher {
public:
    ~FileRanges() override
    {
        if (m_file)
            fclose(m_file);
    }

    bool open(const std::string& path, std::string& error)
    {
        m_file = fopen(path.c_str(), "rb");
        struct stat info { };
        if (!m_file || fstat(fileno(m_file), &info) != 0) {
            error = "can't open " + path;
            return false;
        }
        m_size = static_cast<int64_t>(info.st_size);
        return true;
    }

    ::Media::RangeResponse getRange(const std::string&, int64_t offset, size_t length, const std::atomic<bool>&) override
    {
        ::Media::RangeResponse response;
        response.fileSize = m_size;
        if (offset < 0 || offset >= m_size) {
            response.status = 416;
            return response;
        }
        size_t wanted = static_cast<size_t>(std::min<int64_t>(static_cast<int64_t>(length), m_size - offset));
        response.body.resize(wanted);
        size_t got = 0;
        if (fseeko(m_file, static_cast<off_t>(offset), SEEK_SET) == 0)
            got = fread(response.body.data(), 1, wanted, m_file);
        response.body.resize(got);
        response.received = static_cast<int64_t>(got);
        if (got < wanted)
            response.error = "the file read came back short";
        response.status = 206;
        return response;
    }

private:
    FILE* m_file { nullptr };
    int64_t m_size { 0 };
};

// A Fetcher's ranges. One that cuts a whole answer refuses a range past the end with 416, so the
// file's last range is asked for again up to the end.
class FetcherRanges final : public ::Media::RangeFetcher {
public:
    explicit FetcherRanges(::Media::Fetcher& fetcher)
        : m_fetcher(fetcher)
    {
    }

    ::Media::RangeResponse getRange(const std::string& url, int64_t offset, size_t length, const std::atomic<bool>& stop) override
    {
        ::Media::Response answer = m_fetcher.getRange(url, static_cast<uint64_t>(offset), length, stop);
        if (answer.status == 416 && length)
            answer = m_fetcher.getRange(url, static_cast<uint64_t>(offset), 0, stop);
        ::Media::RangeResponse response;
        static_cast<::Media::Response&>(response) = std::move(answer);
        response.received = static_cast<int64_t>(response.body.size());
        if (response.status == 200)
            response.status = 206;
        return response;
    }

private:
    ::Media::Fetcher& m_fetcher;
};

} // namespace

const char* codecName(Codec codec)
{
    switch (codec) {
    case Codec::H264:
        return "h264";
    case Codec::Mpeg2:
        return "mpeg2";
    case Codec::Mp3:
        return "mp3";
    case Codec::Ac3:
        return "ac3";
    case Codec::Eac3:
        return "eac3";
    case Codec::Opus:
        return "opus";
    case Codec::Flac:
        return "flac";
    case Codec::Vorbis:
        return "vorbis";
    default:
        return "aac";
    }
}

struct File::Impl {
    explicit Impl(bool audioOnly)
        : reader([this](::Media::VodReader::Unit&& unit) { units.push_back(std::move(unit)); }, audioOnly)
    {
    }

    std::unique_ptr<::Media::RangeFetcher> ranges;
    std::string url;
    std::atomic<bool> stop { false };
    std::deque<::Media::VodReader::Unit> units;
    ::Media::VodReader reader;
    int videoTrack { -1 };
};

File::File() = default;

File::~File() = default;

bool File::open(const std::string& path, const OpenOptions& options)
{
    m = std::make_unique<Impl>(options.audioOnly);
    m_tracks.clear();
    m_error.clear();
    auto ranges = std::make_unique<FileRanges>();
    if (!ranges->open(path, m_error))
        return false;
    m->ranges = std::move(ranges);
    m->url = path;
    m->reader.setAudioLanguage(options.audioLanguage);
    return finishOpen(m->reader.openFile(*m->ranges, m->url, m->stop));
}

bool File::open(::Media::Fetcher& fetcher, const std::string& url, const OpenOptions& options)
{
    m = std::make_unique<Impl>(options.audioOnly);
    m_tracks.clear();
    m_error.clear();
    m->ranges = std::make_unique<FetcherRanges>(fetcher);
    m->url = url;
    m->reader.setAudioLanguage(options.audioLanguage);
    return finishOpen(m->reader.openFile(*m->ranges, m->url, m->stop));
}

bool File::finishOpen(bool opened)
{
    if (!opened) {
        m_error = m->reader.error().empty() ? "the file didn't open" : m->reader.error();
        return false;
    }
    double duration = m->reader.duration();
    for (auto& video : m->reader.videoTracks()) {
        Track track;
        track.index = static_cast<int>(m_tracks.size());
        track.kind = Kind::Video;
        track.codec = codecFor(video.videoCodec);
        track.duration = duration;
        track.width = video.width;
        track.height = video.height;
        track.frameRate = video.frameRate;
        if (m->videoTrack < 0)
            m->videoTrack = track.index;
        m_tracks.push_back(track);
    }
    const auto& audio = m->reader.audioTracks();
    for (size_t i = 0; i < audio.size(); i++) {
        Track track;
        track.index = static_cast<int>(m_tracks.size());
        track.kind = Kind::Audio;
        track.codec = codecFor(audio[i].audioCodec);
        track.duration = duration;
        track.sampleRate = audio[i].sampleRate;
        track.channels = audio[i].channels;
        track.language = audio[i].language;
        track.isDefault = audio[i].isDefault;
        track.chosen = static_cast<int>(i) == m->reader.audioChosen();
        m_tracks.push_back(track);
    }
    OSReport("BiscottiMedia: opened %s: %s, %.3f s\n", ::Media::urlForLog(m->url).c_str(), describe().c_str(), duration);
    return true;
}

double File::duration() const
{
    return m ? m->reader.duration() : 0;
}

double File::start() const
{
    return m ? m->reader.start() : 0;
}

bool File::read(Sample& sample)
{
    if (!m || !m->reader.fileOpen()) {
        m_error = "no file is open";
        return false;
    }
    while (m->units.empty()) {
        if (!m->reader.next()) {
            m_error = m->reader.error();
            return false;
        }
    }
    ::Media::VodReader::Unit unit = std::move(m->units.front());
    m->units.pop_front();
    sample = Sample();
    sample.kind = unit.video ? Kind::Video : Kind::Audio;
    sample.time = unit.time;
    sample.duration = unit.duration;
    sample.keyframe = unit.keyframe;
    if (unit.video) {
        sample.track = std::max(m->videoTrack, 0);
        sample.codec = codecFor(unit.videoCodec);
        sample.width = unit.width;
        sample.height = unit.height;
    } else {
        int videoTracks = static_cast<int>(std::count_if(m_tracks.begin(), m_tracks.end(), [](const Track& track) {
            return track.kind == Kind::Video;
        }));
        sample.track = videoTracks + std::max(m->reader.audioChosen(), 0);
        sample.codec = codecFor(unit.codec);
        sample.opensDecoder = unit.opensDecoder;
        sample.config = std::move(unit.config);
        sample.sampleRate = unit.sampleRate;
        sample.channels = unit.channels;
        sample.skipStart = unit.skipStart;
        sample.skipEnd = unit.skipEnd;
    }
    sample.data = std::move(unit.data);
    return true;
}

bool File::seek(double seconds)
{
    if (!m || !m->reader.fileOpen()) {
        m_error = "no file is open";
        return false;
    }
    m->stop.store(false);
    m->units.clear();
    // A NaN reads as the start, which would otherwise reach llround.
    if (!(seconds > 0))
        seconds = 0;
    if (!m->reader.seek(seconds)) {
        m_error = m->reader.error();
        return false;
    }
    return true;
}

bool File::chooseAudio(int index)
{
    if (!m || index < 0 || index >= static_cast<int>(m_tracks.size()) || m_tracks[index].kind != Kind::Audio)
        return false;
    int first = index;
    while (first > 0 && m_tracks[first - 1].kind == Kind::Audio)
        first--;
    if (!m->reader.chooseAudio(index - first))
        return false;
    ::Media::VodReader::dropAudio(m->units);
    for (auto& track : m_tracks)
        track.chosen = track.index == index;
    return true;
}

void File::stop()
{
    if (m)
        m->stop.store(true);
}

std::string File::describe() const
{
    std::string out;
    char line[96];
    for (auto& track : m_tracks) {
        if (track.kind == Kind::Video)
            snprintf(line, sizeof(line), "video %s %ux%u %.3g fps", codecName(track.codec), track.width, track.height, track.frameRate);
        else
            snprintf(line, sizeof(line), "audio %s %u Hz %u ch%s", codecName(track.codec), track.sampleRate, track.channels,
                track.chosen ? "" : " (not chosen)");
        if (!out.empty())
            out += ", ";
        out += line;
    }
    return out.empty() ? "no tracks" : out;
}

struct AudioDecoder::Impl {
    std::unique_ptr<::Media::AudioDecoder> decoder;
    std::vector<::Media::AudioFrame> frames;
};

AudioDecoder::AudioDecoder()
    : m(std::make_unique<Impl>())
{
}

AudioDecoder::~AudioDecoder() = default;

bool AudioDecoder::isOpen() const
{
    return m->decoder != nullptr;
}

namespace {

void appendPcm(std::vector<::Media::AudioFrame>& frames, std::vector<Pcm>& out)
{
    for (auto& frame : frames) {
        Pcm pcm;
        pcm.sampleRate = frame.sampleRate;
        pcm.channels = frame.channels;
        pcm.frames = frame.samples;
        pcm.time = frame.pts == ::Media::AudioFrame::NoPts ? 0 : static_cast<double>(frame.pts) / 1e6;
        ::Media::appendInterleavedPcm16(pcm.samples, frame.samples, frame.channels, [&](size_t channel) { return frame.channel(channel); });
        out.push_back(std::move(pcm));
    }
    frames.clear();
}

} // namespace

bool AudioDecoder::decode(const Sample& sample, std::vector<Pcm>& out)
{
    m_error.clear();
    if (sample.kind != Kind::Audio) {
        m_error = "not an audio sample";
        return false;
    }
    if (sample.opensDecoder || !m->decoder) {
        if (!sample.opensDecoder && sample.codec == Codec::Aac && sample.config.empty()) {
            m_error = "the decoder opens at a sample with opensDecoder set";
            return false;
        }
        auto decoder = std::make_unique<::Media::AudioDecoder>();
        if (!decoder->open(audioCodec(sample.codec), sample.config, sample.sampleRate, sample.channels)) {
            m_error = decoder->error().empty() ? std::string("this build has no ") + codecName(sample.codec) + " decoder" : decoder->error();
            m->decoder.reset();
            return false;
        }
        m->decoder = std::move(decoder);
    }
    int64_t pts = std::llround(sample.time * 1e6);
    bool decoded = m->decoder->decode(sample.data.data(), sample.data.size(), pts, m->frames, sample.skipStart, sample.skipEnd);
    appendPcm(m->frames, out);
    if (!decoded)
        m_error = m->decoder->error();
    return decoded;
}

bool AudioDecoder::flush(std::vector<Pcm>& out)
{
    if (!m->decoder)
        return true;
    bool flushed = m->decoder->flush(m->frames);
    appendPcm(m->frames, out);
    return flushed;
}

// The decoder's state is behind lock, which the screen's thread only tries for, so a decode
// running never holds up a frame: the screen gets the picture it had, whose slot stays out of the
// decoder until a later frame has been handed over.
struct VideoDecoder::Impl final : Present::VideoSource, ::Media::HardwareH264::Holder {
    static constexpr int kSlots = ::Media::HardwareH264::kTextures;

    ~Impl() override { close(); }

    struct Ready {
        int slot;
        double time;
    };

    bool videoFrame(Present::VideoFrame& frame) override
    {
        std::unique_lock<std::mutex> locker(lock, std::try_to_lock);
        if (!locker.owns_lock()) {
            if (handed.load() < 0)
                return false;
            frame = handedFrame;
            return true;
        }
        if (current < 0 || !decoder)
            return false;
        if (current != handed) {
            Present::VideoFrame next;
            if (!decoder->picture(current, next))
                return false;
            if (handed >= 0 && handed == retired) {
                freeSlots.push_back(retired);
                retired = -1;
            }
            handed = current;
            handedFrame = next;
            shown.fetch_add(1);
        }
        frame = handedFrame;
        return true;
    }

    void stopDecoding() override { releases.fetch_add(1); }
    void setUpAgain() override { }

    // With lock held: every picture not on screen goes back, and so does the one on screen when
    // keepCurrent is false.
    void dropPictures(bool keepCurrent)
    {
        std::vector<int> back;
        for (auto& ready : readyPictures)
            back.push_back(ready.slot);
        readyPictures.clear();
        if (decoder && setUp)
            decoder->reset(back);
        if (!keepCurrent) {
            current = -1;
            handed = -1;
            retired = -1;
        }
        freeSlots.clear();
        for (int slot = 0; slot < kSlots; slot++)
            if (slot != current && slot != retired)
                freeSlots.push_back(slot);
        needKeyframe = true;
    }

    void takeOutputs()
    {
        int slot;
        double time;
        while (decoder && decoder->takeOutput(&slot, &time) == 1)
            readyPictures.push_back({ slot, time });
    }

    void close()
    {
        std::lock_guard<std::mutex> locker(lock);
        handed = -1;
        if (decoder && setUp)
            decoder->cleanup();
        decoder.reset();
        lease.reset();
        setUp = false;
        readyPictures.clear();
        current = handed = retired = -1;
        needKeyframe = true;
    }

    std::mutex lock;
    std::unique_ptr<::Media::HardwareH264::Lease> lease;
    std::unique_ptr<::Media::VideoDecoder> decoder;
    bool setUp { false };
    Codec codec { Codec::H264 };
    uint32_t width { 0 };
    uint32_t height { 0 };
    std::vector<int> freeSlots;
    std::deque<Ready> readyPictures;
    // The slot present() picked, the one the screen has, and one present() moved past while the
    // screen still had it. handed is written with lock held and read without it when the screen
    // finds the lock taken.
    int current { -1 };
    std::atomic<int> handed { -1 };
    int retired { -1 };
    Present::VideoFrame handedFrame;
    bool needKeyframe { true };
    bool flushed { false };
    std::atomic<unsigned> releases { 0 };
    unsigned releasesSeen { 0 };
    std::atomic<unsigned> shown { 0 };
    std::string error;
};

VideoDecoder::VideoDecoder()
    : m(std::make_unique<Impl>())
{
    // Sets the decoder's block aside on the first call, while the heap is still in one piece.
    ::Media::HardwareH264::shared();
}

VideoDecoder::~VideoDecoder() = default;

VideoDecoder::Result VideoDecoder::decode(const Sample& sample)
{
    std::lock_guard<std::mutex> locker(m->lock);
    m->error.clear();
    if (sample.kind != Kind::Video) {
        m->error = "not a video sample";
        return Result::Failed;
    }
    unsigned releases = m->releases.load();
    if (releases != m->releasesSeen) {
        m->releasesSeen = releases;
        OSReport("BiscottiMedia: video stopped for a foreground release, waiting for a keyframe\n");
        m->handed = -1;
        if (m->decoder && m->setUp)
            m->decoder->cleanup();
        m->setUp = false;
        m->dropPictures(false);
    }
    bool hardware = sample.codec == Codec::H264;
    if (hardware && !::Media::HardwareH264::shared().foreground()) {
        m->needKeyframe = true;
        return Result::NotNow;
    }
    if (m->needKeyframe && !sample.keyframe)
        return Result::Decoded;

    bool resized = sample.keyframe && sample.width && sample.height && (sample.width != m->width || sample.height != m->height);
    if (!m->decoder || !m->setUp || m->flushed || resized || sample.codec != m->codec) {
        uint32_t width = sample.width ? sample.width : m->width;
        uint32_t height = sample.height ? sample.height : m->height;
        if (!width || !height) {
            m->error = "a keyframe with no picture size";
            return Result::Failed;
        }
        // A new size or codec draws into the slots again from the start; otherwise the picture on
        // screen keeps its slot until the next one replaces it. A software decoder's pictures go
        // with its pool at cleanup, so the screen lets go of them before that.
        bool keepCurrent = m->decoder && m->setUp && !resized && sample.codec == m->codec && !m->decoder->software();
        if (!keepCurrent)
            m->handed = -1;
        if (m->decoder && m->setUp)
            m->decoder->cleanup();
        m->setUp = false;
        if (sample.codec != m->codec || !m->decoder) {
            m->decoder.reset();
            if (hardware) {
                if (!m->lease)
                    m->lease = ::Media::HardwareH264::shared().take(*m);
                if (!m->lease) {
                    m->error = "another player has the video decoder";
                    return Result::NotNow;
                }
                m->decoder = std::make_unique<::Media::LeaseVideo>(*m->lease);
            } else {
                m->lease.reset();
                auto codec = ::Media::FfmpegVideoCodec::make(::Media::VideoCodec::Mpeg2);
                if (!codec) {
                    m->error = std::string("this build has no ") + codecName(sample.codec) + " decoder";
                    return Result::Failed;
                }
                m->decoder = std::make_unique<::Media::SoftwareVideo>(std::move(codec), [](const std::string& line) {
                    OSReport("BiscottiMedia: %s\n", line.c_str());
                });
            }
            m->codec = sample.codec;
        }
        m->dropPictures(keepCurrent);
        m->flushed = false;
        int result = m->decoder->setup(static_cast<int>(width), static_cast<int>(height), Impl::kSlots, ::Media::HardwareH264::kMaxUnit);
        if (result) {
            m->error = "the video decoder didn't set up";
            // Only a release turning the setup down goes again; with the foreground the decoder
            // won't take this picture.
            return hardware && !::Media::HardwareH264::shared().foreground() ? Result::NotNow : Result::Failed;
        }
        m->setUp = true;
        m->width = width;
        m->height = height;
        OSReport("BiscottiMedia: video decoder set up for %ux%u %s, %s\n", width, height, codecName(sample.codec),
            m->decoder->software() ? "software" : "hardware");
    }
    if (m->freeSlots.empty())
        return Result::Full;
    int slot = m->freeSlots.back();
    m->freeSlots.pop_back();

    ::Media::VodReader::Unit unit;
    unit.video = true;
    unit.time = sample.time;
    unit.duration = sample.duration;
    unit.keyframe = sample.keyframe;
    unit.width = sample.width;
    unit.height = sample.height;
    unit.videoCodec = sample.codec == Codec::Mpeg2 ? ::Media::VideoCodec::Mpeg2 : ::Media::VideoCodec::H264;
    unit.data = sample.data;
    int result = m->decoder->decode(unit, slot);
    if (result != 0)
        m->freeSlots.push_back(slot);
    if (result == WIIU_DECODER_NOT_NOW) {
        m->needKeyframe = true;
        return Result::NotNow;
    }
    if (result != 0 && result != WIIU_DECODER_NO_PICTURE) {
        m->error = "the video decoder failed with " + std::to_string(result);
        bool keepCurrent = !m->decoder->software();
        if (!keepCurrent)
            m->handed = -1;
        m->decoder->cleanup();
        m->setUp = false;
        m->dropPictures(keepCurrent);
        return Result::Failed;
    }
    m->needKeyframe = false;
    m->takeOutputs();
    return Result::Decoded;
}

bool VideoDecoder::present(double now)
{
    std::lock_guard<std::mutex> locker(m->lock);
    int picked = -1;
    while (!m->readyPictures.empty() && (m->readyPictures.front().time <= now || (m->current < 0 && picked < 0))) {
        if (picked >= 0)
            m->freeSlots.push_back(picked);
        picked = m->readyPictures.front().slot;
        m->readyPictures.pop_front();
    }
    if (picked < 0)
        return false;
    if (m->current >= 0) {
        if (m->current == m->handed) {
            if (m->retired >= 0)
                m->freeSlots.push_back(m->retired);
            m->retired = m->current;
        } else
            m->freeSlots.push_back(m->current);
    }
    m->current = picked;
    return true;
}

void VideoDecoder::drain()
{
    std::lock_guard<std::mutex> locker(m->lock);
    if (!m->decoder || !m->setUp)
        return;
    m->decoder->flush();
    m->takeOutputs();
    // Nothing decodes after a flush until the next setup, which the next keyframe makes.
    m->flushed = true;
}

void VideoDecoder::reset()
{
    std::lock_guard<std::mutex> locker(m->lock);
    if (!m->decoder || !m->setUp)
        return;
    m->decoder->flush();
    m->takeOutputs();
    m->dropPictures(true);
    m->flushed = true;
}

void VideoDecoder::close()
{
    m->close();
}

Present::VideoSource& VideoDecoder::source()
{
    return *m;
}

int VideoDecoder::waiting() const
{
    std::lock_guard<std::mutex> locker(m->lock);
    return static_cast<int>(m->readyPictures.size());
}

unsigned VideoDecoder::shown() const
{
    return m->shown.load();
}

bool VideoDecoder::hardware() const
{
    std::lock_guard<std::mutex> locker(m->lock);
    return m->decoder && !m->decoder->software();
}

const std::string& VideoDecoder::error() const
{
    return m->error;
}

} // namespace Biscotti::Media
