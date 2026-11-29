// TemplateWebApp: the page in data/web on the TV, mirrored on the GamePad, on the Biscotti engine.
// Biscotti::App runs ProcUI's loop on the main thread, which puts a frame up on both screens every
// vsync, and EngineThread.cpp's thread runs the engine.

#include "AppInfo.h"
#include "BootImage.h"
#include "BiscottiApp.h"
#include "BiscottiLog.h"
#include "EngineThread.h"
#include "GamePadInput.h"
#include "Heartbeat.h"
#include "Screen.h"
#include "StoragePaths.h"

#include <cstdlib>
#include <memory>
#include <wiiucompat.h>

int main(int, char**)
{
    Biscotti::App* loop = nullptr;
    std::unique_ptr<Present::Screen> screen;
    std::unique_ptr<Present::GamePadInput> input;
    std::unique_ptr<App::EngineThread> engine;
    Present::Heartbeat::Pulse mainPulse;
    bool videoSourceSet = false;

    Biscotti::AppHooks hooks;
    hooks.start = [&] {
        Biscotti::Log::info("%s %s", APP_NAME, App::kAppVersion);
        App::readEnvironment();
        // A fault on any thread writes its registers and stack to log.txt, and a main or engine loop
        // that stops gets a record there from the heartbeat's threads.
        wiiu_crash_context_start();
        Present::Heartbeat::startStallOnly();
        // The free space count can take seconds on a big card and holds up the card meanwhile, so it
        // only runs with LOG_SD_SPACE=1, from the SD card writer 60 s after the start. The call takes
        // no context: a call still waiting at the stop is dropped without running.
        if (Biscotti::freeSpaceLineAsked(getenv("LOG_SD_SPACE"))) {
            wiiu_writer_call_after("storage line", WIIU_SD_SPACE_DELAY_MS, [](void*) {
                if (wiiu_writer_stopping())
                    return;
                if (auto paths = Biscotti::storagePaths(APP_FOLDER))
                    Biscotti::Log::info("%s", Biscotti::describe(*paths, Biscotti::freeSpace(paths->appDirectory)).c_str());
            }, nullptr);
        }

        // The page fills the TV. The GamePad shows the same picture, fitted to its 854x480, unless
        // WEBAPP_GAMEPAD=off leaves it dark.
        bool mirror = App::gamePadMirrors();
        Present::Layout tv { Present::kWholeScreen, false };
        Present::Layout gamePad { mirror ? Present::kWholeScreen : Present::Rect { }, false };
        screen = std::make_unique<Present::Screen>(tv, gamePad);
        if (!screen->start()) {
            Biscotti::Log::error("no screen: %s", screen->error());
            return false;
        }
        // The wuhb's boot pictures as the first frame, before anything else starts.
        Present::showBootPictures(*screen);
        Biscotti::Log::info("TV %dx%d through GX2, GamePad %s", screen->pageWidth(), screen->pageHeight(),
            mirror ? "mirrors it, WEBAPP_GAMEPAD=off to leave it dark" : "dark, WEBAPP_GAMEPAD=off");
        // Read here at every frame so no press is lost while the engine thread is busy, with the
        // keyboard getting each sample first while it's up. It outlives the engine thread.
        input = std::make_unique<Present::GamePadInput>(screen.get());
        engine = std::make_unique<App::EngineThread>(*screen, *input, *loop);
        if (!engine->start()) {
            Biscotti::Log::error("couldn't start the engine thread");
            return false;
        }
        mainPulse = Present::Heartbeat::watch("Main", Present::Heartbeat::mainStallMs());
        return true;
    };
    hooks.frame = [&] {
        mainPulse.beat();
        // The players' pictures go in the video box once the engine thread has made them.
        if (!videoSourceSet) {
            if (auto* source = engine->videoSource()) {
                screen->setVideoSource(source);
                videoSourceSet = true;
            }
        }
        input->poll();
        screen->frame();
    };
    hooks.exit = [&] {
        // The screen lets go of the players' pictures before the engine thread ends the players.
        if (screen)
            screen->setVideoSource(nullptr);
        Present::Heartbeat::remove();
        bool stopped = !engine || engine->stop();
        Present::Heartbeat::stop();
        if (!stopped) {
            // The engine thread may still use these, so they stay for the rest of the process.
            (void)engine.release();
            (void)input.release();
            (void)screen.release();
            return;
        }
        engine.reset();
        input.reset();
        screen.reset();
    };

    Biscotti::App app(APP_FOLDER, hooks, App::kDataDir);
    loop = &app;
    return app.run();
}
