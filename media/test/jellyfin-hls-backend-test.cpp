// Checks FfmpegBackend playing what a Jellyfin server sends LitefinU, through the real demuxers
// and AAC decoder, with media/test/fakes for the H.264 decoder and AX. The folder holds a server's
// own answers, one folder each, with the playlists as it wrote them:
//
//   fmp4/        master.m3u8, main.m3u8, init.mp4 and 0.mp4 on: an fMP4 transcode, in order
//   fmp4-cold8/  the same item's master, main.m3u8, 8.mp4 and init.mp4 from a transcode whose
//                first request was segment 8, the way a resume asks for it
//   ts/, ts-cold8/  the same for an MPEG-TS transcode
//
// Each URL is answered by its last path part, so the paths and queries Jellyfin writes stay as
// they are. A cold folder falls back to its warm one for the segments after 8. Nothing of it goes
// in the repo.
//
// LitefinU asks for TS when the engine plays its HLS, so TS gets the seeks. fMP4 only gets a play
// from the start: from copied video, Jellyfin's fragments start at the source's keyframes, not
// where its playlist says, and every restarted transcode cuts them differently.
//
//   jellyfin-hls-backend-test <folder>

#include "FakeAudio.h"
#include "FakeDecoder.h"
#include "FfmpegBackend.h"

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace {

using Clock = std::chrono::steady_clock;
using State = Biscotti::Player::State;

const std::string kMaster = "http://jellyfin.test/videos/0123/master.m3u8?MediaSourceId=0123&ApiKey=TOKEN";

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

bool waitFor(const std::function<bool()>& done, double seconds)
{
    auto deadline = Clock::now() + std::chrono::duration<double>(seconds);
    while (Clock::now() < deadline) {
        if (done())
            return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return done();
}

// Answers each URL with the file named by its last path part, -1.mp4 being init.mp4.
class ServerFolder final : public Media::Fetcher {
public:
    explicit ServerFolder(std::string folder, std::string rest = "")
        : m_folder(std::move(folder))
        , m_rest(std::move(rest))
    {
    }

    Media::Response get(const std::string& url, const std::atomic<bool>&) override
    {
        std::string path = url.substr(0, url.find('?'));
        std::string name = path.substr(path.rfind('/') + 1);
        if (name == "-1.mp4")
            name = "init.mp4";
        {
            std::lock_guard<std::mutex> locker(m_lock);
            m_asked.push_back(name);
            m_queries += url.find("ApiKey=TOKEN") != std::string::npos ? 1 : 0;
        }
        Media::Response response;
        response.body = readFile(m_folder + "/" + name);
        if (response.body.empty() && !m_rest.empty())
            response.body = readFile(m_rest + "/" + name);
        response.status = response.body.empty() ? 404 : 200;
        return response;
    }

    std::vector<std::string> asked()
    {
        std::lock_guard<std::mutex> locker(m_lock);
        return m_asked;
    }

    unsigned withToken()
    {
        std::lock_guard<std::mutex> locker(m_lock);
        return m_queries;
    }

private:
    std::string m_folder;
    std::string m_rest;
    std::mutex m_lock;
    std::vector<std::string> m_asked;
    unsigned m_queries { 0 };
};

// Pulls pictures the way the screen does and counts the new ones.
class Screen {
public:
    explicit Screen(Media::FfmpegBackend& backend)
        : m_backend(backend)
        , m_thread([this] { run(); })
    {
    }
    ~Screen()
    {
        m_stop = true;
        m_thread.join();
    }

    unsigned pictures() const { return m_pictures; }

private:
    void run()
    {
        int shown = -1;
        unsigned generation = 0;
        while (!m_stop) {
            Present::VideoFrame frame;
            if (m_backend.videoFrame(frame)) {
                int texture = FakeDecoder::index(frame.luma);
                unsigned now = FakeDecoder::generation(texture);
                if (texture != shown || now != generation)
                    ++m_pictures;
                shown = texture;
                generation = now;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(4));
        }
    }

    Media::FfmpegBackend& m_backend;
    std::atomic<bool> m_stop { false };
    std::atomic<unsigned> m_pictures { 0 };
    std::thread m_thread;
};

struct Log {
    std::mutex lock;
    std::vector<std::string> lines;

    Media::FfmpegBackend::Options options()
    {
        Media::FfmpegBackend::Options options;
        options.log = [this](const std::string& line) {
            std::lock_guard<std::mutex> locker(lock);
            lines.push_back(line);
            if (getenv("VOD_TEST_LOG"))
                printf("    backend: %s\n", line.c_str());
        };
        return options;
    }
    bool anyWith(const std::string& part)
    {
        std::lock_guard<std::mutex> locker(lock);
        for (auto& line : lines) {
            if (line.find(part) != std::string::npos)
                return true;
        }
        return false;
    }
};

// Plays from the start for a few seconds, then seeks ahead the way Litefin's OSD does and plays on.
void playAndSeek(const std::string& folder, const std::string& title, bool seek)
{
    printf("%s: from the start%s\n", title.c_str(), seek ? ", then a seek to 20 s" : "");
    auto fetcher = std::make_unique<ServerFolder>(folder);
    auto* server = fetcher.get();
    Log log;
    Media::FfmpegBackend backend(log.options(), std::move(fetcher), nullptr);
    Screen screen(backend);
    FakeAudio::keep();
    backend.load(kMaster, 0);
    backend.play();
    bool playing = waitFor([&] { return backend.status().state == State::Playing || backend.status().state == State::Error; }, 10);
    bool moved = waitFor([&] { return backend.status().currentTime > 2.5; }, 6);
    auto status = backend.status();
    auto media = backend.mediaStatus();
    unsigned before = screen.pictures();
    printf("  %s, %.2f s long, at %.2f s, %u pictures\n", status.state == State::Error ? status.error.message.c_str() : "ok",
        status.duration, status.currentTime, before);
    check(playing && status.state == State::Playing && moved, "plays");
    check(std::fabs(status.duration - 30) < 1.5, "the duration is the playlist's");
    check(media.hasAudio && media.hasVideo, "with sound and pictures");
    check(before >= 20, "the pictures go up");
    if (!seek)
        return;

    size_t seekedAt = server->asked().size();
    backend.seek(20);
    bool on = waitFor([&] { return backend.status().currentTime > 21.5 || backend.status().state == State::Error; }, 10);
    status = backend.status();
    unsigned after = screen.pictures();
    printf("  after the seek: at %.2f s, %u more pictures\n", status.currentTime, after - before);
    check(on && status.state != State::Error, "the seek to 20 s plays on");
    check(after > before + 20, "with pictures");
    auto asked = server->asked();
    std::string next;
    for (size_t i = seekedAt; i < asked.size() && next.empty(); ++i) {
        if (asked[i] != "init.mp4" && asked[i].find(".m3u8") == std::string::npos)
            next = asked[i];
    }
    check(next == "10.mp4" || next == "10.ts", "the first segment after the seek is the one at 20 s, " + next);
    check(server->withToken() == asked.size(), "every request keeps the playlist's query");
    int peak = 0;
    for (int16_t sample : FakeAudio::written())
        peak = std::max(peak, std::abs(static_cast<int>(sample)));
    check(peak > 1000, "the sound reaches the voices");
}

// Starts at 16 s, the way the player's resume seek does, against a server whose transcode began
// at segment 8: only that segment and the init are there.
void coldResume(const std::string& folder, const std::string& rest, const std::string& title, const std::string& segment)
{
    printf("%s: resume at 16 s from a transcode that started at segment 8\n", title.c_str());
    auto fetcher = std::make_unique<ServerFolder>(folder, rest);
    auto* server = fetcher.get();
    Log log;
    Media::FfmpegBackend backend(log.options(), std::move(fetcher), nullptr);
    Screen screen(backend);
    backend.load(kMaster, 16);
    backend.play();
    bool playing = waitFor([&] { return backend.status().state == State::Playing || backend.status().state == State::Error; }, 10);
    bool pictures = waitFor([&] { return screen.pictures() > 10; }, 5);
    auto status = backend.status();
    double start = status.currentTime;
    printf("  %s, at %.2f s, %u pictures\n", status.state == State::Error ? status.error.message.c_str() : "ok", start,
        screen.pictures());
    auto asked = server->asked();
    bool first = false;
    for (auto& name : asked) {
        if (name == segment || (name != "master.m3u8" && name != "main.m3u8" && name != "init.mp4")) {
            first = name == segment;
            break;
        }
    }
    check(playing && status.state == State::Playing && pictures, "plays");
    check(first, "the first segment asked for is " + segment);
    check(start >= 15.5 && start < 20, "from 16 s, on the playlist's clock");
}

} // namespace

int main(int argc, char** argv)
{
    if (argc < 2) {
        fprintf(stderr, "usage: %s <folder>\n", argv[0]);
        return 2;
    }
    std::string folder = argv[1];
    if (readFile(folder + "/fmp4/main.m3u8").empty() || readFile(folder + "/ts/main.m3u8").empty()) {
        fprintf(stderr, "no Jellyfin answers in %s\n", folder.c_str());
        return 2;
    }

    playAndSeek(folder + "/fmp4", "fMP4", false);
    playAndSeek(folder + "/ts", "MPEG-TS", true);
    coldResume(folder + "/ts-cold8", folder + "/ts", "MPEG-TS", "8.ts");

    if (failures) {
        printf("%d checks failed\n", failures);
        return 1;
    }
    printf("all Jellyfin HLS backend checks passed\n");
    return 0;
}
