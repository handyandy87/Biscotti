#include "IdleScreen.h"

#include "IdleArt.h"
#include "IdleCard.h"
#include "PngFile.h"
#include "ScreenWake.h"
#include "Thread.h"

#include <algorithm>
#include <atomic>
#include <cairo.h>
#include <coreinit/energysaver.h>
#include <coreinit/time.h>
#include <cstdio>
#include <cstring>
#include <curl/curl.h>
#include <map>
#include <mutex>
#include <proc_ui/procui.h>
#include <vector>
#include <vpad/input.h>

namespace Present {

namespace {

IdleManager* sharedManager;
// The one the app made with IDLE on. ProcUI keeps its callbacks for the process, so they reach it
// through here, and so does the engine thread.
std::atomic<IdleScreen::State*> sharedState;
// Held while setArtFetch uses sharedState on the engine thread, so the destructor can't free it there.
std::mutex sharedStateLock;

constexpr size_t kMostArtBytes = 2 * 1024 * 1024;
constexpr long kArtTimeoutSeconds = 20;

double nowMs()
{
    return OSTicksToMicroseconds(OSGetSystemTime()) / 1000.0;
}

IdlePlayer::State stateOf(Media::VideoState state)
{
    switch (state) {
    case Media::VideoState::Preparing:
        return IdlePlayer::State::Preparing;
    case Media::VideoState::Playing:
        return IdlePlayer::State::Playing;
    case Media::VideoState::Buffering:
        return IdlePlayer::State::Buffering;
    case Media::VideoState::Seeking:
        return IdlePlayer::State::Seeking;
    case Media::VideoState::Paused:
        return IdlePlayer::State::Paused;
    case Media::VideoState::Ended:
        return IdlePlayer::State::Ended;
    case Media::VideoState::Failed:
        return IdlePlayer::State::Failed;
    }
    return IdlePlayer::State::Failed;
}

size_t collect(char* data, size_t size, size_t count, void* user)
{
    auto* bytes = static_cast<std::vector<uint8_t>*>(user);
    size_t length = size * count;
    if (bytes->size() + length > kMostArtBytes)
        return 0;
    bytes->insert(bytes->end(), data, data + length);
    return length;
}

// libcurl asks about once a second while a transfer waits, so a non-zero answer ends it then.
int stopWhenQuitting(void* user, curl_off_t, curl_off_t, curl_off_t, curl_off_t)
{
    return static_cast<std::atomic<bool>*>(user)->load() ? 1 : 0;
}

} // namespace

struct IdleScreen::State {
    Screen& screen;
    std::function<void(const std::string&)> log;
    IdleSettings settings;
    std::unique_ptr<IdleManager> manager;
    // Players by ScreenWake's key, named in the order they first came. Under the manager's lock.
    std::map<const void*, std::string> names;
    unsigned named { 0 };

    // What it shows: an image's texture, or the card's per screen.
    bool card { false };
    TextureId image { 0 };
    cairo_surface_t* logo { nullptr };
    TextureId cardTextures[2] { };
    uint32_t cardDrawn { 0 };
    bool cardDrawnWithArt { false };

    // The artwork: the URL it's for and the picture, and the fetch going.
    std::mutex artLock;
    std::string caFile;
    std::string userAgent;
    std::string artUrl;
    cairo_surface_t* art { nullptr };
    std::string fetching;
    std::string fetchNext;
    std::atomic<bool> fetchDone { false };
    // Set by the destructor, which ends a transfer that's still going instead of waiting out its timeout.
    std::atomic<bool> quitting { false };
    cairo_surface_t* fetched { nullptr };
    std::string fetchedUrl;
    Media::Thread fetchThread;

    // The clock: its source, the texts the textures show and when it was last asked.
    std::function<ClockText()> clock;
    TextureId clockTextures[2] { };
    ClockText clockShown;
    double clockAskedAt { -1e9 };

