// The demuxer in FfmpegDemuxer.h, over libavformat's mov demuxer and AVIOContexts of its own.

#include "FfmpegDemuxer.h"

extern "C" {
#include <libavcodec/packet.h>
#include <libavformat/avformat.h>
#include <libavutil/error.h>
#include <libavutil/mem.h>
}

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <utility>

namespace Media {

namespace {

// A track's id: the container's own (mov's track id, a transport stream's PID), or the stream's
// place counted from 1 when the demuxer leaves ids at 0, as Matroska's does.
uint32_t trackIdOf(const AVStream* stream)
{
    return stream->id ? static_cast<uint32_t>(stream->id) : stream->index + 1;
}

constexpr int kIoBufferSize = 32768;

constexpr uint32_t kSampleRates[] = { 96000, 88200, 64000, 48000, 44100, 32000, 24000, 22050, 16000, 12000, 11025, 8000, 7350 };

uint32_t be32(const uint8_t* at)
{
    return static_cast<uint32_t>(at[0]) << 24 | static_cast<uint32_t>(at[1]) << 16 | static_cast<uint32_t>(at[2]) << 8 | at[3];
}

uint16_t be16(const uint8_t* at)
{
    return static_cast<uint16_t>(at[0] << 8 | at[1]);
}

// Each NAL unit in Annex B bytes, as its type and its bytes after the start code.
template<typename Visit>
void eachNal(const uint8_t* data, size_t size, Visit visit)
{
    size_t start = 0;
    bool open = false;
    for (size_t at = 0; at + 3 <= size; ++at) {
        if (data[at] || data[at + 1] || data[at + 2] != 1)
            continue;
        if (open) {
            size_t end = at;
            while (end > start && !data[end - 1])
                --end;
            visit(data[start] & 0x1f, data + start, end - start);
        }
        start = at + 3;
        open = start < size;
        at += 2;
    }
    if (open)
        visit(data[start] & 0x1f, data + start, size - start);
}

bool startsWithStartCode(const uint8_t* data, size_t size)
{
    return (size >= 3 && !data[0] && !data[1] && data[2] == 1) || (size >= 4 && !data[0] && !data[1] && !data[2] && data[3] == 1);
}

// Where the top-level moov in bytes ends, or 0 when there isn't one.
size_t initEnd(const std::vector<uint8_t>& bytes)
{
    size_t at = 0;
    while (bytes.size() - at >= 8) {
        uint64_t size = be32(&bytes[at]);
        uint32_t header = 8;
        if (size == 1) {
            if (bytes.size() - at < 16)
                return 0;
            size = static_cast<uint64_t>(be32(&bytes[at + 8])) << 32 | be32(&bytes[at + 12]);
            header = 16;
        } else if (!size)
            size = bytes.size() - at;
        if (size < header || size > bytes.size() - at)
            return 0;
        at += size;
        if (!memcmp(&bytes[at - size + 4], "moov", 4))
            return at;
    }
    return 0;
}

// Seeks the way avio asks: AVSEEK_SIZE for the size, or whence as lseek's.
int64_t seekIn(int64_t& position, int64_t size, int64_t offset, int whence)
{
    if (whence & AVSEEK_SIZE)
        return size >= 0 ? size : AVERROR(ENOSYS);
    whence &= ~AVSEEK_FORCE;
    int64_t target;
    if (whence == SEEK_SET)
        target = offset;
    else if (whence == SEEK_CUR)
        target = position + offset;
    else if (whence == SEEK_END && size >= 0)
        target = size + offset;
    else
        return AVERROR(EINVAL);
    if (target < 0)
        return AVERROR(EINVAL);
    position = target;
    return position;
}

} // namespace

FfmpegDemuxer::FfmpegDemuxer(SampleHandler onSample)
    : m_onSample(std::move(onSample))
{
}

FfmpegDemuxer::FfmpegDemuxer(SampleHandler onSample, ReadAt readAt, int64_t fileSize, const char* format)
    : m_onSample(std::move(onSample))
    , m_readAt(std::move(readAt))
    , m_fileSize(fileSize)
    , m_formatName(format)
{
}

FfmpegDemuxer::~FfmpegDemuxer()
{
    close();
}

const Track* FfmpegDemuxer::track(uint32_t id) const
{
    for (auto& track : m_tracks) {
        if (track.id == id)
            return &track;
    }
    return nullptr;
}

bool FfmpegDemuxer::fail(std::string message)
{
    if (m_error.empty())
        m_error = std::move(message);
    return false;
}

bool FfmpegDemuxer::failWith(const char* what, int code)
{
    char text[AV_ERROR_MAX_STRING_SIZE];
    av_strerror(code, text, sizeof(text));
    return fail(std::string(what) + ": " + text);
}

int FfmpegDemuxer::readSegment(void* opaque, uint8_t* buffer, int size)
{
    auto* demuxer = static_cast<FfmpegDemuxer*>(opaque);
    int64_t initSize = demuxer->m_init.size();
    int64_t total = initSize + static_cast<int64_t>(demuxer->m_segment.size());
    int64_t& position = demuxer->m_position;
    if (position >= total)
        return AVERROR_EOF;
    int copied = 0;
    while (copied < size && position < total) {
        bool inInit = position < initSize;
        const uint8_t* from = inInit ? demuxer->m_init.data() + position : demuxer->m_segment.data() + (position - initSize);
        int64_t left = inInit ? initSize - position : total - position;
        int count = static_cast<int>(std::min<int64_t>(left, size - copied));
        memcpy(buffer + copied, from, count);
        copied += count;
        position += count;
    }
    return copied;
}

int64_t FfmpegDemuxer::seekSegment(void* opaque, int64_t offset, int whence)
{
    auto* demuxer = static_cast<FfmpegDemuxer*>(opaque);
    int64_t total = demuxer->m_init.size() + demuxer->m_segment.size();
    return seekIn(demuxer->m_position, total, offset, whence);
}

int FfmpegDemuxer::readFile(void* opaque, uint8_t* buffer, int size)
{
    auto* demuxer = static_cast<FfmpegDemuxer*>(opaque);
    int64_t read = demuxer->m_readAt(demuxer->m_position, buffer, size);
    if (read < 0)
        return AVERROR(EIO);
    if (!read)
        return AVERROR_EOF;
    demuxer->m_position += read;
    return static_cast<int>(read);
}

int64_t FfmpegDemuxer::seekFile(void* opaque, int64_t offset, int whence)
{
    auto* demuxer = static_cast<FfmpegDemuxer*>(opaque);
    return seekIn(demuxer->m_position, demuxer->m_fileSize, offset, whence);
}

bool FfmpegDemuxer::openInput(int (*read)(void*, uint8_t*, int), int64_t (*seek)(void*, int64_t, int))
{
    close();
    m_position = 0;
    auto* buffer = static_cast<uint8_t*>(av_malloc(kIoBufferSize));
    m_io = buffer ? avio_alloc_context(buffer, kIoBufferSize, 0, this, read, nullptr, seek) : nullptr;
    m_format = m_io ? avformat_alloc_context() : nullptr;
    m_packet = m_format ? av_packet_alloc() : nullptr;
    if (!m_packet) {
        if (!m_io)
            av_free(buffer);
        close();
        return fail("out of memory opening the demuxer");
    }
    m_format->pb = m_io;
    m_format->flags |= AVFMT_FLAG_CUSTOM_IO;
    // Segments are always mov, so avformat only probes a file opened without a format.
    const AVInputFormat* format = m_formatName ? av_find_input_format(m_formatName) : nullptr;
    if (m_formatName && !format) {
        close();
        return fail(std::string("this build has no ") + m_formatName + " demuxer");
    }
    int code = avformat_open_input(&m_format, nullptr, format, nullptr);
    if (code < 0) {
        close();
        return failWith("avformat can't read the header", code);
    }
    // A bare AAC or MP3 file has its rate and channels only in its frames' headers, and ADTS gets
    // no times until the parser knows the rate, so avformat reads a few frames first.
    if (!format && strncmp(m_format->iformat->name, "mov", 3)) {
        // H.264 in a transport stream or Matroska has no decoder or parser here, so avformat would
        // read its whole limit looking for the picture size. A second says what the streams are.
        if (!strcmp(m_format->iformat->name, "mpegts") || !strcmp(m_format->iformat->name, "matroska,webm"))
            m_format->max_analyze_duration = AV_TIME_BASE;
        code = avformat_find_stream_info(m_format, nullptr);
        if (code < 0) {
            close();
            return failWith("avformat can't read the first frames", code);
        }
    }
    return readTracks();
}

bool FfmpegDemuxer::hasFormat(const char* name)
{
    return av_find_input_format(name);
}

void FfmpegDemuxer::close()
{
    av_packet_free(&m_packet);
    avformat_close_input(&m_format);
    if (m_io) {
        av_freep(&m_io->buffer);
        avio_context_free(&m_io);
    }
}

double FfmpegDemuxer::duration() const
{
    if (!m_format || !strncmp(m_format->iformat->name, "mov", 3) || m_format->duration == AV_NOPTS_VALUE || m_format->duration <= 0)
        return 0;
    return static_cast<double>(m_format->duration) / AV_TIME_BASE;
}

bool FfmpegDemuxer::readTracks()
{
    m_tracks.clear();
    for (unsigned index = 0; index < m_format->nb_streams; ++index) {
        const AVStream* stream = m_format->streams[index];
        const AVCodecParameters* codec = stream->codecpar;
        Track track;
        track.id = trackIdOf(stream);
        // mov gives each stream its mdhd timescale as 1/timescale, and mp3 and aac a fixed 1/rate.
        if (stream->time_base.num != 1 || stream->time_base.den <= 0)
            return fail("a track's time base isn't one over its timescale");
        track.timescale = static_cast<uint32_t>(stream->time_base.den);
        const AVDictionaryEntry* language = av_dict_get(stream->metadata, "language", nullptr, 0);
        if (language && strcmp(language->value, "und"))
            track.language = language->value;
        track.isDefault = stream->disposition & AV_DISPOSITION_DEFAULT;
        const uint8_t* extra = codec->extradata;
        size_t extraSize = codec->extradata ? static_cast<size_t>(codec->extradata_size) : 0;
        if (codec->codec_id == AV_CODEC_ID_H264) {
            track.kind = TrackKind::Video;
            track.width = static_cast<uint32_t>(codec->width);
            track.height = static_cast<uint32_t>(codec->height);
            if (stream->avg_frame_rate.num > 0 && stream->avg_frame_rate.den > 0)
                track.frameRate = av_q2d(stream->avg_frame_rate);
            // A transport stream's H.264 is Annex B, with the SPS and PPS in the stream and no avcC.
            if (!extraSize || startsWithStartCode(extra, extraSize)) {
                track.nalLengthSize = 0;
                track.parameterSets.assign(extra, extra + extraSize);
                m_tracks.push_back(std::move(track));
                continue;
            }
            // extradata is the avcC: the SPSs, then a count of PPSs and the PPSs, each with a
            // 16-bit length.
            if (extraSize < 7 || extra[0] != 1)
                return fail("an H.264 track has no avcC");
            track.nalLengthSize = (extra[4] & 3) + 1;
            const uint8_t* at = extra + 5;
            const uint8_t* end = extra + extraSize;
            for (int list = 0; list < 2; ++list) {
                if (at >= end)
                    return fail("avcC ends in its parameter set lists");
                unsigned count = list ? *at : *at & 31;
                ++at;
                for (unsigned set = 0; set < count; ++set) {
                    if (end - at < 2 || static_cast<size_t>(end - at - 2) < be16(at))
                        return fail("a parameter set in avcC runs past it");
                    unsigned length = be16(at);
                    static const uint8_t kStartCode[] = { 0, 0, 0, 1 };
                    track.parameterSets.insert(track.parameterSets.end(), kStartCode, kStartCode + 4);
                    track.parameterSets.insert(track.parameterSets.end(), at + 2, at + 2 + length);
                    at += 2 + length;
                }
            }
        } else if (codec->codec_id == AV_CODEC_ID_MPEG2VIDEO) {
            // The sequence header is in the stream, so there's no config.
            track.kind = TrackKind::Video;
            track.videoCodec = VideoCodec::Mpeg2;
            track.width = static_cast<uint32_t>(codec->width);
            track.height = static_cast<uint32_t>(codec->height);
        } else if (codec->codec_id == AV_CODEC_ID_MP3 || codec->codec_id == AV_CODEC_ID_MP2 || codec->codec_id == AV_CODEC_ID_MP1) {
            // mp3float decodes Layers I and II too, which transport streams carry as types 0x03
            // and 0x04.
            track.kind = TrackKind::Audio;
            track.audioCodec = AudioCodec::Mp3;
            track.sampleRate = static_cast<uint32_t>(codec->sample_rate);
            track.channels = static_cast<uint32_t>(codec->ch_layout.nb_channels);
        } else if (codec->codec_id == AV_CODEC_ID_AC3 || codec->codec_id == AV_CODEC_ID_EAC3) {
            // Every sync frame carries its own config.
            track.kind = TrackKind::Audio;
            track.audioCodec = codec->codec_id == AV_CODEC_ID_AC3 ? AudioCodec::Ac3 : AudioCodec::Eac3;
            track.sampleRate = static_cast<uint32_t>(codec->sample_rate);
            track.channels = static_cast<uint32_t>(codec->ch_layout.nb_channels);
        } else if (audioFormatsOn()
            && (codec->codec_id == AV_CODEC_ID_OPUS || codec->codec_id == AV_CODEC_ID_FLAC || codec->codec_id == AV_CODEC_ID_VORBIS)) {
            // extradata is what each decoder opens with: OpusHead, FLAC's STREAMINFO, or Vorbis's
            // three headers laced together.
            track.kind = TrackKind::Audio;
            track.audioCodec = codec->codec_id == AV_CODEC_ID_OPUS ? AudioCodec::Opus
                : codec->codec_id == AV_CODEC_ID_FLAC ? AudioCodec::Flac : AudioCodec::Vorbis;
            track.audioConfig.assign(extra, extra + extraSize);
            track.sampleRate = static_cast<uint32_t>(codec->sample_rate);
            track.channels = static_cast<uint32_t>(codec->ch_layout.nb_channels);
        } else if (codec->codec_id == AV_CODEC_ID_AAC) {
            track.kind = TrackKind::Audio;
            track.sampleRate = static_cast<uint32_t>(codec->sample_rate);
            track.channels = static_cast<uint32_t>(codec->ch_layout.nb_channels);
            // ADTS carries its config in every frame's header instead.
            if (!extraSize) {
                m_tracks.push_back(std::move(track));
                continue;
            }
            // extradata is the AudioSpecificConfig, which wins over the sample entry.
            track.audioConfig.assign(extra, extra + extraSize);
            uint64_t bits = 0;
            for (size_t byte = 0; byte < 8; ++byte)
                bits = bits << 8 | (byte < extraSize ? extra[byte] : 0);
            unsigned used = 0;
            auto read = [&](unsigned count) {
                used += count;
                return static_cast<uint32_t>(bits >> (64 - used) & ((1u << count) - 1));
            };
            track.audioObjectType = read(5);
            if (track.audioObjectType == 31)
                track.audioObjectType = 32 + read(6);
            uint32_t rateIndex = read(4);
            uint32_t rate = rateIndex == 15 ? read(24) : (rateIndex < std::size(kSampleRates) ? kSampleRates[rateIndex] : 0);
            uint32_t channels = read(4);
            if (used > extraSize * 8)
                return fail("the AudioSpecificConfig is cut short");
            if (rate)
                track.sampleRate = rate;
            if (channels)
                track.channels = channels;
        }
        if (track.kind == TrackKind::Other && (codec->codec_type == AVMEDIA_TYPE_AUDIO || codec->codec_type == AVMEDIA_TYPE_VIDEO))
            m_notes.push_back("stream " + std::to_string(stream->id) + ": " + avcodec_get_name(codec->codec_id) + " isn't played");
        m_tracks.push_back(std::move(track));
    }
    return !m_tracks.empty() || fail("the file has no tracks");
}

bool FfmpegDemuxer::readSample(Sample& sample)
{
    const AVStream* stream = nullptr;
    while (!stream) {
        int code = av_read_frame(m_format, m_packet);
        if (code == AVERROR_EOF)
            return false;
        if (code < 0)
            return failWith("avformat can't read a sample", code);
        stream = m_format->streams[m_packet->stream_index];
        if (stream->discard == AVDISCARD_ALL) {
            av_packet_unref(m_packet);
            stream = nullptr;
        }
    }
    int64_t at = m_packet->pos;
    // avformat hands out what a failed read got, flagged corrupt.
    if (m_packet->flags & AV_PKT_FLAG_CORRUPT) {
        int size = m_packet->size;
        av_packet_unref(m_packet);
        return fail("the read of the sample at byte " + std::to_string(at) + " stopped after " + std::to_string(size) + " bytes");
    }
    sample.trackId = trackIdOf(stream);
    sample.decodeTime = m_packet->dts;
    sample.presentationTime = m_packet->pts != AV_NOPTS_VALUE ? m_packet->pts : m_packet->dts;
    sample.duration = static_cast<uint32_t>(m_packet->duration);
    sample.keyframe = m_packet->flags & AV_PKT_FLAG_KEY;
    sample.data.assign(m_packet->data, m_packet->data + m_packet->size);
    // Priming and padding, as two little-endian counts.
    size_t skipSize = 0;
    const uint8_t* skip = av_packet_get_side_data(m_packet, AV_PKT_DATA_SKIP_SAMPLES, &skipSize);
    auto le32 = [](const uint8_t* at) { return uint32_t(at[0]) | uint32_t(at[1]) << 8 | uint32_t(at[2]) << 16 | uint32_t(at[3]) << 24; };
    sample.skipStart = skip && skipSize >= 8 ? le32(skip) : 0;
    sample.skipEnd = skip && skipSize >= 8 ? le32(skip + 4) : 0;
    av_packet_unref(m_packet);
    auto track = std::find_if(m_tracks.begin(), m_tracks.end(), [&](const Track& candidate) { return candidate.id == sample.trackId; });
    if (track == m_tracks.end() || track->kind != TrackKind::Video || track->videoCodec != VideoCodec::H264)
        return true;
    if (!track->nalLengthSize) {
        takeAnnexB(*track, sample);
        return true;
    }
    return toAnnexB(*track, sample, at);
}

void FfmpegDemuxer::takeAnnexB(Track& track, Sample& sample)
{
    static const uint8_t kStartCode[] = { 0, 0, 0, 1 };
    bool idr = false;
    std::vector<uint8_t> sets;
    eachNal(sample.data.data(), sample.data.size(), [&](uint8_t type, const uint8_t* unit, size_t length) {
        idr |= type == 5;
        if (type == 7 || type == 8) {
            sets.insert(sets.end(), kStartCode, kStartCode + 4);
            sets.insert(sets.end(), unit, unit + length);
        }
    });
    sample.keyframe = sample.keyframe || idr;
    // The first SPS and PPS in the stream stand in for an avcC.
    if (track.parameterSets.empty())
        track.parameterSets = std::move(sets);
    // The same as toAnnexB: a keyframe without its own SPS and PPS gets the stream's.
    else if (sample.keyframe && sets.empty())
        sample.data.insert(sample.data.begin(), track.parameterSets.begin(), track.parameterSets.end());
}

// The same conversion Fmp4Demuxer makes, so both hand the decoder the same bytes.
bool FfmpegDemuxer::toAnnexB(const Track& track, Sample& sample, int64_t sampleAt)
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
        if (length > data.size() - at - lengthSize) {
            char message[200];
            snprintf(message, sizeof(message),
                "a NAL unit runs past the end of its sample: %u bytes at %u in the %u byte sample at byte %lld, reading at %lld",
                static_cast<unsigned>(length), static_cast<unsigned>(at), static_cast<unsigned>(data.size()),
                static_cast<long long>(sampleAt), static_cast<long long>(m_position));
            return fail(message);
        }
        uint8_t nalType = length ? data[at + lengthSize] & 0x1f : 0;
        hasParameterSets |= nalType == 7 || nalType == 8;
        if (lengthSize == 4)
            memcpy(&data[at], kStartCode, 4);
        else {
            rebuilt.insert(rebuilt.end(), kStartCode, kStartCode + 4);
            rebuilt.insert(rebuilt.end(), data.begin() + at + lengthSize, data.begin() + at + lengthSize + length);
        }
        at += lengthSize + length;
    }
    if (lengthSize != 4)
        data.swap(rebuilt);
    if (sample.keyframe && !hasParameterSets)
        data.insert(data.begin(), track.parameterSets.begin(), track.parameterSets.end());
    return true;
}

