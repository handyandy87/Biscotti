// biscottiplayer: a media player on the Biscotti core with no WebKit. It lists the MP4, M4V and TS files in
// sd:/wiiu/biscottiplayer/media/ (and BISCOTTIPLAYER_URL from env.txt, played through a fetcher), plays the
// one picked, and draws a progress bar and the time over the video with Biscotti2D.
//
// List: up and down pick, A plays. Playing: A pauses, L and R (Minus and Plus on a Wii Remote) seek
// by 10 seconds, B goes back to the list. The file ends back at the list too. HOME suspends, and the
// file picks up where it was on the way back.
//
// A reader thread demuxes into two queues (audio decoded to PCM, video samples). Each frame the main
// thread feeds the PCM to a Biscotti::Audio stream, hands video samples to the VideoDecoder and shows the
// picture due at the clock, which is the audio's played-frame count.

#include "BiscottiApp.h"
#include "BiscottiAudio.h"
#include "BiscottiInput.h"
#include "BiscottiMedia.h"
#include "BiscottiNet.h"
#include "BiscottiScreen.h"
#include "CurlFetcher.h"
#include "PlayerModel.h"
#include "Screen.h"
#include "StoragePaths.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <dirent.h>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <sys/stat.h>
#include <thread>
#include <vector>
#include <wiiucompat.h>

