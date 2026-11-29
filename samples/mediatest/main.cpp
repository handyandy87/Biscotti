// mediatest: Biscotti::Media on a native app with no WebKit. At start it opens
// sd:/wiiu/mediatest/clip.mp4, reads batches of samples, decodes the audio and logs the tracks, the
// counts and a checksum of the PCM, then clears both screens green when it all read and red when it
// didn't. Video samples are counted, not decoded. HOME exits.

#include "BiscottiApp.h"
#include "BiscottiMedia.h"
#include "ClipRead.h"
#include "Screen.h"
#include "StoragePaths.h"

#include <cstdint>
#include <memory>
#include <string>
#include <sys/stat.h>
#include <vector>

namespace {

using Present::Layout;
using Present::Rect;
using Present::Screen;

std::unique_ptr<Screen> screen;
std::string clipPath;
bool passed = false;
bool painted = false;

using Reader = MediaTest::ClipRead<Biscotti::Media::File, Biscotti::Media::AudioDecoder>;
std::unique_ptr<Reader> reader;
bool readStarted = false;
bool readDone = false;

void readBatch()
{
    if (!readStarted) {
        readStarted = true;
        reader = std::make_unique<Reader>();
        if (!reader->file.open(clipPath)) {
            Biscotti::Log::error("open failed: %s", reader->file.error().c_str());
            reader.reset();
            readDone = true;
            return;
        }
        Biscotti::Log::info("tracks: %s, %.3f s", reader->file.describe().c_str(), reader->file.duration());
    }
    if (!reader->step(8))
        return;
    passed = reader->passed();
    Biscotti::Log::info("video %llu samples, %llu keyframes", static_cast<unsigned long long>(reader->videoSamples),
        static_cast<unsigned long long>(reader->keyframes));
    Biscotti::Log::info("audio %llu samples, %llu failed, %llu PCM frames at %u Hz, %u ch, checksum %08x",
        static_cast<unsigned long long>(reader->audioSamples), static_cast<unsigned long long>(reader->failed),
        static_cast<unsigned long long>(reader->frames), reader->rate, reader->channels, reader->checksum);
    Biscotti::Log::info(passed ? "pass" : "fail");
    reader.reset();
    readDone = true;
}

void paint()
{
    int width = screen->pageWidth();
    int height = screen->pageHeight();
    screen->lockPage();
    uint32_t* pixels = screen->pagePixels();
    int stride = screen->pageStride() / 4;
    uint32_t color = passed ? 0xff30a050 : 0xffc04020;
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x)
            pixels[y * stride + x] = color;
    }
    screen->unlockPage({ Rect { 0, 0, width, height } }, nullptr, 0);
    painted = true;
}

} // namespace

int main()
{
    auto paths = Biscotti::storagePaths("mediatest");
    std::string logDirectory;
    if (paths) {
        mkdir((paths->appDirectory.substr(0, paths->appDirectory.rfind('/'))).c_str(), 0777);
        mkdir(paths->appDirectory.c_str(), 0777);
        logDirectory = paths->appDirectory;
        clipPath = paths->appDirectory + "/clip.mp4";
    }

    Biscotti::AppHooks hooks;
    hooks.start = [] {
        Biscotti::Log::info("start, reading %s", clipPath.c_str());
        Rect whole { 0, 0, 1280, 720 };
        screen = std::make_unique<Screen>(Layout { whole, false }, Layout { whole, false });
        if (!screen->start()) {
            Biscotti::Log::error("no screen, %s", screen->error());
            screen.reset();
            return false;
        }
        return true;
    };
    hooks.frame = [] {
        if (!screen)
            return;
        if (!readDone)
            readBatch();
        if (readDone && !painted)
            paint();
        screen->frame();
    };
    hooks.exit = [] {
        Biscotti::Log::info("exit");
        if (reader)
            reader->cancel();
        reader.reset();
        screen.reset();
    };
    return Biscotti::App("mediatest", std::move(hooks), logDirectory).run();
}
