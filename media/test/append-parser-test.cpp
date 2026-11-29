// Mac checks for AppendParser, the parse step of the engine's SourceBuffers, over captured
// fragmented MP4: each group of files after a -- is one SourceBuffer's appends, an init segment
// and its fragments, with more init segments between them for a quality switch.
//   append-parser-test -- init.mp4 seg... [-- init.mp4 seg... [init.mp4 seg...]]...
//
//   append-parser-test --times -- video-init.mp4 seg... -- audio-init.mp4 seg...
//
// Each group goes in whole and then in odd-sized pieces, and every run has to give the same init
// segments and the same samples, byte for byte, as the file read whole. Track ids have to be unique
// across the groups and stay the same across a group's init segments. Each track's samples come out
// in decode order, the first one after each init segment a keyframe. With --times, a group is one
// stream's init segment and its fragments in order, the way a plain MSE player appends them, so each
// track's samples follow on with no gap or overlap, and every group's tracks start and end within
// 0.1 s of each other. Then the checks on the first group: a reset halfway through a fragment drops
// that fragment and the next one reads, and a fragment ahead of any init segment fails.

#include "AppendParser.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <set>
#include <string>
#include <vector>

using namespace Media;

namespace {

int failures = 0;

void check(bool ok, const std::string& what)
{
    printf("%s %s\n", ok ? "  ok  " : "  FAIL", what.c_str());
    if (!ok)
        ++failures;
}

std::vector<uint8_t> readFile(const std::string& path)
{
    std::ifstream file(path, std::ios::binary);
    return std::vector<uint8_t>(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
}

struct Got {
    uint32_t trackId;
    int64_t decodeTime;
    int64_t presentationTime;
    uint32_t duration;
    bool keyframe;
    std::vector<uint8_t> data;
    // Which init segment it came after, counting from 1.
    unsigned init;

    bool operator==(const Got& other) const
    {
        return trackId == other.trackId && decodeTime == other.decodeTime && presentationTime == other.presentationTime
            && duration == other.duration && keyframe == other.keyframe && data == other.data && init == other.init;
    }
};

class Recorder final : public AppendParser::Client {
public:
    void initSegment(const std::vector<std::shared_ptr<const Track>>& tracks) override
    {
        inits.push_back(tracks);
    }

    void sample(const std::shared_ptr<const Track>& track, Sample&& sample) override
    {
        if (track->id != sample.trackId)
            wrongTrack = true;
        bool known = false;
        for (auto& current : inits.empty() ? std::vector<std::shared_ptr<const Track>>() : inits.back())
            known = known || current == track;
        if (!known)
            wrongTrack = true;
        samples.push_back({ sample.trackId, sample.decodeTime, sample.presentationTime, sample.duration, sample.keyframe,
            std::move(sample.data), static_cast<unsigned>(inits.size()) });
    }

    std::vector<std::vector<std::shared_ptr<const Track>>> inits;
    std::vector<Got> samples;
    bool wrongTrack { false };
};

bool sameInits(const Recorder& a, const Recorder& b)
{
    if (a.inits.size() != b.inits.size())
        return false;
    for (size_t index = 0; index < a.inits.size(); ++index) {
        if (a.inits[index].size() != b.inits[index].size())
            return false;
        for (size_t track = 0; track < a.inits[index].size(); ++track) {
            auto& x = *a.inits[index][track];
            auto& y = *b.inits[index][track];
            // Ids differ between parsers, so they aren't compared.
            if (x.kind != y.kind || x.timescale != y.timescale || x.width != y.width || x.height != y.height
                || x.parameterSets != y.parameterSets || x.audioConfig != y.audioConfig)
                return false;
        }
    }
    return true;
}

// The stream a whole group makes, and where each file starts in it.
struct Group {
    std::vector<uint8_t> bytes;
    std::vector<size_t> starts;
};

bool feed(AppendParser& parser, const std::vector<uint8_t>& bytes, size_t piece)
{
    for (size_t at = 0; at < bytes.size(); at += piece) {
        if (!parser.append(bytes.data() + at, std::min(piece, bytes.size() - at)))
            return false;
    }
    return true;
}

// Where a track's samples start and end, in seconds.
struct Span {
    double start;
    double end;
};

// Decode order and keyframes, and with contiguous, no gaps. Adds each track's span.
void checkTimes(const Recorder& recorder, bool contiguous, std::vector<Span>& spans)
{
    struct Last {
        int64_t decodeEnd;
        int64_t decodeTime;
        unsigned init;
        uint32_t timescale;
        TrackKind kind;
        double start;
        double end;
    };
    std::vector<std::pair<uint32_t, Last>> tracks;
    bool ordered = true;
    bool keyframes = true;
    bool joined = true;
    for (auto& got : recorder.samples) {
        const Track* track = nullptr;
        for (auto& candidate : recorder.inits[got.init - 1]) {
            if (candidate->id == got.trackId)
                track = candidate.get();
        }
        if (!track || !track->timescale)
            continue;
        double start = double(got.presentationTime) / track->timescale;
        double end = double(got.presentationTime + got.duration) / track->timescale;
        Last* last = nullptr;
        for (auto& known : tracks) {
            if (known.first == got.trackId)
                last = &known.second;
        }
        if (!last) {
            tracks.push_back({ got.trackId, { 0, 0, 0, track->timescale, track->kind, start, end } });
            last = &tracks.back().second;
        } else {
            ordered = ordered && got.decodeTime > last->decodeTime;
            joined = joined && (got.init != last->init || got.decodeTime == last->decodeEnd);
        }
        if (got.init != last->init && track->kind == TrackKind::Video)
            keyframes = keyframes && got.keyframe;
        last->decodeTime = got.decodeTime;
        last->decodeEnd = got.decodeTime + got.duration;
        last->init = got.init;
        last->start = std::min(last->start, start);
        last->end = std::max(last->end, end);
    }
    for (auto& track : tracks) {
        printf("        track %u, %s: %.3f to %.3f s\n", track.first, track.second.kind == TrackKind::Video ? "video" : "audio",
            track.second.start, track.second.end);
        spans.push_back({ track.second.start, track.second.end });
    }
    check(ordered, "each track's samples come out in decode order");
    check(keyframes, "a video track starts at a keyframe after each init segment");
    if (contiguous)
        check(joined, "each track's samples follow on with no gap or overlap");
}

void checkGroup(const Group& group, unsigned number, std::set<uint32_t>& idsSeen, bool contiguous, std::vector<Span>& spans)
{
    printf("group %u: %zu files, %zu bytes\n", number, group.starts.size(), group.bytes.size());

    // The reference: the file read whole, with the demuxer on its own.
    std::vector<Sample> reference;
    Fmp4Demuxer demuxer([&](Sample&& sample) { reference.push_back(std::move(sample)); });
    unsigned moovs = 0;
    demuxer.setInitHandler([&] { ++moovs; });
    check(demuxer.append(group.bytes.data(), group.bytes.size()), "the demuxer reads it whole");

    Recorder whole;
    AppendParser wholeParser(whole);
    check(wholeParser.append(group.bytes.data(), group.bytes.size()), "the parser reads it whole");
    check(whole.inits.size() == moovs && moovs > 0, std::to_string(moovs) + " init segments, one for each moov");
    check(!whole.wrongTrack, "each sample comes with its track as of the last init segment");

    size_t audioVideo = 0;
    for (auto& sample : reference) {
        const Track* track = demuxer.track(sample.trackId);
        audioVideo += track && track->kind != TrackKind::Other;
    }
    bool sameBytes = whole.samples.size() == audioVideo && audioVideo > 0;
    for (size_t index = 0; sameBytes && index < whole.samples.size(); ++index) {
        auto& got = whole.samples[index];
        auto& want = reference[index];
        sameBytes = got.data == want.data && got.decodeTime == want.decodeTime && got.presentationTime == want.presentationTime
            && got.duration == want.duration && got.keyframe == want.keyframe;
    }
    check(sameBytes, std::to_string(audioVideo) + " samples, byte for byte the demuxer's");
    checkTimes(whole, contiguous, spans);

    std::set<uint32_t> ids;
    for (auto& init : whole.inits) {
        std::set<uint32_t> these;
        for (auto& track : init)
            these.insert(track->id);
        if (ids.empty())
            ids = these;
        check(these == ids, "track ids stay the same across init segments");
    }
    bool fresh = true;
    for (auto id : ids)
        fresh = fresh && !idsSeen.count(id);
    // A second parser over the same bytes hands out its own ids, so this only checks the first run.
    check(fresh, "and don't collide with another group's");

    for (size_t piece : { size_t(1), size_t(7), size_t(188), size_t(997), size_t(4093), size_t(65537) }) {
        Recorder cut;
        AppendParser parser(cut);
        bool ok = feed(parser, group.bytes, piece);
        bool same = ok && sameInits(whole, cut) && cut.samples.size() == whole.samples.size();
        for (size_t index = 0; same && index < cut.samples.size(); ++index) {
            Got a = cut.samples[index];
            Got b = whole.samples[index];
            a.trackId = b.trackId = 0;
            same = a == b;
        }
        for (auto& init : cut.inits) {
            for (auto& track : init)
                idsSeen.insert(track->id);
        }
        check(same, "in pieces of " + std::to_string(piece) + " bytes, the same init segments and samples");
    }
    for (auto id : ids)
        idsSeen.insert(id);

    // The first width each init segment has, for the log.
    for (size_t index = 0; index < whole.inits.size(); ++index) {
        for (auto& track : whole.inits[index]) {
            if (track->kind == TrackKind::Video)
                printf("        init %zu: track %u, video %ux%u\n", index + 1, track->id, track->width, track->height);
            else
                printf("        init %zu: track %u, audio %u Hz, %u channels\n", index + 1, track->id, track->sampleRate, track->channels);
        }
    }
}

// Needs a group with an init segment and at least two fragments.
void checkReset(const Group& group)
{
    printf("a reset halfway through a fragment\n");
    if (group.starts.size() < 3) {
        check(false, "the first group has an init segment and two fragments");
        return;
    }
    size_t firstFragment = group.starts[1];
    size_t secondFragment = group.starts[2];
    size_t end = group.starts.size() > 3 ? group.starts[3] : group.bytes.size();

    Recorder want;
    AppendParser wantParser(want);
    wantParser.append(group.bytes.data(), firstFragment);
    wantParser.append(group.bytes.data() + secondFragment, end - secondFragment);

    Recorder got;
    AppendParser parser(got);
    parser.append(group.bytes.data(), firstFragment);
    size_t half = firstFragment + (secondFragment - firstFragment) / 2;
    parser.append(group.bytes.data() + firstFragment, half - firstFragment);
    size_t before = got.samples.size();
    parser.reset();
    bool ok = parser.append(group.bytes.data() + secondFragment, end - secondFragment);
    bool same = ok && got.samples.size() - before == want.samples.size();
    for (size_t index = 0; same && index < want.samples.size(); ++index) {
        Got a = got.samples[before + index];
        Got b = want.samples[index];
        a.trackId = b.trackId = 0;
        same = a == b;
    }
    check(same, "the next fragment reads the same as with no half fragment before it");

    printf("a fragment ahead of any init segment\n");
    Recorder none;
    AppendParser early(none);
    bool read = early.append(group.bytes.data() + firstFragment, secondFragment - firstFragment);
    check(!read && !early.error().empty() && none.samples.empty(), "fails: " + early.error());

    printf("a trun that counts four billion samples and carries no fields for them\n");
    std::vector<uint8_t> fragment(group.bytes.begin() + firstFragment, group.bytes.begin() + secondFragment);
    static const uint8_t kTrun[] = { 't', 'r', 'u', 'n' };
    auto trun = std::search(fragment.begin(), fragment.end(), std::begin(kTrun), std::end(kTrun));
    if (fragment.end() - trun < 12) {
        check(false, "the first fragment has a trun");
        return;
    }
    uint8_t* payload = &*trun + 4;
    payload[1] = payload[2] = payload[3] = 0;
    payload[4] = payload[5] = payload[6] = payload[7] = 0xff;
    Recorder huge;
    AppendParser hugeParser(huge);
    hugeParser.append(group.bytes.data(), firstFragment);
    size_t samplesBefore = huge.samples.size();
    bool took = hugeParser.append(fragment.data(), fragment.size());
    check(!took && huge.samples.size() == samplesBefore, "fails: " + hugeParser.error());
}

} // namespace

int main(int argc, char** argv)
{
    std::vector<Group> groups;
    bool times = false;
    for (int index = 1; index < argc; ++index) {
        if (groups.empty() && !strcmp(argv[index], "--times")) {
            times = true;
            continue;
        }
        if (!strcmp(argv[index], "--")) {
            groups.emplace_back();
            continue;
        }
        if (groups.empty()) {
            fprintf(stderr, "usage: append-parser-test -- init.mp4 seg... [-- init.mp4 seg...]...\n");
            return 2;
        }
        auto bytes = readFile(argv[index]);
        if (bytes.empty()) {
            fprintf(stderr, "can't read %s\n", argv[index]);
            return 2;
        }
        groups.back().starts.push_back(groups.back().bytes.size());
        groups.back().bytes.insert(groups.back().bytes.end(), bytes.begin(), bytes.end());
    }
    if (groups.empty()) {
        fprintf(stderr, "usage: append-parser-test -- init.mp4 seg... [-- init.mp4 seg...]...\n");
        return 2;
    }

    std::set<uint32_t> ids;
    std::vector<Span> spans;
    for (size_t index = 0; index < groups.size(); ++index)
        checkGroup(groups[index], static_cast<unsigned>(index + 1), ids, times, spans);
    if (times) {
        bool together = !spans.empty();
        for (auto& span : spans)
            together = together && std::fabs(span.start - spans[0].start) <= 0.1 && std::fabs(span.end - spans[0].end) <= 0.1;
        check(together, "every track starts and ends within 0.1 s of the others");
    }
    checkReset(groups.front());

    if (failures) {
        printf("%d failed\n", failures);
        return 1;
    }
    printf("all passed\n");
    return 0;
}
