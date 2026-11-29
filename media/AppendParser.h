// A SourceBuffer's parse step: the fragmented MP4 a page appends, in pieces of any size, turns into
// each init segment's tracks and the samples after it, in stream order. Nothing here knows WebCore.
//
// Track ids come out unique across every parser in the process, since each of a page's
// SourceBuffers numbers its tracks from 1 and the one SampleSink they all feed tells tracks apart by
// id. A track keeps its id across init segments, which is what a quality switch looks like: the
// same track with a new setup.

#pragma once

#include "Fmp4Demuxer.h"

#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace Media {

class AppendParser {
public:
    class Client {
    public:
        virtual ~Client() = default;
        // The video and audio tracks of an init segment, the first or a later one.
        virtual void initSegment(const std::vector<std::shared_ptr<const Track>>&) = 0;
        // A sample and the setup it goes with, the same object for every sample until the next
        // init segment.
        virtual void sample(const std::shared_ptr<const Track>&, Sample&&) = 0;
    };

    explicit AppendParser(Client&);

    // False once the bytes have something it can't read, a media segment ahead of any init segment
    // included, and error() says what. It stays failed.
    bool append(const uint8_t* data, size_t size);
    // The page's abort(), or a parser reset: a box only partly read goes, the tracks stay.
    void reset() { m_demuxer.reset(); }
    const std::string& error() const { return m_demuxer.error(); }

private:
    void readInit();
    void take(Sample&&);

    Client& m_client;
    Fmp4Demuxer m_demuxer;
    // The file's track id, then the one handed out.
    std::vector<std::pair<uint32_t, uint32_t>> m_ids;
    // By the file's track id, as of the last init segment.
    std::vector<std::pair<uint32_t, std::shared_ptr<const Track>>> m_tracks;
};

} // namespace Media
