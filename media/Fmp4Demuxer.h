// Reads fragmented MP4, the way HLS and DASH serve it, and hands back each track's samples with
// their times: H.264 in Annex B form with the stream's SPS and PPS in front of every keyframe,
// ready for the Wii U's decoder, AAC as raw frames alongside the AudioSpecificConfig a decoder
// needs, and AC-3 and E-AC-3 as the sync frames each sample holds. Bytes can come in any size of chunk; a box is read once all of it is there.
// Nothing here knows where the bytes came from.

#pragma once

#include "Demuxer.h"

#include <map>

namespace Media {

class Fmp4Demuxer final : public Demuxer {
public:
    explicit Fmp4Demuxer(SampleHandler);

    bool append(const uint8_t* data, size_t size) override;

    // Every track from the last moov.
    const std::vector<Track>& tracks() const override { return m_tracks; }
    const Track* track(uint32_t id) const override;
    bool hasInit() const { return m_hasInit; }
    // Called after each moov is read, ahead of the samples that follow it.
    void setInitHandler(std::function<void()> onInit) { m_onInit = std::move(onInit); }
    // Drops a box it has only part of and the runs still waiting for their mdat, so the next bytes
    // start a box. The tracks stay.
    void reset();

    const std::string& error() const override { return m_error; }

private:
    struct Run {
        uint32_t trackId;
        uint64_t dataStart;
        std::vector<Sample> samples;
        std::vector<uint32_t> sizes;
    };

    bool readBox(const uint8_t* box, uint64_t size, uint32_t headerSize, uint32_t type, uint64_t offset);
    bool readMoov(const uint8_t* data, uint64_t size);
    bool readTrak(const uint8_t* data, uint64_t size);
    bool readStsd(const uint8_t* data, uint64_t size, Track&);
    bool readMoof(const uint8_t* data, uint64_t size, uint64_t offset);
    bool readTraf(const uint8_t* data, uint64_t size, uint64_t moofOffset);
    bool readMdat(const uint8_t* payload, uint64_t size, uint64_t payloadOffset);
    bool toAnnexB(const Track&, Sample&);
    bool fail(std::string message);

    SampleHandler m_onSample;
    std::function<void()> m_onInit;
    std::vector<Track> m_tracks;
    bool m_hasInit { false };
    // The first sample entry of the stsd read last, for the trak's handler check.
    uint32_t m_sampleEntry { 0 };
    std::vector<Run> m_runs;
    // Where each track's next sample starts, for a traf with no tfdt.
    std::map<uint32_t, int64_t> m_nextDecodeTime;
    std::vector<uint8_t> m_pending;
    uint64_t m_streamOffset { 0 };
    std::string m_error;
};

} // namespace Media
