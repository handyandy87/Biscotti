// Mac checks for AppSounds over the media checks' fake AX: it reads only the sound archive from a
// packed folder, logs one line for what it got, plays a tap's Decide after a silent TouchOn, plays
// by name, stays silent while muted and during a HOME release, is off with UI_SOUNDS=0 and silent
// with one line when there's no archive.

#include "AppSounds.h"

#include "FakeAx.h"
#include "audio/Voices.h"

#include <sndcore2/voice.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>
#include <vector>

using namespace Present;

static int failures = 0;

#define CHECK(condition)                                                    \
    do {                                                                    \
        if (!(condition)) {                                                 \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #condition); \
            ++failures;                                                     \
        }                                                                   \
    } while (0)

static void put(std::vector<uint8_t>& bytes, size_t at, uint32_t word)
{
    bytes[at] = word >> 24;
    bytes[at + 1] = word >> 16;
    bytes[at + 2] = word >> 8;
    bytes[at + 3] = word;
}

// A sound pack of 64-frame events at 48 kHz, laid out the way sound_pack.py writes one.
static bool writePack(const std::string& path, const std::vector<const char*>& events)
{
    const size_t entry = 48;
    size_t header = 12 + entry * events.size();
    std::vector<uint8_t> pack(header + events.size() * 64 * 2, 0x11);
    memcpy(pack.data(), "BSND", 4);
    put(pack, 4, 1);
    put(pack, 8, events.size());
    for (size_t index = 0; index < events.size(); ++index) {
        size_t at = 12 + entry * index;
        memset(&pack[at], 0, 32);
        strcpy(reinterpret_cast<char*>(&pack[at]), events[index]);
        put(pack, at + 32, 48000);
        put(pack, at + 36, 64);
        put(pack, at + 40, header + index * 64 * 2);
        put(pack, at + 44, 0);
    }
    FILE* file = fopen(path.c_str(), "wb");
    if (!file)
        return false;
    fwrite(pack.data(), 1, pack.size(), file);
    fclose(file);
    return true;
}

static size_t playingVoices()
{
    size_t count = 0;
    for (size_t index = 0; index < FakeAx::voicesOut(); ++index)
        count += FakeAx::playing(FakeAx::voiceAt(index));
    return count;
}

static void stopAll()
{
    for (size_t index = 0; index < FakeAx::voicesOut(); ++index) {
        AXVoice* voice = const_cast<AXVoice*>(FakeAx::voiceAt(index));
        AXSetVoiceState(voice, AX_VOICE_STATE_STOPPED);
    }
}

static const AXVoice* playingVoice()
{
    for (size_t index = 0; index < FakeAx::voicesOut(); ++index) {
        if (FakeAx::playing(FakeAx::voiceAt(index)))
            return FakeAx::voiceAt(index);
    }
    return nullptr;
}

// WiimoteSpeaker as AppSounds sees it.
struct FakeRemotes : RemoteSpeakers {
    uint8_t readyBits { 0 };
    bool quietNow { false };
    int owner { -1 };
    float gainValue { 1 };
    bool connect { false };
    bool clips { false };
    bool wanted { false };
    uint8_t connected { 0 };
    uint8_t playingMask { 0 };
    int64_t playingFor { 0 };
    uint8_t clipMask { 0 };
    uint32_t clipFrames { 0 };

    uint8_t ready() override { return readyBits; }
    bool quiet() override { return quietNow; }
    int pointerOwner() override { return owner; }
    float gain() override { return gainValue; }
    bool connectSound() override { return connect; }
    bool wantsClips() override { return clips; }
    void playing(uint8_t mask, int64_t microseconds) override
    {
        playingMask = mask;
        playingFor = microseconds;
    }
    void clip(uint8_t mask, const int16_t*, uint32_t frames) override
    {
        clipMask = mask;
        clipFrames = frames;
    }
    void want(bool on) override { wanted = on; }
    uint8_t takeConnected() override
    {
        uint8_t bits = connected;
        connected = 0;
        return bits;
    }
};

