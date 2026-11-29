// draw2d: Biscotti2D on both screens. Each screen gets a scene layer drawn once (shapes, a PNG from the
// content folder and the same bytes from memory, text at three sizes with measured underlines, and a
// clipped corner), a box layer that follows GamePad touch and the left stick, and a line of text
// redrawn once a second with the frame time, which only uploads its own rows. The log gets
// "frame <n> <ms> draw <ms>" once a second: the frames so far, the mean milliseconds from one frame
// to the next, and the mean milliseconds of drawing before each frame goes to the GPU. With shots.txt
// in sd:/wiiu/draw2d/, it writes both screens there as PNGs at the 120th frame.

#include "BiscottiApp.h"
#include "BiscottiScreen.h"
#include "Screen.h"
#include "StoragePaths.h"

#include <algorithm>
#include <coreinit/time.h>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <string>
#include <sys/stat.h>
#include <vector>
#include <vpad/input.h>

namespace {

using Biscotti::Box;
using Biscotti::Display;

const char* const kImagePath = "/vol/content/wheel.png";

struct Side {
    Display display;
    Biscotti::Layer* scene { nullptr };
    Biscotti::Layer* box { nullptr };
    Biscotti::Layer* status { nullptr };
    float scale { 1 };
};

std::unique_ptr<Biscotti::Screen> screen;
std::shared_ptr<Biscotti::Font> font;
std::unique_ptr<Biscotti::Image> fileImage;
std::unique_ptr<Biscotti::Image> memoryImage;
Side sides[2] { { Display::TV }, { Display::GamePad } };

constexpr int kBoxSize = 72;
// Where the box's middle is, in the GamePad's 854x480.
float boxX = 427;
float boxY = 300;

unsigned frames = 0;
unsigned secondFrames = 0;
double secondDrawMs = 0;
OSTime secondStart = 0;

std::string appDirectory;
// With shots.txt in the app's folder, the 120th frame on each screen gets read back and written
// there as tv.png and gamepad.png, which is how Cemu runs take screenshots.
constexpr unsigned kShotFrame = 120;

void takeShots()
{
    struct stat info;
    if (appDirectory.empty() || stat((appDirectory + "/shots.txt").c_str(), &info))
        return;
    for (bool tv : { true, false }) {
        std::vector<uint32_t> pixels;
        int width = 0;
        if (!screen->present().readBack(tv, pixels, width) || width <= 0) {
            Biscotti::Log::info("shot %s none", tv ? "tv" : "gamepad");
            continue;
        }
        int height = static_cast<int>(pixels.size()) / width;
        // 0xRRGGBBAA to cairo's 0xAARRGGBB, opaque.
        for (uint32_t& word : pixels)
            word = 0xff000000 | word >> 8;
        Biscotti::Canvas canvas(pixels.data(), width, height, width * 4);
        std::string path = appDirectory + (tv ? "/tv.png" : "/gamepad.png");
        Biscotti::Log::info("shot %s %dx%d %s", tv ? "tv" : "gamepad", width, height, canvas.savePng(path) ? "saved" : "not saved");
    }
}

std::vector<uint8_t> readFile(const char* path)
{
    std::vector<uint8_t> bytes;
    FILE* file = fopen(path, "rb");
    if (!file)
        return bytes;
    uint8_t chunk[4096];
    size_t read;
    while ((read = fread(chunk, 1, sizeof(chunk), file)) > 0)
        bytes.insert(bytes.end(), chunk, chunk + read);
    fclose(file);
    return bytes;
}

void drawText(Biscotti::Canvas& canvas, const std::string& text, float x, float y, float size, Biscotti::Color color)
{
    if (font)
        canvas.text(*font, text, x, y, size, color);
}

void drawScene(Side& side)
{
    Biscotti::Canvas& canvas = side.scene->canvas();
    float s = side.scale;
    float width = canvas.width();
    const bool tv = side.display == Display::TV;

    // A title with an underline as wide as the text measures.
    float titleSize = 40 * s;
    std::string title = tv ? "Biscotti2D on the TV" : "Biscotti2D on the GamePad";
    drawText(canvas, title, 32 * s, 24 * s, titleSize, 0xf0f0f0ff);
    if (font) {
        Biscotti::TextSize measured = canvas.measure(*font, title, titleSize);
        canvas.line(32 * s, 24 * s + measured.height + 4 * s, 32 * s + measured.width, 24 * s + measured.height + 4 * s, 3 * s, 0x40a0ffff);
    }

    // Shapes.
    float top = 110 * s;
    canvas.fillRect(32 * s, top, 120 * s, 80 * s, 0xe04040ff);
    canvas.strokeRect(172 * s, top, 120 * s, 80 * s, 4 * s, 0xf0c040ff);
    canvas.fillRoundRect(312 * s, top, 120 * s, 80 * s, 18 * s, 0x40c070ff);
    canvas.strokeRoundRect(452 * s, top, 120 * s, 80 * s, 18 * s, 3 * s, 0xb070f0ff);
    for (int i = 0; i <= 8; ++i)
        canvas.line(592 * s, top + 80 * s, 592 * s + i * 15 * s, top, 1.5f * s, 0xffffffc0);

    // The PNG at its own size from the file, and the same bytes from memory, scaled and half see-through.
    float imageTop = 220 * s;
    if (fileImage)
        canvas.image(*fileImage, 32 * s, imageTop, 128 * s, 128 * s);
    if (memoryImage)
        canvas.image(*memoryImage, 180 * s, imageTop + 32 * s, 64 * s, 64 * s, 0.5f);

    // Text at three sizes, each with its measured width after it.
    float textLeft = 270 * s;
    float y = imageTop;
    for (float size : { 16.0f, 24.0f, 32.0f }) {
        std::string line = "Text at " + std::to_string(static_cast<int>(size)) + " px";
        float px = size * s;
        drawText(canvas, line, textLeft, y, px, 0xffffffff);
        if (font) {
            Biscotti::TextSize measured = canvas.measure(*font, line, px);
            char width[32];
            snprintf(width, sizeof(width), "%.0f wide", measured.width);
            drawText(canvas, width, textLeft + measured.width + 12 * s, y, px, 0x90a0b0ff);
            y += measured.height + 6 * s;
        } else {
            y += px * 1.3f;
        }
    }

    // A clip: a round rect and text that run past a box get cut at its edge.
    Box clip { static_cast<int>(width - 260 * s), static_cast<int>(220 * s), static_cast<int>(200 * s), static_cast<int>(110 * s) };
    canvas.pushClip(clip);
    canvas.fillRoundRect(clip.x - 40 * s, clip.y + 30 * s, 300 * s, 120 * s, 40 * s, 0x3070c0ff);
    drawText(canvas, "Clipped at the box's edge", clip.x + 10 * s, clip.y + 6 * s, 28 * s, 0xffe080ff);
    canvas.popClip();
    canvas.strokeRect(clip.x - 0.5f, clip.y - 0.5f, clip.width + 1, clip.height + 1, 1, 0xffffff80);

    drawText(canvas, tv ? "Move the box with the left stick" : "Touch or use the left stick to move the box", 32 * s, canvas.height() - 48 * s, 20 * s,
        0xc0c8d0ff);
}

void drawBox(Side& side)
{
    Biscotti::Canvas& canvas = side.box->canvas();
    float size = canvas.width();
    canvas.clear();
    canvas.fillRoundRect(2, 2, size - 4, size - 4, size / 5, 0xffa020e0);
    canvas.strokeRoundRect(2, 2, size - 4, size - 4, size / 5, 3, 0xffffffff);
    if (font) {
        Biscotti::TextSize measured = canvas.measure(*font, "2D", size / 3);
        canvas.text(*font, "2D", (size - measured.width) / 2, (size - measured.height) / 2, size / 3, 0x202020ff);
    }
}

void drawStatus(Side& side, const std::string& text)
{
    Biscotti::Canvas& canvas = side.status->canvas();
    canvas.clear(0x00000080);
    drawText(canvas, text, 8 * side.scale, 6 * side.scale, 22 * side.scale, 0x80ff80ff);
}

void placeBoxes()
{
    for (Side& side : sides) {
        float scale = side.display == Display::TV ? screen->width(Display::TV) / 854.0f : 1;
        int size = side.box->box().width;
        side.box->moveTo(static_cast<int>(boxX * scale) - size / 2, static_cast<int>(boxY * scale) - size / 2);
    }
}

void readInput()
{
    VPADStatus status;
    VPADReadError error = VPAD_READ_SUCCESS;
    if (VPADRead(VPAD_CHAN_0, &status, 1, &error) != 1 || error != VPAD_READ_SUCCESS)
        return;
    VPADTouchData touch;
    VPADGetTPCalibratedPointEx(VPAD_CHAN_0, VPAD_TP_854X480, &touch, &status.tpNormal);
    if (touch.touched && touch.validity == VPAD_VALID) {
        boxX = touch.x;
        boxY = touch.y;
    }
    // Full tilt crosses the GamePad's width in about a second.
    boxX += status.leftStick.x * 14;
    boxY -= status.leftStick.y * 14;
    boxX = std::max(0.0f, std::min(boxX, 854.0f));
    boxY = std::max(0.0f, std::min(boxY, 480.0f));
}

bool start()
{
    Biscotti::Log::info("start");
    screen = std::make_unique<Biscotti::Screen>();
    if (!screen->start()) {
        Biscotti::Log::error("no screen, %s", screen->error());
        screen.reset();
        return false;
    }
    font = Biscotti::Font::system();
    Biscotti::Log::info("font %s", font ? "system" : "none, text left out");
    fileImage = Biscotti::Image::fromFile(kImagePath);
    std::vector<uint8_t> bytes = readFile(kImagePath);
    memoryImage = Biscotti::Image::fromMemory(bytes.data(), bytes.size());
    Biscotti::Log::info("image file %s, memory %s", fileImage ? "ok" : "none", memoryImage ? "ok" : "none");

    screen->setClearColor(Display::TV, 0x1c2430ff);
    screen->setClearColor(Display::GamePad, 0x24301cff);
    for (Side& side : sides) {
        int width = screen->width(side.display);
        int height = screen->height(side.display);
        side.scale = width / 854.0f;
        side.scene = screen->addLayer(side.display, { 0, 0, width, height });
        int boxSize = static_cast<int>(kBoxSize * side.scale);
        side.box = screen->addLayer(side.display, { 0, 0, boxSize, boxSize });
        side.status = screen->addLayer(side.display, { width - static_cast<int>(300 * side.scale), height - static_cast<int>(44 * side.scale),
                                                         static_cast<int>(290 * side.scale), static_cast<int>(36 * side.scale) });
        if (!side.scene || !side.box || !side.status) {
            Biscotti::Log::error("no room for the layers");
            return false;
        }
        drawScene(side);
        drawBox(side);
        drawStatus(side, "starting");
        Biscotti::Log::info("%s %dx%d", side.display == Display::TV ? "tv" : "gamepad", width, height);
    }
    placeBoxes();
    secondStart = OSGetSystemTime();
    return true;
}

void frame()
{
    if (!screen)
        return;
    if (frames == kShotFrame)
        takeShots();
    screen->beginFrame();
    readInput();
    placeBoxes();
    OSTime now = OSGetSystemTime();
    double elapsed = OSTicksToMicroseconds(now - secondStart) / 1000.0;
    if (elapsed >= 1000 && secondFrames) {
        double frameMs = elapsed / secondFrames;
        double drawMs = secondDrawMs / secondFrames;
        Biscotti::Log::info("frame %u %.2f draw %.2f", frames, frameMs, drawMs);
        char line[64];
        snprintf(line, sizeof(line), "frame %u  %.2f ms", frames, frameMs);
        for (Side& side : sides)
            drawStatus(side, line);
        secondStart = now;
        secondFrames = 0;
        secondDrawMs = 0;
    }
    screen->endFrame();
    ++frames;
    ++secondFrames;
    secondDrawMs += screen->drawMs();
}

} // namespace

int main()
{
    auto paths = Biscotti::storagePaths("draw2d");
    if (paths) {
        mkdir((paths->appDirectory.substr(0, paths->appDirectory.rfind('/'))).c_str(), 0777);
        mkdir(paths->appDirectory.c_str(), 0777);
        appDirectory = paths->appDirectory;
    }

    Biscotti::AppHooks hooks;
    hooks.start = start;
    hooks.frame = frame;
    hooks.suspend = [] { Biscotti::Log::info("suspend"); };
    hooks.resume = [] { Biscotti::Log::info("resume"); };
    hooks.exit = [] {
        Biscotti::Log::info("exit after %u frames", frames);
        fileImage.reset();
        memoryImage.reset();
        screen.reset();
        font.reset();
    };
    return Biscotti::App("draw2d", std::move(hooks), appDirectory).run();
}
