// Runs the stitched-ad fixtures in media/test/fixtures/ads through Media::Hls and the demuxers on the
// Mac and checks they still have the shapes they were made for:
//
//   ad-fixtures-test [--print] [folder]
//
// Each playlist has to parse to the summary written down here for it: its first sequence, EXT-X-START,
// EXT-X-TWITCH-LIVE-SEQUENCE, cues, and every segment as ad or live with its discontinuities and
// init segment. Every file a playlist names has to be there. Every segment gets demuxed on its own,
// an fMP4 one after its init segment, and has to start its video with a keyframe, with the picture
// size, profile and level of its kind: the ad's 1920x1080 Main 4.0 with B-frames, live's 1280x720
// Main 3.2, and the source rung's live at the ad's own size but High, with B-frames too. Audio has to be 48 kHz
// stereo. Inside an ad, one segment's video and audio have to follow on from the one before it, the
// ad's audio has to have its one-frame holes, and its closing segment has to run 0.235 s. --print
// writes the summaries out instead of checking them. Exits 1 on any failure.

#include "Fmp4Demuxer.h"
#include "H264.h"
#include "Hls.h"
#include "TsDemuxer.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace {

int failures = 0;

void check(bool ok, const std::string& what)
{
    if (!ok) {
        printf("  FAIL %s\n", what.c_str());
        ++failures;
    }
}

bool readFile(const std::string& path, std::vector<uint8_t>& bytes)
{
    FILE* file = fopen(path.c_str(), "rb");
    if (!file)
        return false;
    uint8_t buffer[65536];
    size_t read;
    while ((read = fread(buffer, 1, sizeof(buffer), file)))
        bytes.insert(bytes.end(), buffer, buffer + read);
    fclose(file);
    return true;
}

// The ad's closing segment, and how far its video may be off it: one frame at 30 fps.
constexpr double closingDuration = 0.235;
constexpr double oneFrame = 1 / 30.0;

// A playlist in one line: "first=N live=N start=T cues=P/L,.. | " then each segment as its
// sequence with A for an ad (and its cue's pod position) or L for live, a D in front after a
// discontinuity and the init segment's name after an @ when it changes.
std::string summary(const Media::Hls::MediaPlaylist& playlist, const std::string& prefix)
{
    char text[128];
    std::string out = "first=" + std::to_string(playlist.firstSequence);
    out += " live=" + std::to_string(playlist.liveSequence);
    if (std::isnan(playlist.startOffset))
        out += " start=none";
    else {
        snprintf(text, sizeof(text), " start=%.3f", playlist.startOffset);
        out += text;
    }
    out += " cues=";
    for (size_t i = 0; i < playlist.cues.size(); ++i) {
        const Media::Hls::AdCue& cue = playlist.cues[i];
        snprintf(text, sizeof(text), "%s%s%d/%d:%.3f", i ? "," : "", cue.rollType.substr(0, 3).c_str(), cue.podPosition,
            cue.podLength, cue.duration);
        out += text;
    }
    out += " |";
    std::string init;
    for (const Media::Hls::Segment& segment : playlist.segments) {
        out += " ";
        if (segment.discontinuity)
            out += "D";
        out += std::to_string(segment.sequence);
        if (segment.ad)
            out += "A" + (segment.cue >= 0 ? std::to_string(playlist.cues[segment.cue].podPosition) : std::string("?"));
        else
            out += "L";
        if (segment.init != init) {
            init = segment.init;
            out += "@" + (init.size() > prefix.size() ? init.substr(prefix.size()) : init);
        }
    }
    return out;
}