int main(int argc, char** argv)
{
    std::string folder = argc > 1 ? argv[1] : "app-sounds-test";
    mkdir(folder.c_str(), 0777);
    mkdir((folder + "/browser").c_str(), 0777);
    std::string path = folder + "/browser/sounds.bin";
    if (!writePack(path, { "SE_SF_DECIDE_TOUCHOFF", "SE_CMN_DPD_SELECT", "SE_SF_TAB_TOUCHOFF", "SE_BAR_DECIDE_TOUCH_OFF" })) {
        fprintf(stderr, "app-sounds-test: can't write %s\n", path.c_str());
        return 1;
    }

    StdioAssetFiles noTitle("/nonexistent/app-sounds-test/");
    // The apps start with the sounds off, so the checks below turn them on first.
    setenv("UI_SOUNDS", "1", 1);
    std::vector<std::string> lines;
    auto log = [&](const std::string& line) { lines.push_back(line); };
    auto logged = [&](const char* text) {
        for (const std::string& line : lines) {
            if (line.find(text) != std::string::npos)
                return true;
        }
        return false;
    };
    {
        StdioAssetFiles packed(folder + "/");
        AppSounds sounds;
        CHECK(sounds.load(noTitle, packed, "test", log));
        CHECK(sounds.on());
        // Three events in the pack fill four actions (decide and enter share one); the old decide
        // isn't an action's, and the silent touch-down isn't counted.
        CHECK(logged("ui sounds: 4 of 21 from packed"));
        CHECK(logged("on 4 voices of their own, volume 100%"));
        // Only the sounds were read: no textures, skin or anything else reported missing.
        CHECK(!logged("textures not found"));
        CHECK(!logged("skin not found"));
        CHECK(FakeAx::voicesOut() == AppSounds::kVoices);

        // A tap on a link: nothing as it lands, Decide as it lifts.
        sounds.touchDown(42, 10, 10);
        CHECK(playingVoices() == 0);
        CHECK(!logged("ui sounds: touchOn"));
        sounds.touchUp(42, 11, 10);
        CHECK(playingVoices() == 1);
        CHECK(logged("ui sounds: decide, SE_SF_DECIDE_TOUCHOFF, voice 0"));
        // A slide off after a silent touch-down still cancels the press: the lift makes nothing.
        stopAll();
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        sounds.touchDown(42, 10, 10);
        sounds.touchMove(42, 60, 10);
        sounds.touchUp(42, 60, 10);
        CHECK(playingVoices() == 0);
        stopAll();
        // A tap on plain text makes nothing.
        sounds.touchDown(0, 10, 10);
        sounds.touchUp(0, 10, 10);
        CHECK(playingVoices() == 0);
        // A D-pad move the page used ticks; one it didn't use doesn't.
        sounds.key(PageKey::Down, false);
        CHECK(playingVoices() == 0);
        sounds.key(PageKey::Down, true);
        CHECK(playingVoices() == 1);
        stopAll();
        // By name, as window.wiiu.sound.play() does. A name that isn't an action plays nothing, and
        // an action the archive didn't have is silent.
        CHECK(!sounds.play(std::string("nonsense")));
        CHECK(!sounds.play(std::string("SE_SF_TAB_TOUCHOFF")));
        CHECK(!sounds.play(std::string("back")));
        // touchOn is a name with no event: it plays nothing and doesn't take a voice.
        CHECK(!sounds.play(std::string("touchOn")));
        CHECK(!sounds.play(UiAction::TouchOn));
        CHECK(playingVoices() == 0);
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        CHECK(sounds.play(std::string("tab")));
        CHECK(logged("ui sounds: tab, SE_SF_TAB_TOUCHOFF"));
        stopAll();
        // close's event isn't in the pack, so it's silent here.
        CHECK(!sounds.play(std::string("close")));
        // A press with A plays the same event as a tap's lift.
        sounds.key(PageKey::Enter, true);
        CHECK(playingVoices() == 1);
        CHECK(logged("ui sounds: enter, SE_SF_DECIDE_TOUCHOFF"));
        stopAll();
        // Muted by the page: nothing until it unmutes.
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        sounds.setMuted(true);
        CHECK(!sounds.play(UiAction::Tab));
        sounds.setMuted(false);
        CHECK(sounds.play(UiAction::Tab));
        stopAll();
        // The HOME release holds every sound until the foreground comes back.
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        Media::Audio::Voices::shared().foregroundReleased();
        CHECK(!sounds.play(UiAction::Tab));
        CHECK(playingVoices() == 0);
        Media::Audio::Voices::shared().foregroundAcquired();
        CHECK(sounds.play(UiAction::Tab));
        stopAll();
        // Five sounds in a row stay on the four voices the bank took.
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        CHECK(sounds.play(UiAction::Tab));
        CHECK(sounds.play(UiAction::Decide));
        CHECK(sounds.play(UiAction::Select));
        CHECK(playingVoices() == 3);
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        CHECK(sounds.play(UiAction::Tab));
        CHECK(sounds.play(UiAction::Decide));
        CHECK(playingVoices() == 4);
        CHECK(FakeAx::voicesOut() == AppSounds::kVoices);
        stopAll();
    }
    {
        // UI_SOUNDS=0: off, one line, no voices taken.
        setenv("UI_SOUNDS", "0", 1);
        StdioAssetFiles packed(folder + "/");
        AppSounds sounds;
        lines.clear();
        size_t before = FakeAx::voicesOut();
        CHECK(!sounds.load(noTitle, packed, "test", log));
        CHECK(!sounds.on());
        CHECK(lines.size() == 1 && lines[0] == "ui sounds: off, UI_SOUNDS=0");
        CHECK(std::string(sounds.pageQuery()) == "sounds=off");
        CHECK(FakeAx::voicesOut() == before);
        CHECK(!sounds.play(UiAction::Tab));
        setenv("UI_SOUNDS", "1", 1);
    }
    {
        // UI_SOUNDS unset: loaded and held, so the page's switch decides. mute(false) from the page
        // turns them on and mute(true) holds them again.
        unsetenv("UI_SOUNDS");
        StdioAssetFiles packed(folder + "/");
        {
            // An app with no page switch keeps them off, with no voices taken.
            AppSounds plain;
            lines.clear();
            size_t before = FakeAx::voicesOut();
            CHECK(!plain.load(noTitle, packed, "test", log));
            CHECK(!plain.on());
            CHECK(lines.size() == 1 && lines[0] == "ui sounds: off, UI_SOUNDS is unset and the default is off, UI_SOUNDS=1 turns them on");
            CHECK(FakeAx::voicesOut() == before);
            CHECK(!plain.play(UiAction::Tab));
        }
        AppSounds sounds;
        lines.clear();
        CHECK(sounds.load(noTitle, packed, "test", log, AssetSource::Auto, true));
        CHECK(sounds.on() && !sounds.forced() && sounds.muted());
        CHECK(std::string(sounds.pageQuery()) == "sounds=0");
        CHECK(logged("ui sounds: held, the page's Sounds switch turns them on"));
        CHECK(!sounds.play(UiAction::Tab));
        sounds.touchDown(42, 10, 10);
        CHECK(playingVoices() == 0);
        sounds.setMuted(false);
        CHECK(sounds.play(UiAction::Tab));
        stopAll();
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        sounds.setMuted(true);
        CHECK(!sounds.play(UiAction::Tab));
        setenv("UI_SOUNDS", "1", 1);
        AppSounds on;
        CHECK(on.load(noTitle, packed, "test", log) && on.on());
        CHECK(on.forced() && !on.muted() && std::string(on.pageQuery()) == "sounds=1");
    }
    {
        // A volume, and no archive anywhere: silent, with the reason in one line.
        setenv("UI_SOUNDS_VOLUME", "40", 1);
        StdioAssetFiles empty("/nonexistent/app-sounds-test-packed/");
        AppSounds sounds;
        lines.clear();
        CHECK(!sounds.load(noTitle, empty, "test", log));
        CHECK(!sounds.on());
        CHECK(logged("ui sounds: none, no sounds were read ("));
        CHECK(logged("so silent"));
        sounds.touchDown(1, 0, 0);
        CHECK(!sounds.play(UiAction::Tab));
        unsetenv("UI_SOUNDS_VOLUME");
    }
    {
        setenv("UI_SOUNDS_VOLUME", "40", 1);
        StdioAssetFiles packed(folder + "/");
        AppSounds sounds;
        lines.clear();
        CHECK(sounds.load(noTitle, packed, "test", log));
        CHECK(logged("volume 40%"));
        unsetenv("UI_SOUNDS_VOLUME");
    }
    {
        // No speakers (WIIMOTE_SPEAKER unset): a page's remote-only sound is dropped with one line, one on both plays on the TV.
        StdioAssetFiles packed(folder + "/");
        AppSounds sounds;
        lines.clear();
        CHECK(sounds.load(noTitle, packed, "test", log));
        CHECK(!sounds.play(std::string("tab"), UiSoundRoute { UiSoundTarget::Remote, UiRemote::Channel, 1 }));
        CHECK(logged("the speakers are off (WIIMOTE_SPEAKER=1 turns them on), so it is ignored"));
        CHECK(sounds.play(std::string("tab"), UiSoundRoute { UiSoundTarget::Both, UiRemote::Pointer, 0 }));
        CHECK(sounds.speakers() == 0);
        stopAll();
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    {
        // Routes to the Wii Remote speakers, over a stand-in for WiimoteSpeaker.
        StdioAssetFiles packed(folder + "/");
        AppSounds sounds;
        FakeRemotes remotes;
        lines.clear();
        CHECK(sounds.load(noTitle, packed, "test", log));
        sounds.setSpeakers(&remotes);
        // Nothing routed to a remote, no connect sound: the speakers stay off.
        CHECK(!remotes.wanted);
        sounds.setRoute(UiAction::Select, { UiSoundTarget::Both, UiRemote::Pointer, 0 });
        sounds.setRoute(UiAction::Decide, { UiSoundTarget::Remote, UiRemote::Source, 0 });
        CHECK(remotes.wanted);

        // Both: one voice on the TV and the pointer's remote, and the pump hears how long it runs.
        remotes.readyBits = 0x3;
        remotes.owner = 1;
        CHECK(sounds.play(UiAction::Select));
        CHECK(playingVoices() == 1);
        const AXVoice* voice = playingVoice();
        CHECK(FakeAx::tvVolume(voice, 0) > 0);
        CHECK(FakeAx::remoteVolume(voice, 1) == 0x8000);
        CHECK(FakeAx::remoteVolume(voice, 0) == 0);
        CHECK(FakeAx::remoteOn(voice));
        CHECK(remotes.playingMask == 0x2 && remotes.playingFor > 0);
        CHECK(logged("select, SE_CMN_DPD_SELECT, voice 0, remotes 0x2 and the TV"));
        stopAll();

        // Remote only, from the remote that pressed: the TV and GamePad stay silent.
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        remotes.gainValue = 0.5f;
        CHECK(sounds.play(UiAction::Decide, 0));
        voice = playingVoice();
        CHECK(FakeAx::tvVolume(voice, 0) == 0 && FakeAx::drcVolume(voice, 0) == 0);
        CHECK(FakeAx::remoteVolume(voice, 0) == 0x4000);
        CHECK(remotes.playingMask == 0x1);
        stopAll();

        // No speaker on that remote: the TV stands in.
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        CHECK(sounds.play(UiAction::Decide, 3));
        voice = playingVoice();
        CHECK(FakeAx::tvVolume(voice, 0) > 0);
        CHECK(!FakeAx::remoteOn(voice));
        stopAll();

        // Muted by the app: the remote gets nothing and the TV doesn't stand in.
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        remotes.quietNow = true;
        remotes.playingMask = 0;
        CHECK(!sounds.play(UiAction::Decide, 0));
        CHECK(playingVoices() == 0);
        CHECK(remotes.playingMask == 0);
        remotes.quietNow = false;

        // A TV-only sound on a voice that last played on a remote clears that voice's remote mix.
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        for (int i = 0; i < 4; ++i) {
            CHECK(sounds.play(UiAction::Tab));
            voice = playingVoice();
            CHECK(!FakeAx::remoteOn(voice));
            CHECK(FakeAx::remoteVolume(voice, 0) == 0 && FakeAx::remoteVolume(voice, 1) == 0);
            stopAll();
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }

        // A page names its own target.
        CHECK(sounds.play(std::string("tab"), UiSoundRoute { UiSoundTarget::Remote, UiRemote::Channel, 1 }));
        voice = playingVoice();
        CHECK(FakeAx::remoteVolume(voice, 1) == 0x4000);
        stopAll();

        // The pcm source: the TV part as a voice, the remote part as a 6 kHz clip.
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        remotes.clips = true;
        CHECK(sounds.play(UiAction::Select));
        voice = playingVoice();
        CHECK(!FakeAx::remoteOn(voice));
        CHECK(remotes.clipMask == 0x2 && remotes.clipFrames > 0);
        remotes.clips = false;
        stopAll();

        // The connect sound: only with WIIMOTE_SPEAKER_CONNECT, only on the remote that connected.
        // The pack has no Check, so the test's connect sound is Select.
        sounds.setConnectSound(UiAction::Select);
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        remotes.connected = 0x4;
        remotes.readyBits = 0x7;
        sounds.poll();
        CHECK(playingVoices() == 0);
        remotes.connected = 0x4;
        remotes.connect = true;
        sounds.setRoutes(UiSoundRoutes());
        CHECK(remotes.wanted);
        sounds.poll();
        CHECK(playingVoices() == 1);
        voice = playingVoice();
        CHECK(FakeAx::remoteVolume(voice, 2) > 0 && FakeAx::tvVolume(voice, 0) == 0);
        // A semitone a channel up from its own rate.
        CHECK(FakeAx::srcRatio(voice) > 1.12f && FakeAx::srcRatio(voice) < 1.13f);
        stopAll();
        CHECK(sounds.speakers() == 0x7);
        sounds.setSpeakers(nullptr);
        CHECK(sounds.speakers() == 0);
    }
    remove(path.c_str());
    rmdir((folder + "/browser").c_str());
    rmdir(folder.c_str());
    if (failures) {
        for (const std::string& line : lines)
            fprintf(stderr, "  %s\n", line.c_str());
        fprintf(stderr, "app-sounds-test: %d failed\n", failures);
        return 1;
    }
    printf("app-sounds-test: ok\n");
    return 0;
}
