// netdemo: Biscotti::Net on a native app with no WebKit. At start it waits for the network and logs
// how long that took. With NETDEMO_URL in sd:/wiiu/netdemo/env.txt it then makes one GET of that
// URL, and with NETDEMO_DISCOVER_PORT it sends one discovery probe. Headers and bodies are never
// logged. Both screens show gray while it works, then green when everything it was asked for went
// through and red when something didn't. HOME exits.

#include "BiscottiApp.h"
#include "BiscottiNet.h"
#include "Screen.h"
#include "StoragePaths.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <string>
#include <sys/stat.h>
#include <thread>
#include <wiiucompat.h>

namespace {

using Present::Layout;
using Present::Rect;
using Present::Screen;

enum State { Working, Passed, Failed };

std::unique_ptr<Screen> screen;
std::string appDirectory;
std::atomic<int> state { Working };
std::atomic<bool> cancel { false };
std::thread worker;
int painted = -1;

double nowMs()
{
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

bool getUrl(const char* url)
{
    double began = nowMs();
    Biscotti::Net::GetOptions options;
    options.timeoutSeconds = 60;
    // The body is counted and dropped.
    options.onBody = [](const uint8_t*, size_t) { return true; };
    auto result = Biscotti::Net::get(url, options, cancel);
    double ms = nowMs() - began;
    Biscotti::Log::info("netdemo: get %d %llu %.0f", result.status, static_cast<unsigned long long>(result.bytes), ms);
    Biscotti::Log::info("netdemo: rcvbuf %d", result.receiveBuffer);
    Biscotti::Log::info("netdemo: tuning %s, %s", Biscotti::Net::tuning() ? "on" : "off", result.socketOptions.c_str());
    if (ms > 0)
        Biscotti::Log::info("netdemo: rate %.0f KB/s", static_cast<double>(result.bytes) / 1024.0 / (ms / 1000.0));
    if (!result.error.empty())
        Biscotti::Log::warning("netdemo: get error: %s", result.error.c_str());
    return result.ok();
}

// Reports who answered, not what they said.
bool discoverOnce(unsigned port)
{
    Biscotti::Discovery::Request request;
    request.port = static_cast<uint16_t>(port);
    const char* probe = getenv("NETDEMO_DISCOVER_PROBE");
    request.probe = probe && *probe ? probe : "who?";
    request.timeoutMs = 3000;
    request.intervalMs = 1000;
    double began = nowMs();
    auto result = Biscotti::Net::discover(request, cancel);
    Biscotti::Log::info("netdemo: discover %u answers in %.0f ms%s%s", static_cast<unsigned>(result.found.size()), nowMs() - began,
        result.error.empty() ? "" : ", error ", result.error.c_str());
    for (auto& found : result.found)
        Biscotti::Log::info("netdemo: found %s:%u", found.address.c_str(), static_cast<unsigned>(found.port));
    return !result.found.empty();
}

void work()
{
    unsigned waited = 0;
    bool up = Biscotti::Net::waitUp(20000, &waited);
    if (!up) {
        Biscotti::Log::error("netdemo: net down after %u ms", waited);
        state = Failed;
        return;
    }
    Biscotti::Log::info("netdemo: net up in %u ms", waited);
    bool ok = true;
    const char* url = getenv("NETDEMO_URL");
    if (url && *url)
        ok = getUrl(url) && ok;
    else
        Biscotti::Log::info("netdemo: no NETDEMO_URL, network state only");
    const char* port = getenv("NETDEMO_DISCOVER_PORT");
    if (port && atoi(port) > 0 && atoi(port) < 65536)
        ok = discoverOnce(static_cast<unsigned>(atoi(port))) && ok;
    Biscotti::Log::info(ok ? "netdemo: pass" : "netdemo: fail");
    state = ok ? Passed : Failed;
}

void paint(int shown)
{
    int width = screen->pageWidth();
    int height = screen->pageHeight();
    screen->lockPage();
    uint32_t* pixels = screen->pagePixels();
    int stride = screen->pageStride() / 4;
    uint32_t color = shown == Passed ? 0xff30a050 : shown == Failed ? 0xffc04020 : 0xff606060;
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x)
            pixels[y * stride + x] = color;
    }
    screen->unlockPage({ Rect { 0, 0, width, height } }, nullptr, 0);
    painted = shown;
}

} // namespace

int main()
{
    auto paths = Biscotti::storagePaths("netdemo");
    std::string logDirectory;
    if (paths) {
        mkdir((paths->appDirectory.substr(0, paths->appDirectory.rfind('/'))).c_str(), 0777);
        mkdir(paths->appDirectory.c_str(), 0777);
        logDirectory = paths->appDirectory;
        appDirectory = paths->appDirectory;
    }

    Biscotti::AppHooks hooks;
    hooks.start = [] {
        wiiu_env_read((appDirectory + "/env.txt").c_str());
        Biscotti::Log::info("netdemo: start");
        Rect whole { 0, 0, 1280, 720 };
        screen = std::make_unique<Screen>(Layout { whole, false }, Layout { whole, false });
        if (!screen->start()) {
            Biscotti::Log::error("no screen, %s", screen->error());
            screen.reset();
            return false;
        }
        worker = std::thread(work);
        return true;
    };
    hooks.frame = [] {
        if (!screen)
            return;
        int shown = state.load();
        if (shown != painted)
            paint(shown);
        screen->frame();
    };
    hooks.exit = [] {
        cancel = true;
        if (worker.joinable())
            worker.join();
        Biscotti::Log::info("netdemo: exit");
        screen.reset();
    };
    return Biscotti::App("netdemo", std::move(hooks), logDirectory).run();
}