// What each playlist has to come out as. The fixtures are made from captures that stay out of the
// repo, so these only change when media/test/tools/make-ad-fixtures.py does.
const std::map<std::string, std::string> expected = {
    { "ts-preroll-00.m3u8", "first=0 live=-1 start=0.000 cues=PRE0/1:2.235 | D0A0" },
    { "ts-preroll-01.m3u8", "first=0 live=-1 start=0.000 cues=PRE0/1:2.235 | D0A0 1A0" },
    { "ts-preroll-02.m3u8", "first=0 live=5255 start=0.000 cues=PRE0/1:2.235 | D0A0 1A0 D2L" },
    { "ts-midroll-source-00.m3u8", "first=0 live=0 start=none cues=MID0/2:2.235 | 0L D1A0" },
    { "ts-midroll-source-01.m3u8", "first=0 live=0 start=none cues=MID0/2:2.235 | 0L D1A0 2A0" },
    { "ts-midroll-source-02.m3u8", "first=1 live=-1 start=none cues=MID0/2:2.235,MID1/2:2.235 | D1A0 2A0 D3A1" },
    { "ts-midroll-source-03.m3u8", "first=1 live=-1 start=none cues=MID0/2:2.235,MID1/2:2.235 | D1A0 2A0 D3A1 4A1" },
    { "ts-midroll-source-04.m3u8", "first=1 live=3 start=none cues=MID0/2:2.235,MID1/2:2.235 | D1A0 2A0 D3A1 4A1" },
    { "ts-midroll-source-05.m3u8", "first=1 live=-1 start=none cues=MID0/2:2.235,MID1/2:2.235 | D1A0 2A0 D3A1 4A1" },
    { "ts-midroll-source-06.m3u8", "first=1 live=-1 start=none cues=MID0/2:2.235,MID1/2:2.235 | D1A0 2A0 D3A1 4A1 D5L" },
    { "ts-midroll-source-07.m3u8", "first=5 live=3 start=none cues= | 5L" },
    { "fmp4-preroll-00.m3u8", "first=0 live=-1 start=0.000 cues=PRE0/1:2.235 | D0A0@fmp4-preroll-init-0.mp4" },
    { "fmp4-preroll-01.m3u8", "first=0 live=-1 start=0.000 cues=PRE0/1:2.235 | D0A0@fmp4-preroll-init-0.mp4 1A0" },
    { "fmp4-preroll-02.m3u8", "first=0 live=11865 start=0.000 cues=PRE0/1:2.235 | D0A0@fmp4-preroll-init-0.mp4 1A0" },
    { "fmp4-preroll-03.m3u8", "first=0 live=11865 start=0.000 cues=PRE0/1:2.235 | D0A0@fmp4-preroll-init-0.mp4 1A0 D2L@fmp4-preroll-init-1.mp4" },
    { "fmp4-preroll-04.m3u8", "first=3 live=11866 start=none cues= | 3L@fmp4-preroll-init-1.mp4" },
    { "fmp4-preroll-05.m3u8", "first=11866 live=11866 start=none cues= | 11866L@fmp4-preroll-init-1.mp4 11867L" },
};

// The shape a segment's video has to have.
struct Kind {
    uint32_t width;
    uint32_t height;
    uint8_t profile;
    uint8_t level;
    bool reordered;
};

const Kind adKind { 1920, 1080, 77, 40, true };
// Live, by fixture.
const std::map<std::string, Kind> liveKinds = {
    { "ts-preroll", { 1280, 720, 77, 32, false } },
    { "ts-midroll-source", { 1920, 1080, 100, 40, true } },
    { "fmp4-preroll", { 1280, 720, 77, 32, false } },
};

struct Demuxed {
    std::string error;
    uint32_t audioRate { 0 };
    uint32_t audioChannels { 0 };
    uint32_t videoScale { 0 };
    uint32_t audioScale { 0 };
    // Video and audio times in decode order, each with its duration.
    std::vector<std::pair<int64_t, uint32_t>> video;
    std::vector<std::pair<int64_t, uint32_t>> audio;
    bool startsWithKeyframe { false };
    bool reordered { false };
    uint32_t width { 0 };
    uint32_t height { 0 };
    Media::H264::SequenceInfo info;
};

