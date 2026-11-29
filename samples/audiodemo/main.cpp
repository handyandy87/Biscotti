// audiodemo: Biscotti::Audio on both screens. A starts and stops a 440 Hz tone from a pull stream,
// B plays chime.wav from the content folder, X moves the tone and the next sounds to the TV, the
// GamePad or both, Y plays the browser's Decide sound when the console has it, and up and down
// change the tone's volume. Both screens show the route and what's playing.
//
// The log, with "audiodemo: " in front of each line:
//   stream open <rate> <channels>
//   route <tv|gamepad|both>
//   tone on, tone off, volume <percent>
//   sound <seconds> s, bank <n> sounds, bank decide played or refused
//   suspend, resume
//   after resume played <frames> frames in 1 s, underruns <n>

#include "BiscottiApp.h"
#include "BiscottiAudio.h"
#include "BiscottiInput.h"
#include "BiscottiScreen.h"
#include "StoragePaths.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <string>
#include <sys/stat.h>

namespace {

namespace Button = Biscotti::Button;
using Biscotti::AudioRoute;
using Biscotti::Display;
using Biscotti::InputEvent;

constexpr uint32_t kToneRate = 48000;
constexpr unsigned kToneChannels = 2;
constexpr double kToneHz = 440;
constexpr const char* kChimePath = "/vol/content/chime.wav";
// Frames after a resume before the line on how far the tone got, a second at 60 Hz.
constexpr unsigned kResumeCheckFrames = 60;

std::unique_ptr<Biscotti::Screen> screen;
std::unique_ptr<Biscotti::Input> input;
std::unique_ptr<Biscotti::Audio> audio;
std::shared_ptr<Biscotti::AudioStream> tone;
std::shared_ptr<Biscotti::Sound> chime;
std::shared_ptr<Biscotti::Font> font;
Biscotti::Layer* tvStatus = nullptr;
Biscotti::Layer* padStatus = nullptr;
std::string drawn;
AudioRoute route = AudioRoute::Both;
double phase = 0;
float volume = 0.5f;
std::string lastAction = "nothing yet";
bool resumed = false;
unsigned resumeCountdown = 0;
uint64_t playedAtResume = 0;
unsigned underrunsAtResume = 0;

size_t pullTone(int16_t* samples, size_t frames)
{
    const double step = 2 * M_PI * kToneHz / kToneRate;
    for (size_t frame = 0; frame < frames; ++frame) {
        auto value = static_cast<int16_t>(std::sin(phase) * 9000);
        samples[frame * 2] = value;
        samples[frame * 2 + 1] = value;
        phase += step;
        if (phase > 2 * M_PI)
            phase -= 2 * M_PI;
    }
    return frames;
}

void text(Biscotti::Canvas& canvas, const std::string& line, float x, float y, float size, Biscotti::Color color)
{
    if (font)
        canvas.text(*font, line, x, y, size, color);
}

std::string status()
{
    char line[256];
    snprintf(line, sizeof(line), "route %s|tone %s, volume %d%%|sounds playing %u|bank %d sounds|last: %s",
        Biscotti::audioRouteName(route), tone && tone->playing() ? "on" : "off", static_cast<int>(volume * 100 + 0.5f),
        static_cast<unsigned>(audio->soundsPlaying()), audio->bankCount(), lastAction.c_str());
    return line;
}

void drawStatus(Biscotti::Layer* layer, const std::string& lines, float scale, bool lit)
{
    if (!layer)
        return;
    Biscotti::Canvas& canvas = layer->canvas();
    canvas.clear();
    canvas.fillRoundRect(0, 0, layer->box().width, layer->box().height, 14 * scale, lit ? 0x2a4038ff : 0x2a3340ff);
    float y = 16 * scale;
    size_t from = 0;
    while (from <= lines.size()) {
        size_t bar = lines.find('|', from);
        std::string line = lines.substr(from, bar == std::string::npos ? std::string::npos : bar - from);
        text(canvas, line, 20 * scale, y, 28 * scale, 0xf0f0f0ff);
        y += 44 * scale;
        if (bar == std::string::npos)
            break;
        from = bar + 1;
    }
}

void setRoute(AudioRoute next)
{
    route = next;
    if (tone)
        tone->setRoute(route);
    Biscotti::Log::info("route %s", Biscotti::audioRouteName(route));
    lastAction = std::string("route ") + Biscotti::audioRouteName(route);
}

void handle(const InputEvent& event)
{
    if (event.kind != InputEvent::Kind::Press)
        return;
    if (event.button == Button::A && tone) {
        if (tone->playing())
            tone->pause();
        else
            tone->play();
        Biscotti::Log::info("tone %s", tone->playing() ? "on" : "off");
        lastAction = tone->playing() ? "tone on" : "tone off";
    } else if (event.button == Button::B) {
        bool played = chime && audio->play(chime, route);
        if (played)
            Biscotti::Log::info("sound %.2f s", chime->seconds());
        else
            Biscotti::Log::warning("sound refused, %s", chime ? audio->error().c_str() : "no chime.wav");
        lastAction = played ? "chime" : "chime refused";
    } else if (event.button == Button::X) {
        setRoute(Biscotti::nextAudioRoute(route));
    } else if (event.button == Button::Y) {
        bool played = audio->playBank("decide", route);
        Biscotti::Log::info("bank decide %s", played ? "played" : "refused");
        lastAction = played ? "decide" : "decide refused";
    } else if (event.button == Button::Up || event.button == Button::Down) {
        volume = std::fmin(1.0f, std::fmax(0.0f, volume + (event.button == Button::Up ? 0.1f : -0.1f)));
        if (tone)
            tone->setVolume(volume);
        Biscotti::Log::info("volume %d", static_cast<int>(volume * 100 + 0.5f));
        lastAction = "volume";
    }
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
    input = std::make_unique<Biscotti::Input>(*screen);
    input->start();

    audio = std::make_unique<Biscotti::Audio>();
    if (!audio->start())
        Biscotti::Log::error("no AX");
    tone = audio->openStream(kToneRate, kToneChannels, pullTone);
    if (tone) {
        tone->setVolume(volume);
        Biscotti::Log::info("stream open %u %u", static_cast<unsigned>(tone->rate()), tone->channels());
    } else {
        Biscotti::Log::error("no stream, %s", audio->error().c_str());
    }
    chime = audio->loadWav(kChimePath);
    if (chime)
        Biscotti::Log::info("chime %u Hz %u channels %.2f s", static_cast<unsigned>(chime->rate()), chime->channels(), chime->seconds());
    else
        Biscotti::Log::warning("no chime, %s", audio->error().c_str());
    if (audio->loadBank())
        Biscotti::Log::info("bank %d sounds", audio->bankCount());
    else
        Biscotti::Log::info("bank 0 sounds, %s", audio->error().c_str());
    Biscotti::Log::info("route %s", Biscotti::audioRouteName(route));

    screen->setClearColor(Display::TV, 0x161c24ff);
    screen->setClearColor(Display::GamePad, 0x1c2430ff);
    int tvWidth = screen->width(Display::TV);
    float scaleTv = tvWidth / 1280.0f;
    Biscotti::Layer* title = screen->addLayer(Display::TV, { 0, 0, tvWidth, static_cast<int>(90 * scaleTv) });
    if (title)
        text(title->canvas(), "Biscotti::Audio", 40 * scaleTv, 24 * scaleTv, 44 * scaleTv, 0xf0f0f0ff);
    tvStatus = screen->addLayer(Display::TV, { static_cast<int>(40 * scaleTv), static_cast<int>(120 * scaleTv), static_cast<int>(720 * scaleTv), static_cast<int>(250 * scaleTv) });
    Biscotti::Layer* help = screen->addLayer(Display::GamePad, { 0, 0, screen->width(Display::GamePad), 100 });
    if (help) {
        text(help->canvas(), "Biscotti::Audio", 16, 8, 32, 0xf0f0f0ff);
        text(help->canvas(), "A tone   B chime   X route   Y decide   up/down volume", 16, 54, 22, 0x90a0b0ff);
    }
    padStatus = screen->addLayer(Display::GamePad, { 16, 116, 600, 250 });
    if (!tvStatus || !padStatus) {
        Biscotti::Log::error("no room for the layers");
        return false;
    }
    return true;
}

void frame()
{
    if (!screen)
        return;
    input->update();
    for (auto& event : input->events())
        handle(event);
    audio->update();

    if (resumed && tone) {
        playedAtResume = tone->played();
        underrunsAtResume = tone->underruns();
        resumeCountdown = kResumeCheckFrames;
    }
    resumed = false;
    if (resumeCountdown && !--resumeCountdown && tone && tone->playing()) {
        Biscotti::Log::info("after resume played %llu frames in 1 s, underruns %u",
            static_cast<unsigned long long>(tone->played() - playedAtResume), tone->underruns() - underrunsAtResume);
        Biscotti::Log::info("voices %s", tone->describe().c_str());
    }

    screen->beginFrame();
    std::string now = status();
    if (now != drawn) {
        bool lit = tone && tone->playing();
        drawStatus(tvStatus, now, screen->width(Display::TV) / 1280.0f, lit);
        drawStatus(padStatus, now, 1, lit);
        drawn = now;
    }
    screen->endFrame();
}

} // namespace

int main()
{
    std::string appDirectory;
    auto paths = Biscotti::storagePaths("audiodemo");
    if (paths) {
        mkdir((paths->appDirectory.substr(0, paths->appDirectory.rfind('/'))).c_str(), 0777);
        mkdir(paths->appDirectory.c_str(), 0777);
        appDirectory = paths->appDirectory;
    }

    Biscotti::AppHooks hooks;
    hooks.start = start;
    hooks.frame = frame;
    hooks.suspend = [] {
        Biscotti::Log::info("suspend");
        if (audio)
            audio->suspend();
    };
    hooks.resume = [] {
        Biscotti::Log::info("resume");
        if (!audio)
            return;
        audio->resume();
        resumed = true;
    };
    hooks.exit = [] {
        Biscotti::Log::info("exit");
        tone.reset();
        chime.reset();
        // Closes what's left and quits AX, before the screen and ProcUI go.
        audio.reset();
        input.reset();
        tvStatus = padStatus = nullptr;
        screen.reset();
        font.reset();
    };
    return Biscotti::App("audiodemo", std::move(hooks), appDirectory).run();
}
