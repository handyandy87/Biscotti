// "Hello" on the TV and the GamePad, drawn with Biscotti2D. A on any controller changes its color.
// The log gets start, each A, suspend, resume and exit, in the system log and
// sd:/wiiu/<app>/log.txt.

#include "AppInfo.h"
#include "BiscottiApp.h"
#include "BiscottiInput.h"
#include "BiscottiScreen.h"
#include "StoragePaths.h"

#include <memory>
#include <sys/stat.h>

namespace {

constexpr Biscotti::Color kColors[] = { 0x3070c0ff, 0xc04830ff, 0x30a050ff, 0xd0a030ff };
std::unique_ptr<Biscotti::Screen> screen;
std::unique_ptr<Biscotti::Input> input;
std::shared_ptr<Biscotti::Font> font;
Biscotti::Layer* layers[2] { };
unsigned presses = 0;

void draw()
{
    for (Biscotti::Layer* layer : layers) {
        Biscotti::Canvas& canvas = layer->canvas();
        Biscotti::Box box = layer->box();
        float size = box.height / 5.0f;
        canvas.clear();
        canvas.fillRoundRect(box.width / 4.0f, box.height / 4.0f, box.width / 2.0f, box.height / 2.0f, size / 2, kColors[presses % 4]);
        // No system font means no text, and the box still shows the color.
        if (!font)
            continue;
        Biscotti::TextSize text = canvas.measure(*font, "Hello", size);
        canvas.text(*font, "Hello", (box.width - text.width) / 2, (box.height - text.height) / 2, size, 0xffffffff);
    }
}

bool start()
{
    Biscotti::Log::info("start %s", App::kAppVersion);
    screen = std::make_unique<Biscotti::Screen>();
    if (!screen->start()) {
        Biscotti::Log::error("no screen, %s", screen->error());
        screen.reset();
        return false;
    }
    input = std::make_unique<Biscotti::Input>(*screen);
    input->start();
    font = Biscotti::Font::system();
    Biscotti::Log::info("font %s", font ? "system" : "none");
    int side = 0;
    for (Biscotti::Display display : { Biscotti::Display::TV, Biscotti::Display::GamePad }) {
        screen->setClearColor(display, 0x101820ff);
        layers[side] = screen->addLayer(display, { 0, 0, screen->width(display), screen->height(display) });
        if (!layers[side++])
            return false;
    }
    draw();
    return true;
}

void frame()
{
    if (!screen)
        return;
    input->update();
    for (const Biscotti::InputEvent& event : input->events()) {
        if (event.kind == Biscotti::InputEvent::Kind::Press && event.button == Biscotti::Button::A) {
            Biscotti::Log::info("A %u from slot %d", ++presses, event.slot);
            draw();
        }
    }
    screen->beginFrame();
    screen->endFrame();
}

} // namespace

int main()
{
    std::string appDirectory;
    if (auto paths = Biscotti::storagePaths(APP_FOLDER)) {
        mkdir(paths->appDirectory.substr(0, paths->appDirectory.rfind('/')).c_str(), 0777);
        mkdir(paths->appDirectory.c_str(), 0777);
        appDirectory = paths->appDirectory;
        wiiu_env_read(paths->contentEnvFile.c_str());
        wiiu_env_read(paths->envFile.c_str());
    }

    Biscotti::AppHooks hooks;
    hooks.start = start;
    hooks.frame = frame;
    hooks.suspend = [] { Biscotti::Log::info("suspend"); };
    hooks.resume = [] { Biscotti::Log::info("resume"); };
    hooks.exit = [] {
        Biscotti::Log::info("exit after %u presses", presses);
        input.reset();
        layers[0] = layers[1] = nullptr;
        screen.reset();
        font.reset();
    };
    return Biscotti::App(APP_FOLDER, std::move(hooks), appDirectory).run();
}