    bool coverUp { false };
    uint32_t serial { ~0u };
    bool apdAsked { false };
    bool apdHeld { false };

    State(Screen& screen, std::function<void(const std::string&)> log)
        : screen(screen)
        , log(std::move(log))
    {
    }

    void say(const std::string& line)
    {
        if (log)
            log(line);
    }

    std::vector<IdlePlayer> players()
    {
        std::vector<IdlePlayer> out;
        for (auto& seen : Media::ScreenWake::shared().seen()) {
            auto& name = names[seen.who];
            if (name.empty())
                name = "player " + std::to_string(++named);
            IdlePlayer player;
            player.name = name;
            player.state = stateOf(seen.state);
            player.stateMs = seen.stateMs;
            player.quietMs = seen.quietMs;
            player.audioOnly = seen.audio;
            out.push_back(player);
        }
        return out;
    }

    // The card's art square on the TV, which the decode keeps its short side over.
    int artSize() const
    {
        int width = static_cast<int>(1280 * kIdleCardShare);
        return static_cast<int>(width / kIdleCardAspect);
    }

    // On the fetch thread.
    void fetch(const std::string& url)
    {
        std::string ca, agent;
        {
            std::lock_guard<std::mutex> locker(artLock);
            ca = caFile;
            agent = userAgent;
        }
        std::vector<uint8_t> bytes;
        CURL* curl = curl_easy_init();
        long status = 0;
        CURLcode result = CURLE_FAILED_INIT;
        if (curl) {
            curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
            curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
            curl_easy_setopt(curl, CURLOPT_PROTOCOLS_STR, "http,https");
            curl_easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS_STR, "http,https");
            curl_easy_setopt(curl, CURLOPT_TIMEOUT, kArtTimeoutSeconds);
            curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
            curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
            curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, stopWhenQuitting);
            curl_easy_setopt(curl, CURLOPT_XFERINFODATA, &quitting);
            curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, collect);
            curl_easy_setopt(curl, CURLOPT_WRITEDATA, &bytes);
            if (!ca.empty())
                curl_easy_setopt(curl, CURLOPT_CAINFO, ca.c_str());
            if (!agent.empty())
                curl_easy_setopt(curl, CURLOPT_USERAGENT, agent.c_str());
            result = curl_easy_perform(curl);
            curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
            curl_easy_cleanup(curl);
        }
        std::string why;
        IdleArtLimits limits;
        limits.mostPixels = settings.artMaxPixels;
        cairo_surface_t* picture = result == CURLE_OK && status == 200 ? decodeIdleArt(bytes, artSize(), limits, why) : nullptr;
        char line[256];
        if (picture) {
            snprintf(line, sizeof(line), "idle: card art %u bytes, %dx%d", static_cast<unsigned>(bytes.size()),
                cairo_image_surface_get_width(picture), cairo_image_surface_get_height(picture));
        } else
            snprintf(line, sizeof(line), "idle: card art didn't load (curl %d, HTTP %ld, %u bytes%s%s), placeholder", static_cast<int>(result),
                status, static_cast<unsigned>(bytes.size()), why.empty() ? "" : ", ", why.c_str());
        say(line);
        std::lock_guard<std::mutex> locker(artLock);
        fetched = picture;
        fetchedUrl = url;
        fetchDone = true;
    }

    // On the frames' thread: takes a finished fetch and starts the next.
    void runFetches(const std::string& wanted)
    {
        if (fetchDone) {
            fetchThread.join();
            fetchDone = false;
            std::lock_guard<std::mutex> locker(artLock);
            if (art)
                cairo_surface_destroy(art);
            art = fetched;
            artUrl = fetchedUrl;
            fetched = nullptr;
            fetching.clear();
        }
        if (wanted.empty() || wanted == artUrl || wanted == fetching)
            return;
        if (!fetching.empty())
            return;
        fetching = wanted;
        if (!fetchThread.start(256 * 1024, [this, wanted] { fetch(wanted); }, Media::placed("PROBE"), "Idle art")) {
            say("idle: no thread for the card art");
            fetching.clear();
        }
    }

    // The card's textures for card version, made again when it or its art changed.
    bool drawCard(const IdleScene& scene, const IdleCard& content, uint32_t version)
    {
        bool withArt = art && artUrl == content.artUrl && !content.artUrl.empty();
        if (scene.card != version || (cardDrawn == version && cardDrawnWithArt == withArt))
            return false;
        for (int screen : { 0, 1 }) {
            int width = std::max(1, scene.place[screen].width);
            int height = std::max(1, scene.place[screen].height);
            cairo_surface_t* drawn = drawIdleCard(content, withArt ? art : nullptr, logo, width, height);
            int rgbaWidth = 0, rgbaHeight = 0;
            auto rgba = idleRGBA(drawn, rgbaWidth, rgbaHeight);
            cairo_surface_destroy(drawn);
            TextureId next = rgba.empty() ? 0 : this->screen.addTexture(rgbaWidth, rgbaHeight, rgba.data(), rgbaWidth * 4);
            if (cardTextures[screen])
                this->screen.removeTexture(cardTextures[screen]);
            cardTextures[screen] = next;
        }
        cardDrawn = version;
        cardDrawnWithArt = withArt;
        return true;
    }

    // The clock's textures, made again when its texts changed since they were drawn. Asks the clock
    // once a second at most.
    bool drawClock(const IdleScene& scene)
    {
        double now = nowMs();
        bool drawn = clockTextures[0] && clockTextures[1];
        if (drawn && now - clockAskedAt < 1000)
            return false;
        clockAskedAt = now;
        ClockText text = clock();
        if (drawn && text.time == clockShown.time && text.date == clockShown.date)
            return false;
        for (int screen : { 0, 1 }) {
            int width = std::max(1, scene.place[screen].width);
            int height = std::max(1, scene.place[screen].height);
            cairo_surface_t* surface = drawIdleClock(text.time, text.date, width, height);
            int rgbaWidth = 0, rgbaHeight = 0;
            auto rgba = idleRGBA(surface, rgbaWidth, rgbaHeight);
            if (surface)
                cairo_surface_destroy(surface);
            TextureId next = rgba.empty() ? 0 : this->screen.addTexture(rgbaWidth, rgbaHeight, rgba.data(), rgbaWidth * 4);
            if (clockTextures[screen])
                this->screen.removeTexture(clockTextures[screen]);
            clockTextures[screen] = next;
        }
        clockShown = text;
        say("idle: clock shows " + text.time + ", " + text.date);
        return true;
    }

    void applyApd(bool hold)
    {
        if (hold == apdAsked)
            return;
        apdAsked = hold;
        uint32_t on = 0;
        if (hold && IMIsAPDEnabled(&on) == 0 && on) {
            Media::ScreenWake::apdHeldElsewhere() = true;
            IMDisableAPD();
            apdHeld = true;
            say("idle: auto power-down held off while the screensaver shows and audio plays");
        } else if (!hold && apdHeld) {
            IMEnableAPD();
            Media::ScreenWake::apdHeldElsewhere() = false;
            apdHeld = false;
            say("idle: auto power-down back to the system's");
        }
    }
};

