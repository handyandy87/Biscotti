// A real stream through HlsStream, CurlFetcher and the demuxers on the Mac: follows it for a while
// as if playing it at real time, and checks every segment demuxes and every sample's time follows
// on from the one before across segments. A hole in the audio's times that the player fills with
// silence gets reported and doesn't fail the run: Twitch's stitched ads leave one every few frames.
// A segment whose times start over, like the first one after an ad, gets moved to follow on, the
// way the player moves it. The URL comes from a file, so its token stays out of the shell history
// and the log, and never gets printed.
//   hls-live <file with the URL> <seconds> [proxy] [start seconds] [variant]

#include "AacDecoder.h"
#include "CurlFetcher.h"
#include "Fmp4Demuxer.h"
#include "H264.h"
#include "HlsStream.h"
#include "TsDemuxer.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <thread>

using namespace Media;

namespace {

std::string withoutQuery(const std::string& url)
{
    return url.substr(0, url.find('?'));
}

class Player final : public HlsStream::Client {
public:
    void variants(const std::vector<Hls::Variant>& list) override
    {
        for (auto& variant : list)
            printf("variant %s %ux%u %.0f fps %u b/s%s\n", variant.name.c_str(), variant.width, variant.height, variant.frameRate,
                variant.bandwidth, variant.audioOnly ? " audio only" : "");
    }

    void playlist(bool isLive, double duration) override
    {
        live = isLive;
        printf("%s, %.1f s\n", live ? "live" : "not live", duration);
    }

    bool chunk(const HlsStream::Chunk& chunk) override
    {
        std::lock_guard<std::mutex> locker(lock);
        // Fragmented MP4 comes with an init segment; transport streams come without, and say so in
        // their first byte.
        if (chunk.init) {
            demuxer = std::make_unique<Fmp4Demuxer>([this](Sample&& sample) { take(std::move(sample)); });
            printf("init for %llu, variant %d, %zu bytes\n", static_cast<unsigned long long>(chunk.sequence), chunk.variant, chunk.size);
        } else if (TsDemuxer::sniff(chunk.data, chunk.size) && (!demuxer || chunk.discontinuity)) {
            demuxer = std::make_unique<TsDemuxer>([this](Sample&& sample) { take(std::move(sample)); });
            printf("transport stream from %llu, variant %d\n", static_cast<unsigned long long>(chunk.sequence), chunk.variant);
        }
        if (!demuxer) {
            printf("FAIL: media before any init\n");
            ++failures;
            return false;
        }
        chunkFirst = !chunk.init;
        size_t videoBefore = videoFrames;
        size_t audioBefore = audioFrames;
        if (!demuxer->append(chunk.data, chunk.size)) {
            printf("FAIL: segment %llu: %s\n", static_cast<unsigned long long>(chunk.sequence), demuxer->error().c_str());
            ++failures;
            return false;
        }
        if (!chunk.init) {
            demuxer->flush();
            printf("  audio %.3f-%.3f (%.3f s decoded), video %.3f-%.3f\n", audioFirst, audioEnd,
                aac.sampleRate() ? static_cast<double>(decodedFrames) / aac.sampleRate() : 0.0, videoFirst, videoEnd);
            decodedFrames = 0;
            audioFirst = videoFirst = -1;
            printf("segment %llu at %.1f s%s: %zu bytes, %zu video and %zu audio samples, media to %.3f s\n",
                static_cast<unsigned long long>(chunk.sequence), chunk.start, chunk.discontinuity ? ", discontinuity" : "", chunk.size,
                videoFrames - videoBefore, audioFrames - audioBefore, videoEnd);
            if (!started) {
                started = true;
                firstTime = videoStart;
                wallStart = std::chrono::steady_clock::now();
            }
        }
        return true;
    }

    double ahead() override
    {
        std::lock_guard<std::mutex> locker(lock);
        if (!started)
            return 0;
        double played = std::chrono::duration<double>(std::chrono::steady_clock::now() - wallStart).count();
        return videoEnd - firstTime - played;
    }

    void failed(int status, const std::string& url, const std::string&, const std::string& message) override
    {
        printf("FAIL: %d from %s: %s\n", status, withoutQuery(url).c_str(), message.c_str());
        ++failures;
    }

    void ended() override
    {
        printf("ended\n");
        done = true;
    }

