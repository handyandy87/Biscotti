// vodtest: FfmpegBackend on the console, with nothing else around it. HardwareH264 is the only
// thing that sets the decoder's block aside, since there's no StreamPlayer in the process.
//
// It plays, as VOD from the SD card, each folder under sd:/wiiu/playertest/streams that holds a
// stream.m3u8, the MPEG-TS clips playertest plays, in name order. Then, when
// sd:/wiiu/vodtest/config.txt names them:
//
//   file=<http URL>   a progressive MP4 through HTTP Range requests;
//   vod=<usher URL>   a real Twitch VOD, whose URL is short-lived and never goes in the log.
//
// VIDEO_DOWNSCALE=0 there draws the picture with one tap at every scale.
//
// Each goes through Runner.h's steps: load, 10 s, seeks to 0, 35, 12, 60 and a second before the
// end with 5 s after each, then on to Ended and play() again. After the first item's second seek
// both screens go blue and the log asks for HOME: press it, then close the HOME menu, and the
// runner checks that playing comes back.
//
// Each NAME=value line of sd:/wiiu/vodtest/env.txt becomes an environment variable before the
// player starts, for its switches, PLAYER_CATCH_UP=0 among them.
//
// The log goes to sd:/wiiu/vodtest/results.txt and the system log. HOME ends it once it says done.

#include "CurlFetcher.h"
#include "EndWatch.h"
#include "FfmpegBackend.h"
#include "HardwareH264.h"
#include "Hls.h"
#include "Runner.h"
#include "moonlight/present.h"

#include <coreinit/debug.h>
#include <coreinit/time.h>
#include <dirent.h>
#include <gx2/mem.h>
#include <proc_ui/procui.h>
#include <sys/stat.h>
#include <whb/gfx.h>
#include <whb/proc.h>

#include <algorithm>
#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <unistd.h>
#include <vector>