namespace {

uint32_t released(void*)
{
    auto* state = sharedState.load();
    if (!state)
        return 0;
    state->manager->homeReleased();
    state->screen.removeCover();
    state->coverUp = false;
    return 0;
}

uint32_t acquired(void*)
{
    if (auto* state = sharedState.load())
        state->manager->homeAcquired();
    return 0;
}

LayerQuad quadAt(const IdleRect& place, TextureId texture, float alpha)
{
    LayerQuad quad;
    uint32_t color = 0xffffff00u | static_cast<uint32_t>(std::clamp(alpha, 0.0f, 1.0f) * 255 + 0.5f);
    float left = place.x, top = place.y, right = place.x + place.width, bottom = place.y + place.height;
    quad.corners[0] = { left, top, 0, 0, color };
    quad.corners[1] = { right, top, 1, 0, color };
    quad.corners[2] = { right, bottom, 1, 1, color };
    quad.corners[3] = { left, bottom, 0, 1, color };
    quad.texture = texture;
    quad.blend = LayerBlend::Over;
    return quad;
}

} // namespace

IdleScreen::IdleScreen(Screen& screen, bool appOn, std::function<void(const std::string&)> log, double appSeconds)
    : m_state(std::make_unique<State>(screen, std::move(log)))
{
    auto& state = *m_state;
    state.settings = IdleSettings::read(appOn, getenv, appSeconds);
    IdleManager::Hooks hooks;
    hooks.now = nowMs;
    hooks.log = state.log;
    if (state.settings.on)
        hooks.players = [&state] { return state.players(); };
    state.manager = std::make_unique<IdleManager>(state.settings, std::move(hooks), static_cast<uint32_t>(OSGetSystemTime()));
    state.manager->setScreen(IdleManager::kTV, screen.pageWidth(), screen.pageHeight());
    if (!state.settings.on)
        return;
    sharedManager = state.manager.get();
    screen.setInputFilter([&state](const VPADStatus& status) {
        IdleManager::GamePad sample;
        sample.hold = status.hold;
        sample.touched = status.tpNormal.touched;
        sample.sticks[0] = status.leftStick.x;
        sample.sticks[1] = status.leftStick.y;
        sample.sticks[2] = status.rightStick.x;
        sample.sticks[3] = status.rightStick.y;
        sample.gyro[0] = status.gyro.x;
        sample.gyro[1] = status.gyro.y;
        sample.gyro[2] = status.gyro.z;
        sample.acc[0] = status.accelorometer.acc.x;
        sample.acc[1] = status.accelorometer.acc.y;
        sample.acc[2] = status.accelorometer.acc.z;
        return state.manager->gamePad(sample);
    });
    sharedState = &state;
    ProcUIRegisterCallback(PROCUI_CALLBACK_RELEASE, released, nullptr, 100);
    ProcUIRegisterCallback(PROCUI_CALLBACK_ACQUIRE, acquired, nullptr, 100);
}