    // Runs under lock, from append().
    void take(Sample&& sample)
    {
        auto* track = demuxer->track(sample.trackId);
        if (!track || !track->timescale)
            return;
        double start = static_cast<double>(sample.decodeTime) / track->timescale;
        double end = static_cast<double>(sample.decodeTime + sample.duration) / track->timescale;
        // The player's rule: a segment whose first sample is more than a second from where the last
        // one ended gets moved to follow on.
        if (chunkFirst) {
            chunkFirst = false;
            if (mediaEnd >= 0 && std::fabs(start + shift - mediaEnd) > 1) {
                printf("  times start over, %.3f s moves to %.3f\n", start, mediaEnd);
                shift = mediaEnd - start;
                nextTime[0] = nextTime[1] = -1;
                ++moves;
            }
        }
        start += shift;
        end += shift;
        mediaEnd = std::max(mediaEnd, end);
        auto& next = nextTime[track->kind == TrackKind::Video ? 0 : 1];
        // Half a frame's slack either way. The player fills a gap in the audio of up to 1.5 s.
        double gap = start - next;
        if (next >= 0 && track->kind == TrackKind::Audio && gap > 0.009 && gap <= 1.5) {
            printf("  audio hole %.4f s at %.3f, filled with silence\n", gap, start);
            ++holes;
        } else if (next >= 0 && std::fabs(gap) > 0.009) {
            printf("  %s time jumps %.4f s at %.3f\n", track->kind == TrackKind::Video ? "video" : "audio", gap, start);
            ++jumps;
        }
        next = end;
        double& first = track->kind == TrackKind::Video ? videoFirst : audioFirst;
        if (first < 0)
            first = start;
        if (track->kind == TrackKind::Audio)
            audioEnd = end;
        if (track->kind == TrackKind::Video) {
            if (!videoFrames) {
                videoStart = start;
                uint32_t width = 0, height = 0;
                H264::pictureSizeIn(sample.data.data(), sample.data.size(), width, height);
                printf("video %ux%u by the container, %ux%u by the first keyframe's SPS, first duration %u of %u\n", track->width,
                    track->height, width, height, sample.duration, track->timescale);
            }
            ++videoFrames;
            keyframes += sample.keyframe;
            videoEnd = std::max(videoEnd, end);
        } else if (track->kind == TrackKind::Audio) {
            // What the audio really holds, decoded, against the times the container gives it.
            if (!aacOpen)
                aacOpen = aac.open(track->audioConfig);
            size_t before = pcm.size();
            if (aacOpen && aac.decode(sample.data.data(), sample.data.size(), pcm))
                decodedFrames += (pcm.size() - before) / std::max(1u, aac.channels());
            pcm.clear();
            if (!audioFrames)
                printf("audio %u Hz, %u channels, object type %u, config %02x %02x, timescale %u, first duration %u\n", track->sampleRate,
                    track->channels, track->audioObjectType, track->audioConfig.size() > 0 ? track->audioConfig[0] : 0,
                    track->audioConfig.size() > 1 ? track->audioConfig[1] : 0, track->timescale, sample.duration);
            ++audioFrames;
        }
    }

    std::mutex lock;
    std::unique_ptr<Demuxer> demuxer;
    bool live { false };
    bool started { false };
    size_t videoFrames { 0 };
    size_t audioFrames { 0 };
    size_t keyframes { 0 };
    unsigned jumps { 0 };
    unsigned holes { 0 };
    unsigned moves { 0 };
    bool chunkFirst { false };
    double shift { 0 };
    double mediaEnd { -1 };
    int failures { 0 };
    double videoStart { 0 };
    double videoEnd { 0 };
    double videoFirst { -1 };
    AacDecoder aac;
    bool aacOpen { false };
    std::vector<int16_t> pcm;
    uint64_t decodedFrames { 0 };
    double audioFirst { -1 };
    double audioEnd { 0 };
    double firstTime { 0 };
    double nextTime[2] { -1, -1 };
    std::chrono::steady_clock::time_point wallStart;
    std::atomic<bool> done { false };
};

} // namespace

int main(int argc, char** argv)
{
    if (argc < 3) {
        fprintf(stderr, "hls-live <file with the URL> <seconds> [proxy] [start seconds] [variant]\n");
        return 2;
    }
    std::ifstream file(argv[1]);
    std::string url;
    std::getline(file, url);
    double seconds = atof(argv[2]);
    CurlFetcher::Options options;
    if (argc > 3)
        options.proxy = argv[3];
    options.userAgent = "Mozilla/5.0 (Nintendo WiiU) AppleWebKit/605.1.15 (KHTML, like Gecko)";
    CurlFetcher fetcher(options);
    Player player;
    HlsStream stream(fetcher, player, 8, 720);
    stream.start(url, argc > 4 ? atof(argv[4]) : 0, argc > 5 ? atoi(argv[5]) : -1);
    auto start = std::chrono::steady_clock::now();
    while (!player.done && std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count() < seconds)
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
    stream.stop();
    std::lock_guard<std::mutex> locker(player.lock);
    printf("%zu video samples, %zu keyframes, %zu audio samples, %u time jumps, %u audio holes filled, %u moves, %d failures, "
           "variant %d%s\n",
        player.videoFrames, player.keyframes, player.audioFrames, player.jumps, player.holes, player.moves, player.failures,
        stream.variant(), stream.picking() ? " (picked)" : "");
    return player.failures || player.jumps || !player.videoFrames ? 1 : 0;
}
