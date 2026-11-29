// inputdemo: Biscotti::Input on both screens. The TV has one card for each slot, four remotes and
// the GamePad: the kind, the buttons held, both sticks, the battery or the touch and the pointer.
// The GamePad has the last events, the keyboard's last answer and a dot under the finger. X opens
// the system keyboard and the log gets the length of what comes back, never the text. Y buzzes: a
// remote buzzes itself, and the GamePad's Y buzzes every remote.
//
// The log, with "inputdemo: " in front of each line:
//   connect <slot> <kind>, disconnect <slot>
//   press <slot> <button>, release <slot> <button>
//   tap <x> <y>, long press <x> <y>, drag begin, drag end
//   keyboard ask, keyboard ok <n> characters, keyboard cancel
//   rumble <slot> sent or refused

#include "BiscottiApp.h"
#include "BiscottiInput.h"
#include "BiscottiScreen.h"
#include "StoragePaths.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <deque>
#include <memory>
#include <string>
#include <sys/stat.h>

namespace {

namespace Button = Biscotti::Button;
using Biscotti::Controller;
using Biscotti::ControllerState;
using Biscotti::Display;
using Biscotti::InputEvent;

constexpr float kCardWidth = 244;
constexpr float kCardHeight = 330;
constexpr size_t kLogLines = 12;

struct Card {
    Biscotti::Layer* layer { nullptr };
    // What was drawn, so a card is drawn again only when something it shows has changed.
    ControllerState drawn;
    bool drawnOnce { false };
};

std::unique_ptr<Biscotti::Screen> screen;
std::unique_ptr<Biscotti::Input> input;
std::shared_ptr<Biscotti::Font> font;
Card tvCards[Biscotti::kInputSlots];
Card padCard;
Biscotti::Layer* logLayer = nullptr;
Biscotti::Layer* touchLayer = nullptr;
std::deque<std::string> logLines;
bool logChanged = true;
std::string keyboardLine = "keyboard: X opens it";
bool keyboardAsked = false;

bool same(const ControllerState& a, const ControllerState& b)
{
    return a.kind == b.kind && a.reconnecting == b.reconnecting && a.buttons == b.buttons && a.left.x == b.left.x
        && a.left.y == b.left.y && a.right.x == b.right.x && a.right.y == b.right.y && a.touch.down == b.touch.down
        && a.touch.x == b.touch.x && a.touch.y == b.touch.y && a.pointer.shown == b.pointer.shown
        && a.pointer.x == b.pointer.x && a.pointer.y == b.pointer.y && a.battery == b.battery && a.charging == b.charging;
}

void text(Biscotti::Canvas& canvas, const std::string& line, float x, float y, float size, Biscotti::Color color)
{
    if (font)
        canvas.text(*font, line, x, y, size, color);
}

Biscotti::Color kindColor(Controller kind)
{
    switch (kind) {
    case Controller::GamePad:
        return 0x40a0ffff;
    case Controller::Remote:
        return 0x40c070ff;
    case Controller::Pro:
        return 0xf0a040ff;
    case Controller::None:
        break;
    }
    return 0x606870ff;
}

void drawStick(Biscotti::Canvas& canvas, float x, float y, const Biscotti::Stick& stick, bool live)
{
    constexpr float size = 80;
    canvas.strokeRoundRect(x, y, size, size, 8, 2, live ? 0xc0c8d0ff : 0x505860ff);
    canvas.line(x + size / 2, y + 6, x + size / 2, y + size - 6, 1, 0x404850ff);
    canvas.line(x + 6, y + size / 2, x + size - 6, y + size / 2, 1, 0x404850ff);
    float dotX = x + size / 2 + stick.x * (size / 2 - 8);
    float dotY = y + size / 2 - stick.y * (size / 2 - 8);
    canvas.fillRoundRect(dotX - 6, dotY - 6, 12, 12, 6, live ? 0xffffffff : 0x707880ff);
}

void drawCard(Card& card, int slot, const ControllerState& state)
{
    Biscotti::Canvas& canvas = card.layer->canvas();
    canvas.clear();
    bool present = state.connected();
    canvas.fillRoundRect(0, 0, kCardWidth, kCardHeight, 14, 0x2a3340ff);
    canvas.strokeRoundRect(1, 1, kCardWidth - 2, kCardHeight - 2, 14, 3, kindColor(state.kind));

    std::string title = std::string("Slot ") + std::to_string(slot) + "  " + (present ? Biscotti::controllerName(state.kind) : "empty");
    text(canvas, title, 14, 10, 22, present ? 0xf0f0f0ff : 0x909aa4ff);

    static const struct {
        uint32_t button;
        const char* label;
    } chips[] = {
        { Button::A, "A" }, { Button::B, "B" }, { Button::X, "X" }, { Button::Y, "Y" },
        { Button::L, "L" }, { Button::R, "R" }, { Button::ZL, "ZL" }, { Button::ZR, "ZR" },
        { Button::Plus, "+" }, { Button::Minus, "-" }, { Button::Up, "Up" }, { Button::Down, "Dn" },
        { Button::Left, "Lf" }, { Button::Right, "Rt" }, { Button::StickL, "SL" }, { Button::StickR, "SR" },
        { Button::One, "1" }, { Button::Two, "2" },
    };
    for (size_t i = 0; i < sizeof(chips) / sizeof(chips[0]); ++i) {
        float x = 14 + (i % 4) * 56;
        float y = 48 + (i / 4) * 32;
        bool lit = state.held(chips[i].button);
        canvas.fillRoundRect(x, y, 50, 26, 6, lit ? kindColor(state.kind) : 0x38424eff);
        text(canvas, chips[i].label, x + 8, y + 2, 18, lit ? 0x101418ff : 0x98a2acff);
    }

    drawStick(canvas, 14, 218, state.left, present);
    drawStick(canvas, 110, 218, state.right, present);

    char line[64] = "";
    if (state.kind == Controller::GamePad)
        snprintf(line, sizeof(line), state.touch.down ? "touch %d,%d" : "no touch", state.touch.x, state.touch.y);
    else if (state.reconnecting)
        snprintf(line, sizeof(line), "reconnecting");
    else if (state.kind == Controller::Remote && state.pointer.shown)
        snprintf(line, sizeof(line), "pointer %.2f %.2f", state.pointer.x, state.pointer.y);
    else if (present)
        snprintf(line, sizeof(line), "no pointer");
    text(canvas, line, 14, 302, 18, 0xc0c8d0ff);
    if (state.battery >= 0 && present && state.kind != Controller::GamePad) {
        for (int bar = 0; bar < 4; ++bar)
            canvas.fillRect(190 + bar * 10, 304, 8, 14, bar < state.battery ? (state.charging ? 0xf0d040ff : 0x40c070ff) : 0x404850ff);
    }
    card.drawn = state;
    card.drawnOnce = true;
}

void drawLog()
{
    Biscotti::Canvas& canvas = logLayer->canvas();
    canvas.clear();
    float y = 4;
    for (auto& line : logLines) {
        text(canvas, line, 4, y, 22, 0xd8dee4ff);
        y += 26;
    }
    text(canvas, keyboardLine, 4, 12 * 26 + 8, 22, 0xf0c040ff);
    logChanged = false;
}

void note(const std::string& line)
{
    logLines.push_back(line);
    while (logLines.size() > kLogLines)
        logLines.pop_front();
    logChanged = true;
}

// Characters, not bytes: the continuation bytes of UTF-8 don't count.
int characters(const std::string& utf8)
{
    int count = 0;
    for (unsigned char byte : utf8) {
        if ((byte & 0xc0) != 0x80)
            ++count;
    }
    return count;
}

void handle(const InputEvent& event)
{
    char line[96];
    switch (event.kind) {
    case InputEvent::Kind::Connect:
        Biscotti::Log::info("connect %d %s", event.slot, Biscotti::controllerName(event.controller));
        snprintf(line, sizeof(line), "connect %d %s", event.slot, Biscotti::controllerName(event.controller));
        note(line);
        break;
    case InputEvent::Kind::Disconnect:
        Biscotti::Log::info("disconnect %d", event.slot);
        snprintf(line, sizeof(line), "disconnect %d", event.slot);
        note(line);
        break;
    case InputEvent::Kind::Press:
        Biscotti::Log::info("press %d %s", event.slot, Biscotti::buttonName(event.button));
        snprintf(line, sizeof(line), "press %d %s", event.slot, Biscotti::buttonName(event.button));
        note(line);
        if (event.button == Button::X && !input->keyboardShown() && !keyboardAsked) {
            Biscotti::Input::KeyboardRequest request;
            request.hint = "Type something";
            request.maxLength = 32;
            input->showKeyboard(request);
            keyboardAsked = true;
            keyboardLine = "keyboard: up";
            Biscotti::Log::info("keyboard ask");
        }
        if (event.button == Button::Y) {
            // A remote buzzes itself, the GamePad's Y buzzes every remote.
            for (int slot = 0; slot < Biscotti::kRemoteSlots; ++slot) {
                if (event.slot != Biscotti::kGamePadSlot && slot != event.slot)
                    continue;
                if (input->controller(slot).kind != Controller::Remote)
                    continue;
                bool sent = input->rumble(slot, event.slot == Biscotti::kGamePadSlot ? Biscotti::Rumble::Error : Biscotti::Rumble::Select);
                Biscotti::Log::info("rumble %d %s", slot, sent ? "sent" : "refused");
            }
        }
        break;
    case InputEvent::Kind::Release:
        Biscotti::Log::info("release %d %s", event.slot, Biscotti::buttonName(event.button));
        break;
    case InputEvent::Kind::Tap:
        Biscotti::Log::info("tap %d %d%s", event.x, event.y, event.second ? " second" : "");
        snprintf(line, sizeof(line), "tap %d %d%s", event.x, event.y, event.second ? " second" : "");
        note(line);
        break;
    case InputEvent::Kind::LongPress:
        Biscotti::Log::info("long press %d %d", event.x, event.y);
        snprintf(line, sizeof(line), "long press %d %d", event.x, event.y);
        note(line);
        break;
    case InputEvent::Kind::Drag:
        if (event.phase == InputEvent::Phase::Began) {
            Biscotti::Log::info("drag begin");
            note("drag begin");
        } else if (event.phase == InputEvent::Phase::Ended) {
            Biscotti::Log::info("drag end");
            note("drag end");
        }
        break;
    case InputEvent::Kind::TouchDown:
    case InputEvent::Kind::TouchMove:
    case InputEvent::Kind::TouchUp:
        break;
    }
}

void takeKeyboardAnswer()
{
    if (!keyboardAsked)
        return;
    std::string typed;
    switch (input->keyboardAnswer(typed)) {
    case Biscotti::Input::KeyboardAnswer::Ok: {
        int length = characters(typed);
        Biscotti::Log::info("keyboard ok %d characters", length);
        keyboardLine = "keyboard: ok, " + std::to_string(length) + " characters";
        keyboardAsked = false;
        break;
    }
    case Biscotti::Input::KeyboardAnswer::Cancel:
        Biscotti::Log::info("keyboard cancel");
        keyboardLine = "keyboard: canceled";
        keyboardAsked = false;
        break;
    case Biscotti::Input::KeyboardAnswer::None:
        return;
    }
    // What was typed isn't kept or shown.
    typed.assign(typed.size(), '\0');
    logChanged = true;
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
    input = std::make_unique<Biscotti::Input>(*screen);
    bool remotes = input->start();
    Biscotti::Log::info("remotes %s", remotes ? "on" : "off");

    screen->setClearColor(Display::TV, 0x161c24ff);
    screen->setClearColor(Display::GamePad, 0x1c2430ff);

    // The TV: a card a slot across, with margins of 10, centered in the 1280 width, and the title above.
    int tvWidth = screen->width(Display::TV);
    float scaleTv = tvWidth / 1280.0f;
    Biscotti::Layer* title = screen->addLayer(Display::TV, { 0, 0, tvWidth, static_cast<int>(70 * scaleTv) });
    if (title) {
        text(title->canvas(), "Biscotti::Input", 28 * scaleTv, 16 * scaleTv, 40 * scaleTv, 0xf0f0f0ff);
        text(title->canvas(), "slots 0 to 3 are the remotes, 4 is the GamePad", 340 * scaleTv, 28 * scaleTv, 24 * scaleTv, 0x90a0b0ff);
    }
    for (int slot = 0; slot < Biscotti::kInputSlots; ++slot) {
        float x = (10 + slot * (kCardWidth + 10)) * scaleTv;
        float y = 100 * scaleTv;
        tvCards[slot].layer = screen->addLayer(Display::TV, { static_cast<int>(x), static_cast<int>(y), static_cast<int>(kCardWidth), static_cast<int>(kCardHeight) });
        if (!tvCards[slot].layer) {
            Biscotti::Log::error("no room for the layers");
            return false;
        }
    }

    // The GamePad: the title and help, the GamePad's own card, the last events and the touch dot.
    int padWidth = screen->width(Display::GamePad);
    int padHeight = screen->height(Display::GamePad);
    Biscotti::Layer* help = screen->addLayer(Display::GamePad, { 0, 0, padWidth, 90 });
    if (help) {
        text(help->canvas(), "Biscotti::Input", 16, 8, 32, 0xf0f0f0ff);
        text(help->canvas(), "X: keyboard   Y: buzz   touch the screen", 16, 50, 22, 0x90a0b0ff);
    }
    padCard.layer = screen->addLayer(Display::GamePad, { padWidth - static_cast<int>(kCardWidth) - 8, 100, static_cast<int>(kCardWidth), static_cast<int>(kCardHeight) });
    logLayer = screen->addLayer(Display::GamePad, { 8, 100, padWidth - static_cast<int>(kCardWidth) - 24, padHeight - 108 });
    touchLayer = screen->addLayer(Display::GamePad, { 0, 0, 28, 28 });
    if (!padCard.layer || !logLayer || !touchLayer) {
        Biscotti::Log::error("no room for the layers");
        return false;
    }
    touchLayer->canvas().fillRoundRect(0, 0, 28, 28, 14, 0xff6040c0);
    touchLayer->setVisible(false);
    return true;
}

void frame()
{
    if (!screen)
        return;
    input->update();
    for (auto& event : input->events())
        handle(event);
    takeKeyboardAnswer();

    screen->beginFrame();
    for (int slot = 0; slot < Biscotti::kInputSlots; ++slot) {
        const ControllerState& state = input->controller(slot);
        if (!tvCards[slot].drawnOnce || !same(tvCards[slot].drawn, state))
            drawCard(tvCards[slot], slot, state);
    }
    const ControllerState& pad = input->gamePad();
    if (!padCard.drawnOnce || !same(padCard.drawn, pad))
        drawCard(padCard, Biscotti::kGamePadSlot, pad);
    if (logChanged)
        drawLog();
    touchLayer->setVisible(pad.touch.down);
    if (pad.touch.down)
        touchLayer->moveTo(pad.touch.x - 14, pad.touch.y - 14);
    screen->endFrame();
}

} // namespace

int main()
{
    std::string appDirectory;
    auto paths = Biscotti::storagePaths("inputdemo");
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
        Biscotti::Log::info("exit");
        input.reset();
        for (auto& card : tvCards)
            card.layer = nullptr;
        screen.reset();
        font.reset();
    };
    return Biscotti::App("inputdemo", std::move(hooks), appDirectory).run();
}