IdleScreen::~IdleScreen()
{
    auto& state = *m_state;
    if (sharedManager == state.manager.get())
        sharedManager = nullptr;
    {
        std::lock_guard<std::mutex> locker(sharedStateLock);
        if (sharedState == &state)
            sharedState = nullptr;
    }
    state.screen.setInputFilter(nullptr);
    state.screen.removeCover();
    state.quitting.store(true);
    state.fetchThread.join();
    if (state.apdHeld) {
        IMEnableAPD();
        Media::ScreenWake::apdHeldElsewhere() = false;
    }
    for (TextureId texture : { state.image, state.cardTextures[0], state.cardTextures[1], state.clockTextures[0], state.clockTextures[1] }) {
        if (texture)
            state.screen.removeTexture(texture);
    }
    for (cairo_surface_t* surface : { state.logo, state.art, state.fetched }) {
        if (surface)
            cairo_surface_destroy(surface);
    }
}

void IdleScreen::showImage(const std::string& png)
{
    auto& state = *m_state;
    if (!state.settings.on)
        return;
    cairo_surface_t* image = pngSurfaceFromFile(png);
    int width = 0, height = 0;
    auto rgba = cairo_surface_status(image) == CAIRO_STATUS_SUCCESS ? idleRGBA(image, width, height) : std::vector<uint8_t>();
    cairo_surface_destroy(image);
    state.image = rgba.empty() ? 0 : state.screen.addTexture(width, height, rgba.data(), width * 4);
    if (state.image)
        state.manager->setAsset(static_cast<float>(width) / height, 0.25f);
    state.say("idle: screensaver shows " + png + (state.image ? "" : ", which didn't load: black only"));
}

