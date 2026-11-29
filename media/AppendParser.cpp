#include "AppendParser.h"

#include <atomic>

namespace Media {

namespace {

std::atomic<uint32_t> nextTrackId { 1 };

} // namespace

AppendParser::AppendParser(Client& client)
    : m_client(client)
    , m_demuxer([this](Sample&& sample) { take(std::move(sample)); })
{
    m_demuxer.setInitHandler([this] { readInit(); });
}

bool AppendParser::append(const uint8_t* data, size_t size)
{
    return m_demuxer.append(data, size);
}

void AppendParser::readInit()
{
    m_tracks.clear();
    std::vector<std::shared_ptr<const Track>> tracks;
    for (auto& fileTrack : m_demuxer.tracks()) {
        if (fileTrack.kind == TrackKind::Other)
            continue;
        uint32_t id = 0;
        for (auto& known : m_ids) {
            if (known.first == fileTrack.id)
                id = known.second;
        }
        if (!id) {
            id = nextTrackId++;
            m_ids.emplace_back(fileTrack.id, id);
        }
        auto track = std::make_shared<Track>(fileTrack);
        track->id = id;
        m_tracks.emplace_back(fileTrack.id, track);
        tracks.push_back(std::move(track));
    }
    m_client.initSegment(tracks);
}

void AppendParser::take(Sample&& sample)
{
    for (auto& track : m_tracks) {
        if (track.first == sample.trackId) {
            sample.trackId = track.second->id;
            m_client.sample(track.second, std::move(sample));
            return;
        }
    }
}

} // namespace Media
