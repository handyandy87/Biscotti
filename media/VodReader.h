// The demuxing side of FfmpegBackend: HLS segments, or a file read through Range requests, in, and
// each track's units out with their times in seconds. Fragmented MP4 and files go through
// FfmpegDemuxer and MPEG-TS through TsDemuxer. Video comes out as Annex B with the SPS and PPS in
// front of each keyframe and the keyframe's picture size, audio as AAC or MP3 frames with the codec
// and AAC's AudioSpecificConfig on the first one and on any after the config changes.
//
// Every call has to come from one thread at a time.

#pragma once

#include "ClipRung.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace Media {

class Demuxer;
class FfmpegDemuxer;
enum class AudioCodec;
enum class VideoCodec;
class RangeFetcher;
class RangeFile;
struct Sample;
struct Track;

class VodReader {
public:
    struct Unit {
        bool video { false };
        // In the stream's seconds: a picture's presentation time, an audio frame's decode time.
        double time { 0 };
        double duration { 0 };
        bool keyframe { false };
        // A picture later ones may be predicted from, nal_ref_idc not 0. One that isn't can be left
        // out of the decoder.
        bool reference { true };
        // A keyframe's picture size, from its SPS, or 0 when it carries none.
        uint32_t width { 0 };
        uint32_t height { 0 };
        // An H.264 keyframe's matrix_coefficients and video_full_range_flag from its SPS, -1 for
        // each it doesn't say.
        int8_t matrix { -1 };
        int8_t fullRange { -1 };
        // A video unit's codec, H.264 unless set, and its picture's type, 'I', 'P' or 'B' where the
        // demuxer read it from the picture header and 0 where it didn't, which H.264's units leave.
        VideoCodec videoCodec {};
        char pictureType { 0 };
        // An audio frame that starts a decoder: the track's first, or the first after its codec or
        // config changes. The codec, AAC unless set, and AAC's AudioSpecificConfig and what it says.
        // ADTS, MP3, AC-3 and E-AC-3 frames carry what they need in their headers and come with no
        // config.
        bool opensDecoder { false };
        AudioCodec codec {};
        std::vector<uint8_t> config;
        uint32_t sampleRate { 0 };
        uint32_t channels { 0 };
        // An audio frame's samples to drop from its front and its end, the container's priming
        // and padding.
        uint32_t skipStart { 0 };
        uint32_t skipEnd { 0 };
        std::vector<uint8_t> data;
    };
    using UnitHandler = std::function<void(Unit&&)>;
    // The codec and config each audio track last handed out, by track id.
    struct Config {
        uint32_t track { 0 };
        AudioCodec codec {};
        std::vector<uint8_t> bytes;
    };
    using Configs = std::vector<Config>;

    // A track's sample as a unit, in timescale's seconds, with the codec and config when either
    // differs from the ones in configs, which they then replace. False for a track that isn't video or audio.
    static bool makeUnit(const Track&, uint32_t timescale, Sample&&, Configs&, Unit&);

    // A request for the file that failed, for the page.
    struct Failure {
        int status { 0 };
        std::string body;
        std::string message;
    };

    // audioOnly leaves every video track out: its samples are skipped unread, it never shows up in
    // hasVideo(), and seeks go by the audio.
    explicit VodReader(UnitHandler, bool audioOnly = false);
    ~VodReader();

    VodReader(const VodReader&) = delete;
    VodReader& operator=(const VodReader&) = delete;

    // One HLS chunk, whole. An init starts the MP4 demuxer over, and a TS segment gets a demuxer
    // of its own when the last one wasn't TS or the times start over. Returns false when it doesn't
    // read, and error() says why.
    bool segment(const uint8_t* data, size_t size, bool init, bool discontinuity);
    // What the demuxer noted since the last call, for the log: a stream it leaves out, the first
    // packed audio segment's time.
    std::vector<std::string> takeNotes();

    // For a file's failed requests: the seconds buffered past the play head, which set how long a
    // request waits before its next try, and a note for each retry with its tries so far, the wait
    // and whether the network link was down and came back. Either can be empty.
    struct Retries {
        std::function<double()> ahead;
        std::function<void(int failed, double wait, double ahead, bool linkBack)> retrying;
    };

