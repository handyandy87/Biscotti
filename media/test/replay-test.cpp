// Mac checks for ReplayFetcher, with no network or captures: a fake clip of five segments and an
// init segment in a temporary folder, its live window read at set times, then played through
// HlsStream on the real clock to its end.
//   replay-test

#include "Fetcher.h"
#include "Hls.h"
#include "HlsStream.h"
#include "ReplayFetcher.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <string>
#include <thread>
#include <unistd.h>
#include <vector>

using namespace Media;

namespace {

int failures = 0;

void check(bool ok, const char* what)
{
    printf("%s %s\n", ok ? "  ok  " : "  FAIL", what);
    if (!ok)
        ++failures;
}

// The EXTINF title of the segment whose URI ends in name.
std::string titleOf(const std::string& playlist, const std::string& name)
{
    size_t at = playlist.find(name + "\n");
    if (at == std::string::npos)
        return "?";
    size_t lineStart = playlist.rfind('\n', at);
    size_t infStart = lineStart == std::string::npos ? std::string::npos : playlist.rfind('\n', lineStart - 1);
    std::string inf = playlist.substr(infStart + 1, lineStart - infStart - 1);
    size_t comma = inf.find(',');
    return comma == std::string::npos ? "?" : inf.substr(comma + 1);
}

constexpr uint64_t kFirst = 40;
constexpr int kSegments = 5;
constexpr double kDuration = 0.4;

void writeFile(const std::string& path, const std::string& text)
{
    FILE* file = fopen(path.c_str(), "wb");
    if (!file)
        return;
    fwrite(text.data(), 1, text.size(), file);
    fclose(file);
}

// The clip: a VOD playlist, the way playertest's streams folders hold them, with segments that
// hold their own names.
std::string makeClip(std::string& folder)
{
    const char* tmp = getenv("TMPDIR");
    std::string pattern = std::string(tmp && *tmp ? tmp : "/tmp") + "/replay-test-XXXXXX";
    std::vector<char> name(pattern.begin(), pattern.end());
    name.push_back(0);
    if (!mkdtemp(name.data()))
        return "";
    folder = name.data();
    std::string text = "#EXTM3U\n#EXT-X-VERSION:6\n#EXT-X-TARGETDURATION:1\n#EXT-X-MEDIA-SEQUENCE:" + std::to_string(kFirst)
        + "\n#EXT-X-PLAYLIST-TYPE:VOD\n#EXT-X-MAP:URI=\"init.mp4\"\n";
    writeFile(folder + "/init.mp4", "init");
    for (int index = 0; index < kSegments; ++index) {
        std::string segment = "seg-" + std::to_string(kFirst + index) + ".mp4";
        writeFile(folder + "/" + segment, segment);
        // The third one is a stitched ad.
        text += std::string(index == 2 ? "#EXTINF:0.400,Amazon|1\n" : "#EXTINF:0.400,\n") + segment + "\n";
    }
    text += "#EXT-X-ENDLIST\n";
    writeFile(folder + "/stream.m3u8", text);
    return "file://" + folder + "/stream.m3u8";
}

void removeClip(const std::string& folder)
{
    unlink((folder + "/stream.m3u8").c_str());
    unlink((folder + "/init.mp4").c_str());
    for (int index = 0; index < kSegments; ++index)
        unlink((folder + "/seg-" + std::to_string(kFirst + index) + ".mp4").c_str());
    rmdir(folder.c_str());
}

// The window's sequences in order, and whether it has ended.
bool windowIs(const std::string& text, const std::string& url, std::vector<uint64_t> sequences, bool ended)
{
    Hls::MediaPlaylist playlist;
    std::string error;
    if (!Hls::parseMedia(text, url, playlist, error) || playlist.event || playlist.ended != ended)
        return false;
    if (text.find("PLAYLIST-TYPE") != std::string::npos || playlist.segments.size() != sequences.size())
        return false;
    if (playlist.firstSequence != sequences.front())
        return false;
    for (size_t index = 0; index < sequences.size(); ++index) {
        auto& segment = playlist.segments[index];
        std::string name = "seg-" + std::to_string(sequences[index]) + ".mp4";
        if (segment.sequence != sequences[index] || segment.uri.size() < name.size()
            || segment.uri.compare(segment.uri.size() - name.size(), name.size(), name) || segment.init.empty())
            return false;
    }
    return true;
}

std::string bodyOf(const Response& response)
{
    return std::string(response.body.begin(), response.body.end());
}

void window(const std::string& url)
{
    printf("window\n");
    double now = 50;
    // A window of three that starts with two listed, so it grows before it slides.
    ReplayFetcher fetcher(url, 3, 2, [&now] { return now; });
    std::string error;
    check(fetcher.load(error), "the clip loads");
    check(fetcher.segments() == kSegments && fetcher.duration() > 1.99 && fetcher.duration() < 2.01, "five segments, 2 s");
    std::atomic<bool> stop { false };
    auto response = fetcher.get(fetcher.url(), stop);
    check(response.ok() && windowIs(bodyOf(response), url, { 40, 41 }, false), "starts with the first two, live");
    now = 50.39;
    check(windowIs(bodyOf(fetcher.get(url, stop)), url, { 40, 41 }, false), "the same until a segment's length went by");
    now = 50.41;
    check(windowIs(bodyOf(fetcher.get(url, stop)), url, { 40, 41, 42 }, false), "grows by one");
    now = 50.81;
    check(windowIs(bodyOf(fetcher.get(url, stop)), url, { 41, 42, 43 }, false), "slides, MEDIA-SEQUENCE 41");
    now = 51.21;
    check(windowIs(bodyOf(fetcher.get(url, stop)), url, { 42, 43, 44 }, true), "the last segment in brings ENDLIST");
    now = 90;
    check(windowIs(bodyOf(fetcher.get(url, stop)), url, { 42, 43, 44 }, true), "and stays there");
    check(fetcher.playlistAt(0.8).find("#EXT-X-MAP:URI=") != std::string::npos, "the init goes in front");
    std::string last = fetcher.playlistAt(90);
    check(titleOf(last, "/seg-42.mp4") == "ad" && titleOf(last, "/seg-43.mp4") == "live",
        "the ad stays titled as one, and the rest live");

    std::string folder = url.substr(7, url.rfind('/') - 7);
    response = fetcher.get("file://" + folder + "/seg-43.mp4", stop);
    check(response.ok() && bodyOf(response) == "seg-43.mp4", "a segment reads from its file");
    response = fetcher.get("file://" + folder + "/init.mp4", stop);
    check(response.ok() && bodyOf(response) == "init", "the init reads from its file");
    response = fetcher.get("file://" + folder + "/seg-45.mp4", stop);
    check(response.status == 404, "a file the clip doesn't list is a 404");
    stop = true;
    check(!fetcher.get(url, stop).ok(), "nothing once stopped");
}

class Collector final : public HlsStream::Client {
public:
    void variants(const std::vector<Hls::Variant>&) override { }
    void playlist(bool isLive, double) override
    {
        std::lock_guard<std::mutex> locker(lock);
        live = isLive;
        ++playlists;
    }
    bool chunk(const HlsStream::Chunk& chunk) override
    {
        std::lock_guard<std::mutex> locker(lock);
        got.push_back({ chunk.init, std::string(chunk.data, chunk.data + chunk.size), chunk.sequence });
        return true;
    }
    double ahead() override { return 0; }
    void failed(int status, const std::string&, const std::string&, const std::string& message) override
    {
        std::lock_guard<std::mutex> locker(lock);
        failure = std::to_string(status) + " " + message;
    }
    void ended() override { done = true; }
    void fetched(HlsStream::Fetch what, uint64_t, const Response& response) override
    {
        if (what != HlsStream::Fetch::Playlist)
            return;
        Hls::MediaPlaylist playlist;
        std::string error;
        if (!Hls::parseMedia(std::string(response.body.begin(), response.body.end()), "file:///x", playlist, error))
            return;
        std::lock_guard<std::mutex> locker(lock);
        if (sequences.empty() || sequences.back() != playlist.firstSequence)
            sequences.push_back(playlist.firstSequence);
        sawEnd |= playlist.ended;
    }