Demuxed demux(const std::vector<uint8_t>& init, const std::vector<uint8_t>& segment, bool ts)
{
    Demuxed out;
    uint32_t videoId = 0;
    int64_t latestPresentation = INT64_MIN;
    std::unique_ptr<Media::Demuxer> demuxer;
    auto handler = [&](Media::Sample&& sample) {
        const Media::Track* track = demuxer->track(sample.trackId);
        if (!track)
            return;
        if (track->kind == Media::TrackKind::Audio) {
            out.audio.emplace_back(sample.decodeTime, sample.duration);
            return;
        }
        if (track->kind != Media::TrackKind::Video)
            return;
        if (out.video.empty()) {
            videoId = sample.trackId;
            out.startsWithKeyframe = sample.keyframe;
            Media::H264::pictureSizeIn(sample.data.data(), sample.data.size(), out.width, out.height);
            Media::H264::sequenceInfoIn(sample.data.data(), sample.data.size(), out.info);
        }
        if (sample.trackId != videoId)
            return;
        if (sample.presentationTime < latestPresentation)
            out.reordered = true;
        latestPresentation = std::max(latestPresentation, sample.presentationTime);
        out.video.emplace_back(sample.decodeTime, sample.duration);
    };
    if (ts)
        demuxer = std::make_unique<Media::TsDemuxer>(handler);
    else
        demuxer = std::make_unique<Media::Fmp4Demuxer>(handler);
    if ((!init.empty() && !demuxer->append(init.data(), init.size())) || !demuxer->append(segment.data(), segment.size())) {
        out.error = demuxer->error();
        return out;
    }
    demuxer->flush();
    for (const Media::Track& track : demuxer->tracks()) {
        if (track.kind == Media::TrackKind::Audio) {
            out.audioRate = track.sampleRate;
            out.audioChannels = track.channels;
            out.audioScale = track.timescale;
        } else if (track.kind == Media::TrackKind::Video)
            out.videoScale = track.timescale;
    }
    return out;
}

// The end of the last of times, in seconds.
double endOf(const std::vector<std::pair<int64_t, uint32_t>>& times, uint32_t scale)
{
    return times.empty() || !scale ? 0 : double(times.back().first + times.back().second) / scale;
}

double startOf(const std::vector<std::pair<int64_t, uint32_t>>& times, uint32_t scale)
{
    return times.empty() || !scale ? 0 : double(times.front().first) / scale;
}

// How many one-frame holes there are between audio frames. The ad's frame times jitter by a few
// percent around 1024 samples, so a hole is a step of 1.5 to 2.5 frames.
int oneFrameHoles(const Demuxed& demuxed)
{
    int holes = 0;
    double frame = demuxed.audioScale * 1024.0 / 48000;
    for (size_t i = 1; i < demuxed.audio.size(); ++i) {
        double step = (demuxed.audio[i].first - demuxed.audio[i - 1].first) / frame;
        if (step > 1.5 && step < 2.5)
            ++holes;
    }
    return holes;
}

} // namespace

