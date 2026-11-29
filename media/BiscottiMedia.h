// Biscotti::Media: a media file's tracks and samples, audio decoded to PCM, and video
// decoded into pictures the screen draws, for a native app with no WebKit.
//
// A File reads a path or a URL through a Fetcher: MP4 (fragmented or not) and MPEG-TS, and Ogg and
// raw FLAC in a set that has them, with the demuxers the app's FFmpeg set has. Video comes out as
// H.264 or MPEG-2 units, audio as AAC, MP3, AC-3 or E-AC-3 frames, and Opus, FLAC or Vorbis with
// PLAYER_AUDIO_FORMATS=1 in env.txt, whichever of those the set decodes. An AudioDecoder turns audio samples
// into 16-bit PCM, folded to stereo. A VideoDecoder turns video samples into pictures through the
// console's H.264 decoder, or MPEG-2 in software when the set has it, and hands the one due now to
// the screen as its VideoSource.
//
// No FFmpeg type or header is part of this. Each object is used from one thread at a time, except
// where a call says otherwise.
//
// Provisional.
#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace Media {
class Fetcher;
}

namespace Present {
class VideoSource;
}

namespace Biscotti::Media {

enum class Kind {
    Video,
    Audio,
};

enum class Codec {
    H264,
    Mpeg2,
    Aac,
    Mp3,
    Ac3,
    Eac3,
    Opus,
    Flac,
    Vorbis,
};

// "h264", "mpeg2", "aac", "mp3", "ac3", "eac3", "opus", "flac" or "vorbis".
const char* codecName(Codec);

struct Track {
    // Its place in tracks(), which Sample::track names.
    int index { 0 };
    Kind kind { Kind::Audio };
    Codec codec { Codec::Aac };
    // The file's length in seconds, the same for every track, 0 when the header doesn't say.
    double duration { 0 };
    // Video: the picture size and frame rate from the headers, 0 when they don't say. MPEG-2's
    // size comes with its first keyframe sample.
    uint32_t width { 0 };
    uint32_t height { 0 };
    double frameRate { 0 };
    // Audio.
    uint32_t sampleRate { 0 };
    uint32_t channels { 0 };
    // A BCP 47 tag, empty when the file gives none.
    std::string language;
    bool isDefault { false };
    // The audio track whose samples read() hands out. Only one plays at a time.
    bool chosen { false };
};

struct Sample {
    int track { 0 };
    Kind kind { Kind::Audio };
    Codec codec { Codec::Aac };
    // Seconds on the file's timeline: a picture's presentation time, an audio frame's decode time.
    double time { 0 };
    double duration { 0 };
    bool keyframe { false };
    // A video keyframe's picture size, 0 when it carries none.
    uint32_t width { 0 };
    uint32_t height { 0 };
    // Audio: the first frame of a run a decoder has to be opened for, with the codec's config
    // (AAC's AudioSpecificConfig, empty for codecs whose frames carry their own).
    bool opensDecoder { false };
    std::vector<uint8_t> config;
    uint32_t sampleRate { 0 };
    uint32_t channels { 0 };
    // Audio: encoder priming and padding, in samples, that decode drops from this frame's front and end.
    uint32_t skipStart { 0 };
    uint32_t skipEnd { 0 };
    // Video is Annex B with the parameter sets in front of each keyframe.
    std::vector<uint8_t> data;
};

struct OpenOptions {
    // Skips every video track unread.
    bool audioOnly { false };
    // The audio track picked when the file marks none as the default, as a BCP 47 tag.
    std::string audioLanguage;
};

class File {
public:
    File();
    ~File();
    File(const File&) = delete;
    File& operator=(const File&) = delete;

    // Reads the header and the first samples. False when it doesn't open, and error() says why.
    bool open(const std::string& path, const OpenOptions& = { });
    // The same through fetcher's ranges of url. The fetcher has to outlive the File.
    bool open(::Media::Fetcher& fetcher, const std::string& url, const OpenOptions& = { });