bool FfmpegDemuxer::append(const uint8_t* data, size_t size)
{
    if (!m_error.empty())
        return false;
    m_segment.insert(m_segment.end(), data, data + size);
    return true;
}

void FfmpegDemuxer::flush()
{
    if (!m_error.empty() || m_segment.empty())
        return;
    if (size_t end = initEnd(m_segment)) {
        m_init.assign(m_segment.begin(), m_segment.begin() + end);
        m_segment.erase(m_segment.begin(), m_segment.begin() + end);
    }
    if (m_init.empty()) {
        m_segment.clear();
        fail("a segment came before any init");
        return;
    }
    if (openInput(readSegment, seekSegment)) {
        Sample sample;
        while (readSample(sample))
            m_onSample(std::move(sample));
    }
    close();
    m_segment.clear();
}

bool FfmpegDemuxer::open()
{
    if (!m_readAt)
        return fail("this demuxer takes segments, not a file");
    return openInput(readFile, seekFile);
}

void FfmpegDemuxer::forgetError()
{
    m_error.clear();
    // avio keeps the failed read's error and end until something clears them.
    if (m_io) {
        m_io->error = 0;
        m_io->eof_reached = 0;
    }
}

void FfmpegDemuxer::skipVideo()
{
    if (!m_format)
        return;
    for (unsigned index = 0; index < m_format->nb_streams; ++index) {
        if (m_format->streams[index]->codecpar->codec_type == AVMEDIA_TYPE_VIDEO)
            m_format->streams[index]->discard = AVDISCARD_ALL;
    }
}

void FfmpegDemuxer::keepAudio(uint32_t trackId)
{
    if (!m_format)
        return;
    for (unsigned index = 0; index < m_format->nb_streams; ++index) {
        AVStream* stream = m_format->streams[index];
        if (stream->codecpar->codec_type == AVMEDIA_TYPE_AUDIO)
            stream->discard = trackIdOf(stream) == trackId ? AVDISCARD_DEFAULT : AVDISCARD_ALL;
    }
}

bool FfmpegDemuxer::next()
{
    if (!m_format || !m_error.empty())
        return false;
    Sample sample;
    if (!readSample(sample))
        return false;
    m_onSample(std::move(sample));
    return true;
}

bool FfmpegDemuxer::seek(uint32_t trackId, int64_t time)
{
    if (!m_format || !m_error.empty())
        return false;
    for (unsigned index = 0; index < m_format->nb_streams; ++index) {
        if (trackIdOf(m_format->streams[index]) != trackId)
            continue;
        int code = av_seek_frame(m_format, static_cast<int>(index), time, AVSEEK_FLAG_BACKWARD);
        return code >= 0 || failWith("avformat can't seek", code);
    }
    return fail("seek names a track the file doesn't have");
}

} // namespace Media
