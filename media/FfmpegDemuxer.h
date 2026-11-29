// A Media::Demuxer over FFmpeg's mov demuxer, for fragmented and progressive MP4, with the same
// samples Fmp4Demuxer gives. It doesn't take HLS's MPEG-TS; TsDemuxer does. avformat only pulls, so an
// HLS segment goes in whole through append() and flush() reads it, and a file goes in through a
// ReadAt that can sit on Range requests. A file can also go to whichever of the build's demuxers
// recognizes it, which is how MP3, ADTS AAC, raw AC-3 and E-AC-3 and MPEG-2 program and transport
// streams come in. The console's FFmpeg is built without threads, so every call has to come from
// one thread.

#pragma once

#include "Demuxer.h"

struct AVFormatContext;
struct AVIOContext;
struct AVPacket;

namespace Media {

class FfmpegDemuxer final : public Demuxer {
public:
    // Copies up to size bytes of the file from offset into buffer. Returns how many, 0 past the
    // end, or -1 when the read failed.
    using ReadAt = std::function<int64_t(int64_t offset, uint8_t* buffer, size_t size)>;

    // For HLS segments, through append() and flush().
    explicit FfmpegDemuxer(SampleHandler);
    // For a file of fileSize bytes, or -1 when that isn't known, through open() and next(). format
    // is avformat's name for the demuxer, or null to let avformat pick one from the first bytes.
    FfmpegDemuxer(SampleHandler, ReadAt, int64_t fileSize, const char* format = "mov");
    ~FfmpegDemuxer() override;

    // Whether the app's FFmpeg set registers the demuxer avformat calls name.
    static bool hasFormat(const char* name);

    FfmpegDemuxer(const FfmpegDemuxer&) = delete;
    FfmpegDemuxer& operator=(const FfmpegDemuxer&) = delete;

    // Holds the bytes until flush(), which reads them as one file. A moov in them makes them the
    // init, and it stays in front of the segments after it until another moov comes.
    bool append(const uint8_t* data, size_t size) override;
    void flush() override;

    bool open();
    // Hands out the file's next sample. Returns false at the end, and error() is empty there.
    bool next();
    // Goes back or ahead to the keyframe at or before time, in the track's timescale.
    bool seek(uint32_t trackId, int64_t time);
    // Drops an error left by a read the ReadAt gave up on partway, which says nothing about the
    // file, so the next seek reads again. Only a seek may come next.
    void forgetError();
    // From here on the video tracks' samples stay unread: avformat steps over them and next() never
    // hands one out.
    void skipVideo();
    // From here on only trackId's audio gets read, and every other audio track is stepped over the
    // way skipVideo() steps over video.
    void keepAudio(uint32_t trackId);
    // A bare sound file's length in seconds, from its header or estimated from its bitrate, or 0
    // when avformat doesn't know it or the file is an MP4, whose length is in its moov.
    double duration() const;

    const std::vector<Track>& tracks() const override { return m_tracks; }
    const Track* track(uint32_t id) const override;
    const std::string& error() const override { return m_error; }
    std::vector<std::string> takeNotes() override
    {
        std::vector<std::string> notes;
        notes.swap(m_notes);
        return notes;
    }

private:
    static int readSegment(void* opaque, uint8_t* buffer, int size);
    static int64_t seekSegment(void* opaque, int64_t offset, int whence);
    static int readFile(void* opaque, uint8_t* buffer, int size);
    static int64_t seekFile(void* opaque, int64_t offset, int whence);

    bool openInput(int (*read)(void*, uint8_t*, int), int64_t (*seek)(void*, int64_t, int));
    void close();
    bool readTracks();
    // Reads the next packet into a sample. Returns false at the end or on an error.
    bool readSample(Sample&);
    // at is where the sample starts in the file.
    bool toAnnexB(const Track&, Sample&, int64_t at);
    // A sample that's Annex B already, from a transport stream: a keyframe when it has an IDR
    // slice, whatever the container flagged, and the track's size from its SPS when that's unknown.
    void takeAnnexB(Track&, Sample&);
    bool fail(std::string message);
    bool failWith(const char* what, int code);

    SampleHandler m_onSample;
    ReadAt m_readAt;
    int64_t m_fileSize { -1 };
    const char* m_formatName { "mov" };
    // Where avformat reads next, in the file or in the init and segment together.
    int64_t m_position { 0 };

    std::vector<uint8_t> m_init;
    std::vector<uint8_t> m_segment;

    AVFormatContext* m_format { nullptr };
    AVIOContext* m_io { nullptr };
    AVPacket* m_packet { nullptr };
    std::vector<Track> m_tracks;
    std::string m_error;
    std::vector<std::string> m_notes;
};

} // namespace Media
