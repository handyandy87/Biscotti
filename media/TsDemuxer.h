// Reads MPEG-TS the way HLS serves it, which is how Twitch sends most live channels: H.264 in PES
// packets, already Annex B with its SPS and PPS in the stream, and AAC in ADTS frames. Broadcast and
// IPTV streams carry AC-3 (stream type 0x81) and E-AC-3 (0x87) too, or either as 0x06 with a
// descriptor naming it, and MPEG audio (0x03 and 0x04), mostly Layer II, which goes out as Mp3
// since FFmpeg's mp3float decoder takes all three layers. Samples come out like Fmp4Demuxer's, with times in 90 kHz carried on across
// the 33-bit wrap. The video track's size comes from its SPS, the AAC track's AudioSpecificConfig is
// built from the first ADTS header, and an AC-3 track's rate and channels come from its first sync
// frame. Each track is its PID.
//
// An AC-3 sample is one sync frame. An E-AC-3 sample is an independent frame with the dependent and
// extra substream frames that follow it, which FFmpeg's decoder wants in one packet, so the last one
// in a PES packet waits for the next to say whether more follow.
//
// A video sample is one access unit. Twitch's muxer doesn't always end a PES packet where its
// picture ends: the next packet can start with the picture's last bytes, then its own access unit
// delimiter. So once a stream has shown delimiters, a sample starts at one, and whatever comes in
// front of it finishes the sample before.
//
// MPEG-2 video (stream type 0x02) is one picture to a PES packet, as broadcast and DVD muxers write
// it, and a packet with no time continues the picture before it. Its size comes from the sequence
// header, and a picture that starts a GOP without one gets the last one in front of it.
//
// A video sample waits for the next one, which gives it its duration, and a PES packet waits for
// the next to start; flush() lets both go at the end of a segment.
//
// PackedAudio reads HLS packed audio instead: segments of bare ADTS, MPEG audio, AC-3 or E-AC-3
// frames behind an ID3 tag whose PRIV frame com.apple.streaming.transportStreamTimestamp gives the
// first frame's time on the same 90 kHz clock as TS. That's one audio track, id 1, its codec from
// the first frame's sync word. A segment with no time follows on from the one before it.

#pragma once

#include "Demuxer.h"

#include <cstdint>

namespace Media {

class TsDemuxer final : public Demuxer {
public:
    enum class Input {
        TransportStream,
        PackedAudio,
    };

    explicit TsDemuxer(SampleHandler, Input = Input::TransportStream);

    bool append(const uint8_t* data, size_t size) override;
    void flush() override;

    const std::vector<Track>& tracks() const override { return m_tracks; }
    const Track* track(uint32_t id) const override;
    const std::string& error() const override { return m_error; }
    std::vector<std::string> takeNotes() override;

    // Whether bytes look like the start of a transport stream.
    static bool sniff(const uint8_t* data, size_t size);
    // Whether bytes look like the start of a packed audio segment: an ID3 tag, or an audio frame's
    // sync word with a second frame right behind it. Never with PLAYER_PACKED_AUDIO=0.
    static bool sniffPacked(const uint8_t* data, size_t size);

private:
    struct Stream {
        uint16_t pid { 0 };
        TrackKind kind { TrackKind::Other };
        AudioCodec codec { AudioCodec::Aac };
        VideoCodec videoCodec { VideoCodec::H264 };
        std::vector<uint8_t> pes;
        // Audio bytes left over from the last PES packet, and when the frame they start begins.
        std::vector<uint8_t> audio;
        int64_t audioTime { 0 };
        // What audioTime leaves out of the AAC frames' exact lengths, in 1/rate of a tick.
        uint64_t audioRest { 0 };
        // Where in audio the newest PES packet's bytes start, and its PTS, which the first sync
        // frame starting there takes. SIZE_MAX once that frame has been found.
        size_t mark { SIZE_MAX };
        int64_t markTime { 0 };
        // Whether the video has shown access unit delimiters, after which a sample starts at one.
        bool delimited { false };
        bool haveVideo { false };
        Sample video;
        // MPEG-2: the held picture's temporal reference, the last one in its GOP with a time and that
        // time, and the frame period the sequence header says, for pictures that come with no time.
        int lastReference { -1 };
        int timedReference { -1 };
        int64_t timedPts { 0 };
        uint32_t framePeriod { 0 };
    };

    bool packet(const uint8_t* packet);
    void table(uint16_t pid, const uint8_t* payload, size_t size);
    void finishPes(Stream&);
    void videoPes(Stream&, int64_t pts, int64_t dts, const uint8_t* data, size_t size);
    void mpeg2Pes(Stream&, int64_t pts, int64_t dts, const uint8_t* data, size_t size);
    void audioPes(Stream&, int64_t pts, const uint8_t* data, size_t size);
    void syncPes(Stream&, int64_t pts, const uint8_t* data, size_t size);
    void syncFrames(Stream&, bool last);
    bool packed(const uint8_t* data, size_t size, bool last);
    Track* trackFor(uint16_t pid);
    int64_t unwrap(int64_t);
    bool fail(std::string message);

    SampleHandler m_onSample;
    Input m_input;
    std::vector<Track> m_tracks;
    std::vector<Stream> m_streams;
    uint16_t m_pmtPid { 0xffff };
    std::vector<uint8_t> m_carry;
    int64_t m_lastTime { -1 };
    int64_t m_wraps { 0 };
    std::string m_error;
    // Stream types left out so far, by PID, and what the caller hasn't logged yet.
    std::vector<uint16_t> m_skipped;
    std::vector<std::string> m_notes;
    // Packed audio: the segment's first bytes, held until its ID3 tags are whole, whether a segment
    // has started, and whether its time has been noted.
    std::vector<uint8_t> m_head;
    bool m_inSegment { false };
    bool m_notedTime { false };
    bool m_notedUntimed { false };
};

} // namespace Media