int main(int argc, char** argv)
{
    bool print = false;
    std::string folder = "media/test/fixtures/ads";
    for (int i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "--print"))
            print = true;
        else
            folder = argv[i];
    }

    const std::vector<std::string> fixtures = { "ts-preroll", "ts-midroll-source", "fmp4-preroll" };
    size_t playlists = 0;
    for (const std::string& fixture : fixtures) {
        std::string prefix = "file://" + folder + "/";
        std::vector<Media::Hls::MediaPlaylist> parsed;
        parsed.reserve(100);
        for (int index = 0; index < 100; ++index) {
            char name[64];
            snprintf(name, sizeof(name), "%s-%02d.m3u8", fixture.c_str(), index);
            std::vector<uint8_t> bytes;
            if (!readFile(folder + "/" + name, bytes))
                break;
            ++playlists;
            Media::Hls::MediaPlaylist playlist;
            std::string error;
            if (!Media::Hls::parseMedia(std::string(bytes.begin(), bytes.end()), prefix + name, playlist, error)) {
                check(false, std::string(name) + " parses: " + error);
                continue;
            }
            parsed.push_back(std::move(playlist));
            std::string line = summary(parsed.back(), prefix);
            if (print) {
                printf("    { \"%s\", \"%s\" },\n", name, line.c_str());
                continue;
            }
            auto wanted = expected.find(name);
            check(wanted != expected.end(), std::string(name) + " is expected");
            if (wanted != expected.end())
                check(line == wanted->second, std::string(name) + " is\n    " + line + "\n  not\n    " + wanted->second);
            for (const Media::Hls::Segment& segment : parsed.back().segments) {
                check(segment.ad == (segment.cue >= 0), std::string(name) + " " + std::to_string(segment.sequence)
                    + " is an ad only inside a cue");
            }
        }
        if (print)
            continue;
        check(!parsed.empty(), fixture + " has playlists");

        // Segments by the sequence they're listed as, in the last playlist that lists them.
        std::map<uint64_t, const Media::Hls::Segment*> bySequence;
        for (const Media::Hls::MediaPlaylist& playlist : parsed) {
            for (const Media::Hls::Segment& segment : playlist.segments)
                bySequence[segment.sequence] = &segment;
        }

        std::map<std::string, std::vector<uint8_t>> inits;
        std::map<uint64_t, Demuxed> demuxed;
        int holes = 0;
        bool closing = false;
        for (const auto& [sequence, segment] : bySequence) {
            std::string file = segment->uri.substr(prefix.size());
            std::string label = fixture + " " + std::to_string(sequence) + " (" + file + ")";
            std::vector<uint8_t> bytes;
            check(readFile(segment->uri.substr(7), bytes), label + " is there");
            std::vector<uint8_t>& init = inits[segment->init];
            if (!segment->init.empty() && init.empty())
                check(readFile(segment->init.substr(7), init), label + "'s init segment is there");
            bool ts = file.size() > 3 && file.compare(file.size() - 3, 3, ".ts") == 0;
            check(ts == segment->init.empty(), label + " has an init segment only when it's fMP4");
            Demuxed& got = demuxed[sequence] = demux(init, bytes, ts);
            check(got.error.empty(), label + " demuxes: " + got.error);
            check(!got.video.empty() && got.startsWithKeyframe, label + " starts with a keyframe");
            check(!got.audio.empty() && got.audioRate == 48000 && got.audioChannels == 2, label + " has 48 kHz stereo");
            const Kind& kind = segment->ad ? adKind : liveKinds.at(fixture);
            char shape[128];
            snprintf(shape, sizeof(shape), " is %ux%u profile %u level %u%s", got.width, got.height, got.info.profile,
                got.info.level, got.reordered ? " reordered" : "");
            check(got.width == kind.width && got.height == kind.height && got.info.profile == kind.profile
                    && got.info.level == kind.level && (got.reordered == kind.reordered || got.video.size() < 8),
                label + shape);
            if (!segment->ad)
                continue;
            holes += oneFrameHoles(got);
            if (std::fabs(segment->duration - closingDuration) < 0.001) {
                closing = true;
                double length = endOf(got.video, got.videoScale) - startOf(got.video, got.videoScale);
                check(std::fabs(length - closingDuration) <= oneFrame, label + " runs about 0.235 s of video");
            }
            auto before = demuxed.find(sequence - 1);
            if (before != demuxed.end() && bySequence.count(sequence - 1) && bySequence[sequence - 1]->ad
                && !segment->discontinuity) {
                const Demuxed& last = before->second;
                check(std::fabs(endOf(last.video, last.videoScale) - startOf(got.video, got.videoScale)) < 0.001,
                    label + "'s video follows on from the segment before");
                check(std::fabs(endOf(last.audio, last.audioScale) - startOf(got.audio, got.audioScale)) < 0.03,
                    label + "'s audio follows on from the segment before");
            }
        }
        check(holes > 0, fixture + "'s ad audio has one-frame holes");
        check(closing, fixture + " has the ad's 0.235 s closing segment");
        printf("%s: %zu playlists, %zu segments, %d audio holes in the ads\n", fixture.c_str(), parsed.size(),
            bySequence.size(), holes);
    }
    if (print)
        return 0;
    check(playlists == expected.size(), "every expected playlist is there");
    printf(failures ? "%d failures\n" : "all passed\n", failures);
    return failures ? 1 : 0;
}