    // A file, over ranges of url. stop ends a request partway and has to outlive the reader. Reads
    // the header and the first units, which next() hands out first, to learn when the file starts.
    bool openFile(RangeFetcher&, const std::string& url, const std::atomic<bool>& stop, Retries = { });
    bool fileOpen() const { return m_fileOpen; }
    // The last read ended because stop was set, and the next seek reads again.
    bool readStopped() const;
    // The file's next unit. False at the end, with error() empty, or when it fails. A read that
    // stop cuts off leaves error() empty too, and only seek() may come after it.
    bool next();
    // To the keyframe at or before seconds, in the stream's time, of the video or else the audio.
    // It reads again after a read that stop cut off.
    bool seek(double seconds);
    // The file's length from its header, 0 when it doesn't say, and when its first unit plays.
    double duration() const { return m_duration; }
    double start() const { return m_start; }
    // The file's request that failed in the end, and the requests made so far.
    const Failure& failure() const;
    unsigned requests() const;
    // The file's server answered a range with the whole file, and whether it was short enough to
    // keep whole, so every read comes from that one answer.
    bool rangeIgnored() const;
    bool keptWhole() const;

    // Before openFile(): the language an audio track gets picked by when the file marks none as
    // the default, as a BCP 47 tag.
    void setAudioLanguage(std::string language) { m_audioLanguage = std::move(language); }
    // Which of a file's audio tracks plays: the one the container marks the default (the one in
    // language if it marks several), else the first in language, else the first. -1 with none.
    static int pickAudio(const std::vector<Track>& audio, const std::string& language);
    // The file's audio tracks in its order, and the index of the one that plays, -1 with none.
    // Only that one's units come out; the others are stepped over unread.
    const std::vector<Track>& audioTracks() const { return m_audio; }
    int audioChosen() const { return m_audioChosen; }
    // Plays the audio track at index instead, from the next seek on. False when there's no such track.
    bool chooseAudio(int index);
    // Takes the audio frames out of units a reader's callback queued, leaving the pictures where they
    // are, for the frames of a track that was just left. Returns how many went.
    static size_t dropAudio(std::deque<Unit>& units)
    {
        size_t before = units.size();
        for (auto it = units.begin(); it != units.end();) {
            if (it->video)
                ++it;
            else
                it = units.erase(it);
        }
        return before - units.size();
    }
    // The chosen audio track for the log: "track 1 of 2 (aac, eng, the default), the others left out".
    std::string audioChoice() const;
    // The file's average bytes a second from its length and size, 0 when either is unknown, and
    // what each Range request asks for now.
    double bytesPerSecond() const { return m_bytesPerSecond; }
    size_t rangeBytes() const;
    // The receive buffer the file's last new connection got, as the system reports it, 0 before one.
    int receiveBuffer() const;

    bool hasVideo() const;
    bool hasAudio() const;
    // The first H.264 track's size, frame rate and reorder depth from the headers. False with no video.
    bool videoRung(ClipRung&) const;
    // The video tracks as the demuxer read them, an H.264 track's size from its SPS where the
    // container leaves it out. Empty with audioOnly.
    std::vector<Track> videoTracks() const;
    // The tracks read, for the log: "audio aac 44100 Hz 2 ch" and the like, or "no streams".
    std::string streams() const;
    const std::string& error() const { return m_error; }

private:
    void take(Sample&&);
    bool fail(std::string message);

    UnitHandler m_onUnit;
    bool m_audioOnly { false };
    std::unique_ptr<Demuxer> m_demuxer;
    // Not null while the demuxer is the file's.
    FfmpegDemuxer* m_file { nullptr };
    std::unique_ptr<RangeFile> m_range;
    bool m_transportStream { false };
    bool m_packedAudio { false };
    bool m_fileOpen { false };
    Configs m_configs;
    // While the file opens, units go here, and next() hands them out before reading more.
    bool m_holding { false };
    std::vector<Unit> m_held;
    size_t m_heldNext { 0 };
    double m_duration { 0 };
    double m_start { 0 };
    std::string m_audioLanguage;
    std::vector<Track> m_audio;
    int m_audioChosen { -1 };
    double m_bytesPerSecond { 0 };
    std::string m_error;
};

} // namespace Media
