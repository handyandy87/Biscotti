#include "AppSounds.h"

#include "audio/Voices.h"

#include <algorithm>
#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace Present {

namespace {

double nowMs()
{
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

} // namespace

void AppSounds::line(const char* format, ...)
{
    if (!m_log)
        return;
    char text[256];
    va_list args;
    va_start(args, format);
    vsnprintf(text, sizeof(text), format, args);
    va_end(args);
    m_log(std::string("ui sounds: ") + text);
}

bool AppSounds::load(AssetFiles& title, AssetFiles& packed, const char* app, std::function<void(const std::string&)> log, AssetSource source, bool pageSwitch)
{
    m_log = std::move(log);
    m_app = app;
    UiSoundSwitches switches = parseUiSoundSwitches(getenv("UI_SOUNDS"), getenv("UI_SOUNDS_VOLUME"), kOnByDefault);
    if (!switches.note.empty())
        line("%s", switches.note.c_str());
    const char* set = getenv("UI_SOUNDS");
    if (set && !strcmp(set, "0")) {
        line("off, UI_SOUNDS=0");
        return false;
    }
    if (!pageSwitch && !forcedByEnv()) {
        line("off, UI_SOUNDS is unset and the default is off, UI_SOUNDS=1 turns them on");
        return false;
    }
    m_forced = forcedByEnv();
    m_volume = switches.volume;

    // One per action, in action order, empty for a silent one. The archive renders each event once.
    std::vector<std::string> events;
    std::vector<std::string> wanted;
    for (const UiActionName& action : kUiActions) {
        events.push_back(action.event);
        if (*action.event && std::find(wanted.begin(), wanted.end(), action.event) == wanted.end())
            wanted.push_back(action.event);
    }
    NativeAssets assets(title, packed);
    NativeAssetsConfig config;
    config.source = source;
    config.families = assetFamilyBit(AssetFamily::Sound);
    config.sounds = wanted;
    config.miiFiles.clear();
    assets.load(config);

    std::string why;
    std::string who = "the " + m_app + " UI sounds";
    if (!m_bank.load(events, [&](const std::string& event) { return event.empty() ? nullptr : assets.open("sound/" + event); }, why, true, kVoices, who.c_str())) {
        const AssetFamilyReport& report = assets.report(AssetFamily::Sound);
        line("none, %s (%s), so silent", why.c_str(), report.why.empty() ? "no source had the archive" : report.why.c_str());
        return false;
    }
    const auto sounding = std::count_if(events.begin(), events.end(), [](const std::string& event) { return !event.empty(); });
    line("%d of %u from %s, %u KB, on %u voices of their own, volume %d%%", m_bank.count(), static_cast<unsigned>(sounding),
        assets.report(AssetFamily::Sound).source.c_str(), static_cast<unsigned>(m_bank.bytes() / 1024), kVoices,
        static_cast<int>(m_volume * 100 + 0.5f));
    m_loaded = true;
    // Unset, they're loaded and held until the page's Sounds switch turns them on.
    if (!m_forced) {
        m_gate.setMuted(true);
        line("held, the page's Sounds switch turns them on and UI_SOUNDS=1 turns them on for good");
    }
    wantSpeakers();
    return true;
}

bool AppSounds::play(UiAction action, int source)
{
    poll();
    return start(action, source, m_routes.route(action), 1, true);
}

bool AppSounds::play(const std::string& name)
{
    UiAction action = uiActionNamed(name);
    return action != UiAction::Count && play(action);
}

bool AppSounds::play(const std::string& name, const UiSoundRoute& route)
{
    UiAction action = uiActionNamed(name);
    if (action == UiAction::Count)
        return false;
    // No speakers (WIIMOTE_SPEAKER=0, the default): a remote-only request is dropped, one on both plays on the TV.
    if (route.remoteToo() && !m_speakers) {
        if (!m_loggedNoSpeakers) {
            m_loggedNoSpeakers = true;
            line("a sound for a Wii Remote's speaker was asked for, the speakers are off (WIIMOTE_SPEAKER=1 turns them on), so %s",
                route.tvToo() ? "it plays on the TV only" : "it is ignored");
        }
        if (!route.tvToo())
            return false;
    }
    // The speakers come on for the next sound, so this one may still go to the TV.
    if (route.remoteToo() && m_speakers && !m_pageRemote) {
        m_pageRemote = true;
        wantSpeakers();
    }
    poll();
    return start(action, -1, route, 1, true);
}

bool AppSounds::start(UiAction action, int source, const UiSoundRoute& route, double rate, bool gated)
{
    if (!m_loaded || action >= UiAction::Count || !uiActionSounds(action))
        return false;
    // Voices stop for the HOME release and nothing new starts until the app has the foreground back.
    m_gate.setHeld(!Media::Audio::Voices::shared().foreground());
    double now = nowMs();
    if (gated ? !m_gate.allow(action, now) : (m_gate.muted() || m_gate.held()))
        return false;
    UiSoundOut out;
    if (route.remoteToo())
        out = m_speakers ? uiSoundOut(route, source, m_speakers->pointerOwner(), m_speakers->ready(), m_speakers->quiet())
                         : uiSoundOut(route, source, -1, 0, false);
    const int sound = static_cast<int>(action);
    const bool clips = out.remotes && m_speakers->wantsClips();
    bool started = false;
    if (clips) {
        if (m_clips.size() <= static_cast<size_t>(sound))
            m_clips.resize(static_cast<size_t>(UiAction::Count));
        std::vector<int16_t>& clip = m_clips[sound];
        if (clip.empty()) {
            clip = remoteSamples(m_bank.samples(sound), m_bank.frames(sound), m_bank.rate(sound));
            for (int16_t& sample : clip)
                sample = static_cast<int16_t>(sample * m_volume);
        }
        started = !out.tv || m_bank.play(sound, rate, m_volume, true, 0, 0);
        if (started && !clip.empty())
            m_speakers->clip(out.remotes, clip.data(), static_cast<uint32_t>(clip.size()));
    } else if (out.tv || out.remotes) {
        float remoteVolume = m_speakers && out.remotes ? m_volume * m_speakers->gain() : 0;
        started = m_bank.play(sound, rate, m_volume, out.tv, out.remotes, remoteVolume);
        if (started && out.remotes)
            m_speakers->playing(out.remotes, static_cast<int64_t>(m_bank.milliseconds(sound) * 1000 / rate));
    }
    if (!started)
        return false;
    if (!gated || m_logGate.allow(static_cast<size_t>(action), now)) {
        char where[48] = "";
        if (out.remotes)
            snprintf(where, sizeof where, ", remotes 0x%x%s%s", out.remotes, out.tv ? " and the TV" : "", clips ? " as pcm" : "");
        line("%s, %s, voice %u%s%s", uiActionName(action), uiActionEvent(action), m_bank.lastVoice(),
            m_bank.lastCut() ? ", cut off one still playing" : "", where);
        if (out.remotes && !clips && m_bank.lastRemoteResult())
            line("AXSetVoiceDeviceMix for a remote = %d", static_cast<int>(m_bank.lastRemoteResult()));
    }
    return true;
}

void AppSounds::setSpeakers(RemoteSpeakers* speakers)
{
    m_speakers = speakers;
    wantSpeakers();
}

void AppSounds::setRoute(UiAction action, UiSoundRoute route)
{
    m_routes.set(action, route);
    wantSpeakers();
}

void AppSounds::setRoutes(const UiSoundRoutes& routes)
{
    m_routes = routes;
    wantSpeakers();
}

void AppSounds::wantSpeakers()
{
    if (m_speakers)
        m_speakers->want(m_loaded && (m_routes.anyRemote() || m_pageRemote || m_speakers->connectSound()));
}

uint8_t AppSounds::speakers() const
{
    return m_speakers && m_loaded ? m_speakers->ready() : 0;
}

void AppSounds::poll()
{
    if (!m_speakers || !m_loaded)
        return;
    uint8_t connected = m_speakers->takeConnected() & m_speakers->ready();
    if (!connected || !m_speakers->connectSound())
        return;
    for (int channel = 0; channel < 4; ++channel) {
        if (connected & (1u << channel))
            playConnect(channel);
    }
}

bool AppSounds::playConnect(int channel)
{
    // A semitone higher for each channel, so a second remote sounds apart from the first.
    static constexpr double kPitch[4] = { 1.0, 1.0595, 1.1225, 1.1892 };
    if (channel < 0 || channel >= 4)
        return false;
    return start(m_connectAction, channel, { UiSoundTarget::Remote, UiRemote::Channel, static_cast<int8_t>(channel) }, kPitch[channel], false);
}

void AppSounds::touchDown(uint64_t pressable, int x, int y)
{
    if (m_loaded)
        play(m_touch.down(pressable, x, y));
}

void AppSounds::touchMove(uint64_t pressable, int x, int y)
{
    if (m_loaded && m_touch.holding())
        play(m_touch.move(pressable, x, y));
}

void AppSounds::touchUp(uint64_t pressable, int x, int y)
{
    if (m_loaded)
        play(m_touch.up(pressable, x, y));
}

void AppSounds::key(PageKey key, bool used)
{
    if (m_loaded)
        play(pageKeySound(key, used));
}

} // namespace Present