void IdleScreen::showCard(const std::string& logoPng)
{
    auto& state = *m_state;
    if (!state.settings.on)
        return;
    state.card = true;
    state.logo = pngSurfaceFromFile(logoPng);
    if (cairo_surface_status(state.logo) != CAIRO_STATUS_SUCCESS) {
        cairo_surface_destroy(state.logo);
        state.logo = nullptr;
    }
    state.manager->setAsset(kIdleCardAspect, kIdleCardShare);
    state.say(std::string("idle: screensaver shows the now playing card") + (state.logo ? "" : ", no logo"));
}

void IdleScreen::showClock(std::function<ClockText()> clock)
{
    auto& state = *m_state;
    if (!state.settings.on)
        return;
    state.clock = std::move(clock);
    state.manager->setAsset(kIdleClockAspect, 0.4f);
    state.say("idle: screensaver shows the date and time");
}

void IdleScreen::setArtFetch(const std::string& caFile, const std::string& userAgent)
{
    std::lock_guard<std::mutex> sharedLocker(sharedStateLock);
    auto* state = sharedState.load();
    if (!state)
        return;
    std::lock_guard<std::mutex> locker(state->artLock);
    state->caFile = caFile;
    state->userAgent = userAgent;
}

void IdleScreen::frame()
{
    auto& state = *m_state;
    if (!state.settings.on)
        return;
    auto& manager = *state.manager;
    manager.tick();
    state.applyApd(manager.holdApd());
    IdleScene scene = manager.scene();
    uint32_t version = 0;
    IdleCard content;
    if (state.card) {
        content = manager.card(version);
        state.runFetches(content.artUrl);
    }
    if (!scene.up) {
        state.clockAskedAt = -1e9;
        if (state.coverUp) {
            state.screen.removeCover();
            state.coverUp = false;
        }
        return;
    }
    bool redrawn = state.card && state.drawCard(scene, content, version);
    if (state.clock && state.drawClock(scene))
        redrawn = true;
    if (scene.serial == state.serial && state.coverUp && !redrawn)
        return;
    state.serial = scene.serial;
    std::vector<LayerQuad> quads[2];
    for (int screen : { 0, 1 }) {
        TextureId texture = state.card ? state.cardTextures[screen] : state.clock ? state.clockTextures[screen] : state.image;
        if (texture && scene.alpha > 0)
            quads[screen].push_back(quadAt(scene.place[screen], texture, scene.alpha));
    }
    state.screen.setCover(std::move(quads[0]), std::move(quads[1]));
    state.coverUp = true;
}

IdleManager& IdleScreen::manager()
{
    return *m_state->manager;
}

IdleManager* IdleScreen::shared()
{
    return sharedManager;
}

void showNotice(Screen& screen, const std::string& headline, const std::string& reason, const std::string& hint)
{
    std::vector<LayerQuad> quads[2];
    for (int which : { 0, 1 }) {
        int width = which == 0 ? screen.pageWidth() : 854;
        int height = which == 0 ? screen.pageHeight() : 480;
        cairo_surface_t* drawn = drawNotice(headline, reason, hint, width, height);
        int rgbaWidth = 0, rgbaHeight = 0;
        auto rgba = idleRGBA(drawn, rgbaWidth, rgbaHeight);
        cairo_surface_destroy(drawn);
        TextureId texture = rgba.empty() ? 0 : screen.addTexture(rgbaWidth, rgbaHeight, rgba.data(), rgbaWidth * 4);
        if (texture)
            quads[which].push_back(quadAt({ 0, 0, width, height }, texture, 1));
    }
    screen.setCover(std::move(quads[0]), std::move(quads[1]));
}

} // namespace Present