namespace {

const char* const kDir = "/vol/external01/wiiu/vodtest";
const char* const kStreams = "/vol/external01/wiiu/playertest/streams";
const char* const kCaFile = "/vol/content/ca-bundle.crt";

FILE* resultsFile;

void logLine(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
void logLine(const char* fmt, ...)
{
    char buffer[512];
    va_list args;
    va_start(args, fmt);
    vsnprintf(buffer, sizeof(buffer), fmt, args);
    va_end(args);
    OSReport("vodtest: %s\n", buffer);
    if (resultsFile) {
        fputs(buffer, resultsFile);
        fputc('\n', resultsFile);
        fflush(resultsFile);
        fsync(fileno(resultsFile));
    }
}

double nowSeconds()
{
    return OSTicksToMicroseconds(OSGetSystemTime()) / 1e6;
}

std::string readText(const std::string& path)
{
    std::string text;
    if (FILE* file = fopen(path.c_str(), "rb")) {
        char buffer[4096];
        size_t got;
        while ((got = fread(buffer, 1, sizeof(buffer), file)) > 0)
            text.append(buffer, got);
        fclose(file);
    }
    return text;
}

// The folders with a stream.m3u8 in them, in name order.
std::vector<std::string> findStreams()
{
    std::vector<std::string> names;
    if (DIR* dir = opendir(kStreams)) {
        while (dirent* entry = readdir(dir)) {
            if (entry->d_name[0] != '.' && !access((std::string(kStreams) + "/" + entry->d_name + "/stream.m3u8").c_str(), R_OK))
                names.push_back(entry->d_name);
        }
        closedir(dir);
    }
    std::sort(names.begin(), names.end());
    return names;
}

double sumSegments(const std::string& text, const std::string& url)
{
    Media::Hls::MediaPlaylist playlist;
    std::string error;
    if (!Media::Hls::parseMedia(text, url, playlist, error)) {
        logLine("the playlist didn't read: %s", error.c_str());
        return 0;
    }
    double seconds = 0;
    for (auto& segment : playlist.segments)
        seconds += segment.duration;
    return seconds;
}

// A VOD's EXTINFs summed from its own fetch of the master and the first variant's media playlist.
// Every variant of a VOD runs the same length.
double vodSeconds(const std::string& url)
{
    Media::CurlFetcher::Options options;
    options.caFile = kCaFile;
    Media::CurlFetcher fetcher(options);
    std::atomic<bool> stop { false };
    auto master = fetcher.get(url, stop);
    if (!master.ok()) {
        logLine("vod: the master answered %d %s", master.status, master.error.c_str());
        return 0;
    }
    std::string text(master.body.begin(), master.body.end());
    if (!Media::Hls::isMaster(text))
        return sumSegments(text, url);
    std::vector<Media::Hls::Variant> variants;
    std::string error;
    if (!Media::Hls::parseMaster(text, url, variants, error) || variants.empty()) {
        logLine("vod: the master didn't read: %s", error.c_str());
        return 0;
    }
    auto media = fetcher.get(variants.front().uri, stop);
    if (!media.ok()) {
        logLine("vod: the media playlist answered %d %s", media.status, media.error.c_str());
        return 0;
    }
    return sumSegments(std::string(media.body.begin(), media.body.end()), variants.front().uri);
}

// key=value lines, # for a comment.
std::string configValue(const std::string& config, const std::string& key)
{
    size_t at = 0;
    while (at < config.size()) {
        size_t end = config.find('\n', at);
        if (end == std::string::npos)
            end = config.size();
        std::string line = config.substr(at, end - at);
        at = end + 1;
        while (!line.empty() && (line.back() == '\r' || line.back() == ' '))
            line.pop_back();
        if (line.compare(0, key.size() + 1, key + "=") == 0)
            return line.substr(key.size() + 1);
    }
    return "";
}

void readEnvironment()
{
    std::string text = readText(std::string(kDir) + "/env.txt");
    size_t at = 0;
    while (at < text.size()) {
        size_t end = text.find('\n', at);
        if (end == std::string::npos)
            end = text.size();
        std::string line = text.substr(at, end - at);
        at = end + 1;
        while (!line.empty() && (line.back() == '\r' || line.back() == ' '))
            line.pop_back();
        size_t equals = line.find('=');
        if (line.empty() || line[0] == '#' || equals == std::string::npos || !equals)
            continue;
        setenv(line.substr(0, equals).c_str(), line.substr(equals + 1).c_str(), 1);
        logLine("env.txt sets %s=%s", line.substr(0, equals).c_str(), line.substr(equals + 1).c_str());
    }
}

void drawColor(float red, float green, float blue)
{
    WHBGfxBeginRender();
    WHBGfxBeginRenderTV();
    WHBGfxClearColor(red, green, blue, 1.0f);
    WHBGfxFinishRenderTV();
    WHBGfxBeginRenderDRC();
    WHBGfxClearColor(red, green, blue, 1.0f);
    WHBGfxFinishRenderDRC();
    WHBGfxFinishRender();
}

// What ProcUI's callbacks reach. They stay registered for the process, so these go back to null
// before the backend and the runner do.
std::atomic<Media::FfmpegBackend*> liveBackend { nullptr };
std::atomic<VodTest::Runner*> liveRunner { nullptr };

uint32_t released(void*)
{
    if (auto* backend = liveBackend.load())
        backend->foregroundReleased();
    if (auto* runner = liveRunner.load())
        runner->released(nowSeconds());
    OSReport("vodtest: released the foreground\n");
    return 0;
}

uint32_t acquired(void*)
{
    if (auto* backend = liveBackend.load())
        backend->foregroundAcquired();
    if (auto* runner = liveRunner.load())
        runner->acquired(nowSeconds());
    OSReport("vodtest: acquired the foreground\n");
    return 0;
}

// The items through the runner, each picture the backend picks drawn on the TV and the GamePad,
// until HOME ends the app. The backend and the runner are gone before the screen and the log.
void run(std::vector<VodTest::Item> items)
{
    Media::FfmpegBackend::Options options;
    options.caFile = kCaFile;
    options.log = [](const std::string& line) { logLine("backend: %s", line.c_str()); };
    Media::FfmpegBackend backend(std::move(options));

    bool asking = false;
    VodTest::Runner::Options runnerOptions;
    runnerOptions.log = [](const std::string& line) { logLine("%s", line.c_str()); };
    runnerOptions.counts = [&backend] {
        auto counts = backend.takeCounts();
        VodTest::Counts out;
        out.shown = counts.shown;
        out.dropped = counts.dropped;
        out.repeated = counts.repeated;
        out.offsets = counts.offsets;
        out.offsetTotal = counts.offsetTotal;
        out.offsetWorst = counts.offsetWorst;
        out.underruns = counts.underruns;
        out.outOfOrder = counts.outOfOrder;
        out.stays = counts.stays;
        out.stayTotal = counts.stayTotal;
        out.stayWorst = counts.stayWorst;
        out.catchUpSkips = counts.catchUpSkips;
        out.clockRunning = counts.clockRunning;
        return out;
    };
    runnerOptions.prompt = [&asking](const std::string& text) { asking = !text.empty(); };
    VodTest::Runner runner(backend, std::move(items), std::move(runnerOptions));
    liveBackend = &backend;
    liveRunner = &runner;

    bool running = true;
    while (WHBProcIsRunning()) {
        Present::VideoFrame frame;
        if (asking)
            drawColor(0.0f, 0.2f, 0.6f);
        else if (backend.videoFrame(frame)) {
            // The decoder wrote the picture behind the texture cache's back.
            GX2Invalidate(GX2_INVALIDATE_MODE_TEXTURE, frame.luma->surface.image, frame.luma->surface.imageSize);
            GX2Invalidate(GX2_INVALIDATE_MODE_TEXTURE, frame.chroma->surface.image, frame.chroma->surface.imageSize);
            yuv_texture_t texture { *frame.luma, *frame.chroma };
            wiiu_present_draw_picture(&texture, frame.width, frame.height);
        } else
            drawColor(0.0f, 0.0f, 0.0f);
        if (!runner.tick(nowSeconds())) {
            running = false;
            break;
        }
    }
    if (running)
        logLine("left before the end");
    else {
        logLine("done, HOME to leave");
        // Its lines in the system log only, since they can come from the watch's threads.
        Media::waitToLeave([] { drawColor(0.0f, 0.0f, 0.0f); },
            [](const std::string& line) { OSReport("vodtest: %s\n", line.c_str()); });
    }

    liveRunner = nullptr;
    liveBackend = nullptr;
    backend.unload();
}

} // namespace

int main(int, char**)
{
    WHBProcInit();
    // The decoder's block, set aside while the heap is still in one piece.
    Media::HardwareH264& decoder = Media::HardwareH264::shared();
    WHBGfxInit();
    wiiu_setup_renderstate();
    wiiu_present_init();
    ProcUIRegisterCallback(PROCUI_CALLBACK_RELEASE, released, nullptr, 100);
    ProcUIRegisterCallback(PROCUI_CALLBACK_ACQUIRE, acquired, nullptr, 100);

    mkdir(kDir, 0777);
    resultsFile = fopen((std::string(kDir) + "/results.txt").c_str(), "w");
    logLine("vodtest");
    readEnvironment();
    if (!decoder.reserved())
        logLine("no memory set aside for the decoder");

    std::vector<VodTest::Item> items;
    for (auto& name : findStreams()) {
        std::string path = std::string(kStreams) + "/" + name + "/stream.m3u8";
        std::string url = "file://" + path;
        double seconds = sumSegments(readText(path), url);
        logLine("%s: the playlist's EXTINFs sum to %.3f s", name.c_str(), seconds);
        items.push_back({ name, url, seconds, false });
    }
    std::string config = readText(std::string(kDir) + "/config.txt");
    std::string file = configValue(config, "file");
    std::string vod = configValue(config, "vod");
    // VIDEO_DOWNSCALE=0 draws the picture with one tap at every scale, the way env.txt does it for the apps.
    std::string downscale = configValue(config, "VIDEO_DOWNSCALE");
    if (!downscale.empty())
        setenv("VIDEO_DOWNSCALE", downscale.c_str(), 1);
    logLine("VIDEO_DOWNSCALE=%s: video drawn over 1.2:1 smaller %s", downscale.empty() ? "(unset)" : downscale.c_str(),
        downscale == "0" ? "gets one tap" : "gets averaged over each pixel");
    if (!file.empty()) {
        logLine("file: %s", file.c_str());
        items.push_back({ "file", file, 0, false });
    } else
        logLine("no file= in config.txt, no file");
    if (!vod.empty()) {
        double seconds = vodSeconds(vod);
        logLine("vod: from config.txt, the playlist's EXTINFs sum to %.3f s", seconds);
        items.push_back({ "vod", vod, seconds, false });
    } else
        logLine("no vod= in config.txt, no VOD");
    if (!items.empty())
        items.front().home = true;
    else
        logLine("nothing to play: no %s/*/stream.m3u8 and no config.txt", kStreams);

    run(std::move(items));

    if (resultsFile)
        fclose(resultsFile);
    resultsFile = nullptr;
    wiiu_present_fini();
    WHBGfxShutdown();
    WHBProcShutdown();
    return 0;
}