    struct Got {
        bool init;
        std::string body;
        uint64_t sequence;
    };

    std::mutex lock;
    std::vector<Got> got;
    bool live { false };
    int playlists { 0 };
    std::string failure;
    std::atomic<bool> done { false };
    // Each MEDIA-SEQUENCE the playlist came with, once for each run of the same.
    std::vector<uint64_t> sequences;
    bool sawEnd { false };
};

void stream(const std::string& url)
{
    printf("through HlsStream\n");
    ReplayFetcher fetcher(url, 3);
    std::string error;
    check(fetcher.load(error), "the clip loads");
    Collector collector;
    HlsStream hls(fetcher, collector, 8, 720);
    auto start = std::chrono::steady_clock::now();
    hls.start(fetcher.url(), 0, -1);
    // Ending can take a few dead polls past the last segment.
    for (int wait = 0; wait < 150 && !collector.done; ++wait)
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    double took = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    hls.stop();

    std::lock_guard<std::mutex> locker(collector.lock);
    check(collector.failure.empty(), "no failure");
    check(collector.live, "heard as live");
    check(collector.done, "ended");
    check(took > 2 * kDuration - 0.05, "not before the window reached the end");
    auto& got = collector.got;
    check(!got.empty() && got[0].init && got[0].body == "init" && got[0].sequence == kFirst, "the init first");
    std::vector<uint64_t> segments;
    bool bodies = true;
    for (auto& chunk : got) {
        if (chunk.init)
            continue;
        segments.push_back(chunk.sequence);
        bodies &= chunk.body == "seg-" + std::to_string(chunk.sequence) + ".mp4";
    }
    check(segments == std::vector<uint64_t>({ 40, 41, 42, 43, 44 }), "every segment once, in order, from the first");
    check(bodies, "each segment its own file");
    check(collector.sequences == std::vector<uint64_t>({ 40, 41, 42 }), "MEDIA-SEQUENCE went 40, 41, 42");
    check(collector.sawEnd, "the last playlist had ENDLIST");
    printf("  ended after %.1f s\n", took);
}

} // namespace

int main()
{
    std::string folder;
    std::string url = makeClip(folder);
    if (url.empty()) {
        fprintf(stderr, "no temporary folder\n");
        return 2;
    }
    window(url);
    stream(url);
    removeClip(folder);
    printf(failures ? "%d FAILED\n" : "all passed\n", failures);
    return failures ? 1 : 0;
}