    const std::vector<Track>& tracks() const { return m_tracks; }
    double duration() const;
    // When the first sample plays, in seconds on the file's timeline.
    double start() const;

    // The next sample in file order. False at the end, with error() empty, or when it fails.
    bool read(Sample&);
    // To the keyframe at or before seconds, of the video or else the audio.
    bool seek(double seconds);
    // Plays the audio track with this index from the next seek on.
    bool chooseAudio(int index);
    // From any thread: ends a read that's waiting on the network. Only seek() may come after it.
    void stop();

    // For the log: "video h264 1280x720 30 fps, audio aac 48000 Hz 2 ch" and the like.
    std::string describe() const;
    const std::string& error() const { return m_error; }

private:
    struct Impl;
    bool finishOpen(bool opened);
    std::unique_ptr<Impl> m;
    std::vector<Track> m_tracks;
    std::string m_error;
};

// Interleaved 16-bit samples, channels of them a frame.
struct Pcm {
    uint32_t sampleRate { 0 };
    uint32_t channels { 0 };
    uint32_t frames { 0 };
    // Seconds on the file's timeline, from the sample it came out of.
    double time { 0 };
    std::vector<int16_t> samples;
};

class AudioDecoder {
public:
    AudioDecoder();
    ~AudioDecoder();
    AudioDecoder(const AudioDecoder&) = delete;
    AudioDecoder& operator=(const AudioDecoder&) = delete;

    // Decodes one audio sample and appends what it gives, often one Pcm, sometimes none. A sample
    // with opensDecoder set opens the decoder again for its codec. False when it doesn't decode;
    // the next sample can still be given.
    bool decode(const Sample&, std::vector<Pcm>&);
    // At the end of the file: appends what the decoder still holds. After a seek: readies it for
    // the next run of samples.
    bool flush(std::vector<Pcm>&);
    bool isOpen() const;
    const std::string& error() const { return m_error; }

private:
    struct Impl;
    std::unique_ptr<Impl> m;
    std::string m_error;
};

class VideoDecoder {
public:
    enum class Result {
        // The sample went in.
        Decoded,
        // Every picture slot is in use: call present() so shown pictures give theirs back, then
        // give the same sample again.
        Full,
        // The app doesn't have the foreground, or another player has the decoder. Decoding starts
        // again at the next keyframe once it's back.
        NotNow,
        // The sample didn't decode, or nothing decodes the codec. error() says why.
        Failed,
    };

    VideoDecoder();
    ~VideoDecoder();
    VideoDecoder(const VideoDecoder&) = delete;
    VideoDecoder& operator=(const VideoDecoder&) = delete;

    // A video sample in file order. Samples before the first keyframe, and before the next one
    // after a reset or a return to the foreground, are left out and count as Decoded.
    Result decode(const Sample&);
    // Shows the latest decoded picture whose time is at or before now, in seconds on the file's
    // timeline, and gives back the slots of the ones it passes over. True when the picture changed.
    bool present(double now);
    // At the end of the file: the pictures held back to reorder come out for present().
    void drain();
    // After a seek: drops every picture not yet shown. The one on screen stays.
    void reset();
    // Gives the decoder back, for another player or the next file. The next keyframe takes it again.
    void close();

    // What Present::Screen::setVideoSource() takes. From the screen's thread, it hands over the
    // picture present() picked. The screen has to stop asking before the decoder goes away.
    Present::VideoSource& source();
    // Decoded pictures waiting for present().
    int waiting() const;
    // Pictures that have gone to the screen since the decoder was made.
    unsigned shown() const;
    // Whether the pictures come from the console's decoder rather than the CPU.
    bool hardware() const;
    const std::string& error() const;

private:
    struct Impl;
    std::unique_ptr<Impl> m;
};

} // namespace Biscotti::Media