namespace {

using Biscotti::Box;
using Biscotti::Display;
namespace M = Biscotti::Media;

constexpr const char* kName = "biscottiplayer";
// The reader keeps going until both queues hold this much, and stops at the larger one whatever the
// other has, so one side running dry can't stall the clock.
constexpr double kQueueSeconds = 3;
constexpr double kQueueMostSeconds = 8;
// Samples handed to the decoder in one frame at most.
constexpr int kDecodePerFrame = 8;
constexpr double kHudSeconds = 4;

double nowMs()
{
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

// One file or URL being played. The reader thread owns the File and the AudioDecoder; the main
// thread owns the VideoDecoder's decode() and the audio stream. The queues and the flags between
// them are behind lock.
struct Session {
    std::string label;
    std::string source;
    bool isUrl { false };

    M::File file;
    M::AudioDecoder audio;
    std::unique_ptr<Media::CurlFetcher> fetcher;
    std::thread reader;

    std::mutex lock;
    std::deque<M::Pcm> pcm;
    double pcmSeconds { 0 };
    std::deque<M::Sample> video;
    double videoSeconds { 0 };
    std::optional<double> seekRequest;
    // Counts seeks the reader has done, so the main thread knows its stream is stale.
    unsigned generation { 0 };
    bool opened { false };
    bool hasAudio { false };
    bool hasVideo { false };
    double duration { 0 };
    double start { 0 };
    bool drained { false };
    std::string failure;
    std::atomic<bool> stop { false };

    ~Session() { finish(); }

    void finish()
    {
        stop = true;
        file.stop();
        if (reader.joinable())
            reader.join();
    }

    bool full()
    {
        std::lock_guard<std::mutex> guard(lock);
        bool both = pcmSeconds >= kQueueSeconds && videoSeconds >= kQueueSeconds;
        bool either = pcmSeconds >= kQueueMostSeconds || videoSeconds >= kQueueMostSeconds;
        return both || either;
    }

    void run()
    {
        double began = nowMs();
        if (isUrl) {
            unsigned waited = 0;
            bool up = Biscotti::Net::waitUp(10000, &waited);
            Biscotti::Log::info("%s: net %s after %u ms", kName, up ? "up" : "down", waited);
            if (!up) {
                std::lock_guard<std::mutex> guard(lock);
                failure = "the network is down";
                drained = true;
                return;
            }
        }
        bool ok = isUrl ? file.open(*fetcher, source) : file.open(source);
        {
            std::lock_guard<std::mutex> guard(lock);
            if (!ok) {
                failure = file.error().empty() ? "open failed" : file.error();
                drained = true;
                return;
            }
            for (auto& track : file.tracks()) {
                if (track.kind == M::Kind::Video)
                    hasVideo = true;
                else
                    hasAudio = true;
            }
            duration = file.duration();
            start = file.start();
            opened = true;
        }
        Biscotti::Log::info("%s: open %s %.3f", kName, label.c_str(), file.duration());
        Biscotti::Log::info("%s: tracks %s, opened in %.0f ms", kName, file.describe().c_str(), nowMs() - began);

        M::Sample held;
        bool haveHeld = false;
        unsigned decodeFailures = 0;
        std::vector<M::Pcm> out;
        while (!stop) {
            std::optional<double> seek;
            {
                std::lock_guard<std::mutex> guard(lock);
                seek = seekRequest;
                seekRequest.reset();
            }
            if (seek) {
                bool moved = file.seek(*seek);
                out.clear();
                audio.flush(out);
                out.clear();
                haveHeld = false;
                std::lock_guard<std::mutex> guard(lock);
                pcm.clear();
                pcmSeconds = 0;
                video.clear();
                videoSeconds = 0;
                drained = false;
                generation++;
                if (!moved)
                    Biscotti::Log::warning("%s: seek failed: %s", kName, file.error().c_str());
                continue;
            }
            bool wait;
            {
                std::lock_guard<std::mutex> guard(lock);
                wait = drained;
            }
            if (wait || full()) {
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
                continue;
            }
            if (!haveHeld) {
                if (!file.read(held)) {
                    std::lock_guard<std::mutex> guard(lock);
                    if (!file.error().empty())
                        failure = file.error();
                    drained = true;
                    continue;
                }
                haveHeld = true;
            }
            haveHeld = false;
            if (held.kind == M::Kind::Video) {
                std::lock_guard<std::mutex> guard(lock);
                videoSeconds += held.duration;
                video.push_back(std::move(held));
                continue;
            }
            out.clear();
            if (!audio.decode(held, out)) {
                if (++decodeFailures == 1)
                    Biscotti::Log::warning("%s: audio decode failed: %s", kName, audio.error().c_str());
                continue;
            }
            std::lock_guard<std::mutex> guard(lock);
            for (auto& chunk : out) {
                if (chunk.sampleRate && chunk.frames)
                    pcmSeconds += static_cast<double>(chunk.frames) / chunk.sampleRate;
                pcm.push_back(std::move(chunk));
            }
        }
    }
};

struct Side {
    Display display;
    Biscotti::Layer* list { nullptr };
    Biscotti::Layer* hud { nullptr };
    float scale { 1 };
};

enum class Mode { List, Playing };

struct Entry {
    std::string name;
    std::string source;
    bool isUrl { false };
};

std::unique_ptr<Biscotti::Screen> screen;
std::unique_ptr<Biscotti::Input> input;
std::unique_ptr<Biscotti::Audio> audio;
std::unique_ptr<M::VideoDecoder> videoDecoder;
std::shared_ptr<Biscotti::Font> font;
Side sides[2] { { Display::TV }, { Display::GamePad } };

std::string appDirectory;
std::string mediaDirectory;
std::string urlSource;
std::vector<Entry> entries;
BiscottiPlayer::ListView listView { 0, 1000 };
Mode mode { Mode::List };
bool listDirty { true };
std::string notice;

std::unique_ptr<Session> session;
std::shared_ptr<Biscotti::AudioStream> stream;
unsigned streamGeneration { 0 };
double streamBase { 0 };
bool streamStarted { false };
bool suspended { false };
bool paused { false };
bool ending { false };

// The clock when there's no audio, and after the audio ends: wall time since it took over.
bool wallClock { false };
double wallBase { 0 };
double wallStart { 0 };
double position { 0 };

double playStartMs { 0 };
bool firstFrameLogged { false };
unsigned shownBase { 0 };
struct PendingSeek {
    bool active { false };
    double from { 0 };
    double to { 0 };
    double at { 0 };
    unsigned shown { 0 };
};
PendingSeek pendingSeek;
double hudUntilMs { 0 };
double hudDrawnMs { 0 };
unsigned frames { 0 };

std::string urlLabel(const std::string& url)
{
    std::string path = url.substr(0, url.find_first_of("?#"));
    size_t slash = path.rfind('/');
    std::string name = slash == std::string::npos ? path : path.substr(slash + 1);
    return name.empty() ? "stream" : name;
}

void scan()
{
    entries.clear();
    if (!urlSource.empty())
        entries.push_back({ "URL: " + urlLabel(urlSource), urlSource, true });
    std::vector<std::string> names;
    if (DIR* directory = opendir(mediaDirectory.c_str())) {
        while (dirent* item = readdir(directory)) {
            std::string name = item->d_name;
            if (BiscottiPlayer::isMediaName(name))
                names.push_back(name);
        }
        closedir(directory);
    }
    std::sort(names.begin(), names.end());
    for (auto& name : names)
        entries.push_back({ name, mediaDirectory + "/" + name, false });
    listView.count = static_cast<int>(entries.size());
    listView.selected = std::min(listView.selected, std::max(0, listView.count - 1));
    listView.settle();
    Biscotti::Log::info("%s: list %zu files in %s", kName, entries.size() - (urlSource.empty() ? 0 : 1), mediaDirectory.c_str());
    listDirty = true;
}

void drawText(Biscotti::Canvas& canvas, const std::string& text, float x, float y, float size, Biscotti::Color color)
{
    if (font)
        canvas.text(*font, text, x, y, size, color);
}

void drawList(Side& side)
{
    Biscotti::Canvas& canvas = side.list->canvas();
    float s = side.scale;
    canvas.clear(0x141a22ff);
    drawText(canvas, "biscottiplayer", 32 * s, 20 * s, 36 * s, 0xf0f0f0ff);
    float rowHeight = 40 * s;
    float top = 90 * s;
    if (entries.empty()) {
        drawText(canvas, "No files. Put MP4 or TS files in", 32 * s, top, 24 * s, 0xc0c0c0ff);
        drawText(canvas, "sd:/wiiu/biscottiplayer/media/", 32 * s, top + 34 * s, 24 * s, 0x80c0ffff);
    }
    for (int row = 0; row < listView.rows && listView.first + row < listView.count; ++row) {
        int index = listView.first + row;
        float y = top + row * rowHeight;
        if (index == listView.selected)
            canvas.fillRoundRect(24 * s, y - 4 * s, canvas.width() - 48 * s, rowHeight - 4 * s, 8 * s, 0x2a5fa8ff);
        drawText(canvas, BiscottiPlayer::shortName(entries[index].name, side.display == Display::TV ? 60 : 44), 36 * s, y, 24 * s, 0xffffffff);
    }
    drawText(canvas, "Up/Down pick   A play", 32 * s, canvas.height() - 40 * s, 20 * s, 0x909090ff);
    if (!notice.empty())
        drawText(canvas, notice, 32 * s, canvas.height() - 76 * s, 22 * s, 0xf0c040ff);
}

void drawHud(Side& side, double duration)
{
    Biscotti::Canvas& canvas = side.hud->canvas();
    float s = side.scale;
    float width = canvas.width();
    canvas.clear(0);
    canvas.fillRoundRect(16 * s, 8 * s, width - 32 * s, 76 * s, 12 * s, 0x000000b8);
    float barLeft = 36 * s;
    float barWidth = width - 72 * s;
    float barTop = 22 * s;
    canvas.fillRoundRect(barLeft, barTop, barWidth, 10 * s, 5 * s, 0xffffff40);
    int filled = BiscottiPlayer::filledWidth(position, duration, static_cast<int>(barWidth));
    if (filled > 0)
        canvas.fillRoundRect(barLeft, barTop, static_cast<float>(filled), 10 * s, 5 * s, 0x40a0ffff);
    std::string time = BiscottiPlayer::formatTime(position);
    if (duration > 0)
        time += " / " + BiscottiPlayer::formatTime(duration);
    drawText(canvas, time, barLeft, 40 * s, 24 * s, 0xffffffff);
    std::string state = paused ? "paused" : "L/R seek 10 s   A pause   B list";
    if (session)
        drawText(canvas, paused ? state : BiscottiPlayer::shortName(session->label, 30) + "   " + state, barLeft + 180 * s, 40 * s, 20 * s, 0xd0d0d0ff);
}

void showList()
{
    for (Side& side : sides) {
        side.list->setVisible(true);
        side.hud->setVisible(false);
        screen->present().setVideoBox(side.display == Display::TV, { }, 1);
    }
    listDirty = true;
}

void showVideo()
{
    for (Side& side : sides) {
        side.list->setVisible(false);
        side.hud->setVisible(true);
        int width = screen->width(side.display);
        int height = screen->height(side.display);
        screen->present().setVideoBox(side.display == Display::TV, { 0, 0, width, height }, 1);
    }
    hudUntilMs = nowMs() + kHudSeconds * 1000;
    hudDrawnMs = 0;
}

void stopPlaying(const char* why)
{
    if (!session)
        return;
    Biscotti::Log::info("%s: %s %.3f", kName, why, position);
    if (stream)
        stream->close();
    stream.reset();
    session.reset();
    videoDecoder->close();
    videoDecoder->reset();
    mode = Mode::List;
    paused = false;
    ending = false;
    showList();
}

void startPlaying(const Entry& entry)
{
    session = std::make_unique<Session>();
    session->label = entry.isUrl ? urlLabel(entry.source) : entry.name;
    session->source = entry.source;
    session->isUrl = entry.isUrl;
    if (entry.isUrl) {
        Media::CurlFetcher::Options options;
        options.receiveBuffer = -1;
        options.stallSeconds = 20;
        session->fetcher = std::make_unique<Media::CurlFetcher>(options);
    }
    // The thread gets the Session itself, not the global, which reset() clears before ~Session joins.
    Session* started = session.get();
    session->reader = std::thread([started] { started->run(); });
    stream.reset();
    streamStarted = false;
    streamGeneration = 0;
    streamBase = 0;
    wallClock = false;
    position = 0;
    paused = false;
    ending = false;
    suspended = false;
    notice.clear();
    firstFrameLogged = false;
    pendingSeek = { };
    shownBase = videoDecoder->shown();
    playStartMs = nowMs();
    mode = Mode::Playing;
    showVideo();
}

void requestSeek(double to, bool quiet)
{
    if (!session)
        return;
    if (!quiet) {
        pendingSeek = { true, position, to, nowMs(), videoDecoder->shown() };
        Biscotti::Log::info("%s: seek requested %.3f to %.3f", kName, position, to);
    }
    {
        std::lock_guard<std::mutex> guard(session->lock);
        session->seekRequest = to;
    }
    // The reader answers with a new generation; until then the old pictures and audio are stale.
    wallClock = false;
    position = to;
}

void handlePress(uint32_t button)
{
    hudUntilMs = nowMs() + kHudSeconds * 1000;
    if (mode == Mode::List) {
        if (button == Biscotti::Button::Up)
            listView.move(-1);
        else if (button == Biscotti::Button::Down)
            listView.move(1);
        else if (button == Biscotti::Button::A && !entries.empty())
            startPlaying(entries[listView.selected]);
        listDirty = true;
        return;
    }
    if (button == Biscotti::Button::A) {
        paused = !paused;
        if (stream) {
            if (paused)
                stream->pause();
            else if (streamStarted)
                stream->play();
        }
        if (wallClock)
            wallStart = nowMs();
        wallBase = position;
    } else if (button == Biscotti::Button::B) {
        stopPlaying("stop");
    } else if (button == Biscotti::Button::L || button == Biscotti::Button::Minus || button == Biscotti::Button::Left) {
        double duration;
        {
            std::lock_guard<std::mutex> guard(session->lock);
            duration = session->duration;
        }
        requestSeek(BiscottiPlayer::seekTarget(position, -BiscottiPlayer::kSeekSeconds, duration), false);
    } else if (button == Biscotti::Button::R || button == Biscotti::Button::Plus || button == Biscotti::Button::Right) {
        double duration;
        {
            std::lock_guard<std::mutex> guard(session->lock);
            duration = session->duration;
        }
        requestSeek(BiscottiPlayer::seekTarget(position, BiscottiPlayer::kSeekSeconds, duration), false);
    }
}

// Moves what the reader decoded into the audio stream, opening it on the first chunk of a run.
void feedAudio(Session& active)
{
    std::lock_guard<std::mutex> guard(active.lock);
    if (active.generation != streamGeneration) {
        // A seek happened: the stream's queue is from the old position.
        streamGeneration = active.generation;
        videoDecoder->reset();
        if (stream)
            stream->close();
        stream.reset();
        streamStarted = false;
        wallClock = false;
    }
    while (!active.pcm.empty()) {
        M::Pcm& chunk = active.pcm.front();
        if (!stream) {
            stream = audio->openStream(chunk.sampleRate, chunk.channels);
            if (!stream || !stream->open()) {
                Biscotti::Log::error("%s: no audio stream", kName);
                stream.reset();
                active.pcm.clear();
                active.pcmSeconds = 0;
                return;
            }
            streamBase = chunk.time;
            streamStarted = false;
        }
        size_t space = stream->space();
        if (!space)
            break;
        size_t frames = std::min<size_t>(space, chunk.frames);
        size_t taken = stream->write(chunk.samples.data(), frames);
        if (!taken)
            break;
        if (taken >= chunk.frames) {
            active.pcmSeconds -= static_cast<double>(chunk.frames) / chunk.sampleRate;
            active.pcm.pop_front();
        } else {
            chunk.samples.erase(chunk.samples.begin(), chunk.samples.begin() + static_cast<ptrdiff_t>(taken * chunk.channels));
            chunk.frames -= static_cast<uint32_t>(taken);
            chunk.time += static_cast<double>(taken) / chunk.sampleRate;
            active.pcmSeconds -= static_cast<double>(taken) / chunk.sampleRate;
            break;
        }
    }
    if (active.pcmSeconds < 0)
        active.pcmSeconds = 0;
}

// The lock stays held across decode(), so a seek's clear in the reader can't pull the sample away.
void feedVideo(Session& active)
{
    std::lock_guard<std::mutex> guard(active.lock);
    for (int count = 0; count < kDecodePerFrame; ++count) {
        if (active.video.empty())
            return;
        M::VideoDecoder::Result result = videoDecoder->decode(active.video.front());
        if (result == M::VideoDecoder::Result::Full || result == M::VideoDecoder::Result::NotNow)
            return;
        if (result == M::VideoDecoder::Result::Failed) {
            static bool said = false;
            if (!said) {
                Biscotti::Log::warning("%s: no video: %s", kName, videoDecoder->error().c_str());
                said = true;
            }
        }
        active.videoSeconds = std::max(0.0, active.videoSeconds - active.video.front().duration);
        active.video.pop_front();
    }
}

void updateClock(Session& active)
{
    bool audioDone;
    {
        std::lock_guard<std::mutex> guard(active.lock);
        audioDone = active.drained && active.pcm.empty();
    }
    if (stream && !wallClock) {
        bool ready = streamStarted;
        if (!streamStarted && !paused && (stream->queued() >= stream->rate() / 5 || audioDone)) {
            stream->play();
            streamStarted = true;
            ready = true;
        }
        if (ready) {
            position = streamBase + static_cast<double>(stream->played()) / stream->rate();
            if (audioDone && stream->queued() == 0) {
                wallClock = true;
                wallBase = position;
                wallStart = nowMs();
            }
        }
    } else if (!stream && !wallClock) {
        // No audio track, or none opened yet.
        bool hasAudio;
        {
            std::lock_guard<std::mutex> guard(active.lock);
            hasAudio = active.hasAudio;
        }
        if (active.opened && (!hasAudio || audioDone)) {
            wallClock = true;
            wallBase = position ? position : active.start;
            wallStart = nowMs();
            position = wallBase;
        }
    }
    if (wallClock) {
        if (!paused)
            position = wallBase + (nowMs() - wallStart) / 1000.0;
        else
            wallStart = nowMs();
    }
}

void checkLogs()
{
    unsigned shown = videoDecoder->shown();
    if (!firstFrameLogged && shown > shownBase) {
        Biscotti::Log::info("%s: first frame %.0f", kName, nowMs() - playStartMs);
        firstFrameLogged = true;
    }
    if (pendingSeek.active && shown > pendingSeek.shown) {
        Biscotti::Log::info("%s: seek %.3f %.3f %.0f", kName, pendingSeek.from, pendingSeek.to, nowMs() - pendingSeek.at);
        pendingSeek.active = false;
    }
}

void playFrame()
{
    Session& active = *session;
    std::string failure;
    bool opened;
    {
        std::lock_guard<std::mutex> guard(active.lock);
        failure = active.failure;
        opened = active.opened;
    }
    if (!failure.empty() && !opened) {
        Biscotti::Log::error("%s: open failed: %s", kName, failure.c_str());
        notice = "Could not open " + BiscottiPlayer::shortName(active.label, 40);
        stopPlaying("stop");
        return;
    }
    if (!suspended) {
        feedAudio(active);
        feedVideo(active);
        updateClock(active);
        videoDecoder->present(position);
        checkLogs();
    }

    bool eof, queuesEmpty;
    {
        std::lock_guard<std::mutex> guard(active.lock);
        eof = active.drained && opened;
        queuesEmpty = active.pcm.empty() && active.video.empty();
        if (eof && !failure.empty() && !ending)
            Biscotti::Log::warning("%s: read stopped: %s", kName, failure.c_str());
    }
    if (eof && queuesEmpty && wallClock && !ending) {
        videoDecoder->drain();
        ending = true;
    }
    if (ending && videoDecoder->waiting() == 0) {
        stopPlaying("end");
        return;
    }
}

void drawFrame()
{
    double now = nowMs();
    if (mode == Mode::List) {
        if (listDirty) {
            for (Side& side : sides)
                drawList(side);
            listDirty = false;
        }
        return;
    }
    bool show = paused || now < hudUntilMs;
    for (Side& side : sides)
        side.hud->setVisible(show);
    if (show && now - hudDrawnMs >= 100) {
        double duration = 0;
        {
            std::lock_guard<std::mutex> guard(session->lock);
            duration = session->duration;
        }
        for (Side& side : sides)
            drawHud(side, duration);
        hudDrawnMs = now;
    }
}

bool start()
{
    Biscotti::Log::info("%s: start", kName);
    wiiu_env_read((appDirectory + "/env.txt").c_str());
    if (const char* url = getenv("BISCOTTIPLAYER_URL"))
        urlSource = url;
    // The decoder sets its memory aside when it's made, so before the heap fills.
    videoDecoder = std::make_unique<M::VideoDecoder>();
    screen = std::make_unique<Biscotti::Screen>();
    if (!screen->start()) {
        Biscotti::Log::error("no screen, %s", screen->error());
        screen.reset();
        return false;
    }
    screen->present().setVideoSource(&videoDecoder->source());
    audio = std::make_unique<Biscotti::Audio>();
    if (!audio->start())
        Biscotti::Log::warning("%s: no audio: %s", kName, audio->error().c_str());
    input = std::make_unique<Biscotti::Input>(*screen);
    input->start();
    font = Biscotti::Font::system();
    Biscotti::Log::info("%s: video %s, font %s", kName, videoDecoder->hardware() ? "hardware" : "software", font ? "system" : "none");

    screen->setClearColor(Display::TV, 0x000000ff);
    screen->setClearColor(Display::GamePad, 0x000000ff);
    for (Side& side : sides) {
        int width = screen->width(side.display);
        int height = screen->height(side.display);
        side.scale = width / 854.0f;
        side.list = screen->addLayer(side.display, { 0, 0, width, height });
        int stripHeight = static_cast<int>(92 * side.scale);
        side.hud = screen->addLayer(side.display, { 0, height - stripHeight, width, stripHeight });
        if (!side.list || !side.hud) {
            Biscotti::Log::error("%s: no room for the layers", kName);
            return false;
        }
        int rows = static_cast<int>((height - 150 * side.scale) / (40 * side.scale));
        listView.rows = std::max(1, std::min(listView.rows, rows));
    }
    mkdir(mediaDirectory.c_str(), 0777);
    scan();
    showList();
    return true;
}

void frame()
{
    if (!screen)
        return;
    input->update();
    for (auto& event : input->events()) {
        if (event.kind == Biscotti::InputEvent::Kind::Press)
            handlePress(event.button);
    }
    audio->update();
    if (mode == Mode::Playing && session)
        playFrame();
    screen->beginFrame();
    drawFrame();
    screen->endFrame();
    ++frames;
}

void exitApp()
{
    Biscotti::Log::info("%s: exit after %u frames", kName, frames);
    if (stream)
        stream->close();
    stream.reset();
    session.reset();
    if (screen)
        screen->present().setVideoSource(nullptr);
    input.reset();
    audio.reset();
    videoDecoder.reset();
    font.reset();
    screen.reset();
}

} // namespace

int main()
{
    auto paths = Biscotti::storagePaths(kName);
    if (paths) {
        mkdir((paths->appDirectory.substr(0, paths->appDirectory.rfind('/'))).c_str(), 0777);
        mkdir(paths->appDirectory.c_str(), 0777);
        appDirectory = paths->appDirectory;
        mediaDirectory = appDirectory + "/media";
    }

    Biscotti::AppHooks hooks;
    hooks.start = start;
    hooks.frame = frame;
    hooks.suspend = [] {
        Biscotti::Log::info("%s: suspend", kName);
        suspended = true;
        if (audio)
            audio->suspend();
    };
    hooks.resume = [] {
        Biscotti::Log::info("%s: resume", kName);
        if (audio)
            audio->resume();
        suspended = false;
        // The decoder starts again at the next keyframe, so go back to a keyframe at the position
        // the clock stopped on.
        if (session && mode == Mode::Playing)
            requestSeek(position, true);
    };
    hooks.exit = exitApp;
    return Biscotti::App(kName, std::move(hooks), appDirectory).run();
}
