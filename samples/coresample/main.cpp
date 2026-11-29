// coresample: a native app on Biscotti::App with no View. It clears both screens to a color through
// Screen, changes the color on A, and logs its start, suspend, resume and exit, to the system log
// and to sd:/wiiu/coresample/log.txt, where the log puts "coresample: " in front of each line.

#include "BiscottiApp.h"
#include "Screen.h"
#include "StoragePaths.h"

#include <cstdint>
#include <memory>
#include <sys/stat.h>
#include <vpad/input.h>

namespace {

using Present::Layout;
using Present::Rect;
using Present::Screen;

// ARGB, the page's format.
constexpr uint32_t kColors[] = { 0xff2060c0, 0xffc04020, 0xff30a050, 0xffe0b030 };
constexpr unsigned kColorCount = sizeof(kColors) / sizeof(kColors[0]);

std::unique_ptr<Screen> screen;
unsigned color = 0;
bool painted = false;

void paint()
{
    int width = screen->pageWidth();
    int height = screen->pageHeight();
    screen->lockPage();
    uint32_t* pixels = screen->pagePixels();
    int stride = screen->pageStride() / 4;
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x)
            pixels[y * stride + x] = kColors[color];
    }
    screen->unlockPage({ Rect { 0, 0, width, height } }, nullptr, 0);
    painted = true;
}

bool pressedA()
{
    VPADStatus status;
    VPADReadError error = VPAD_READ_SUCCESS;
    if (VPADRead(VPAD_CHAN_0, &status, 1, &error) != 1 || error != VPAD_READ_SUCCESS)
        return false;
    return status.trigger & VPAD_BUTTON_A;
}

} // namespace

int main()
{
    auto paths = Biscotti::storagePaths("coresample");
    std::string logDirectory;
    if (paths) {
        mkdir((paths->appDirectory.substr(0, paths->appDirectory.rfind('/'))).c_str(), 0777);
        mkdir(paths->appDirectory.c_str(), 0777);
        logDirectory = paths->appDirectory;
    }

    Biscotti::AppHooks hooks;
    hooks.start = [] {
        Biscotti::Log::info("start");
        // The page fills each screen, scaled to fit, so one picture clears both.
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
        if (pressedA()) {
            color = (color + 1) % kColorCount;
            painted = false;
            Biscotti::Log::info("color %u", color);
        }
        if (!painted)
            paint();
        screen->frame();
    };
    hooks.suspend = [] { Biscotti::Log::info("suspend"); };
    hooks.resume = [] { Biscotti::Log::info("resume"); };
    hooks.exit = [] {
        Biscotti::Log::info("exit");
        screen.reset();
    };
    return Biscotti::App("coresample", std::move(hooks), logDirectory).run();
}
