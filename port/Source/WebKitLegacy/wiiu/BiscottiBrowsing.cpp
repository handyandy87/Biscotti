/*
 * BiscottiBrowsing.h's Tab over a View's WebPage.
 */

#include "WebKit.h"
#include "BiscottiBrowsing.h"

#include "BackForwardList.h"
#include "Bridge.h"
#include "NetworkStorageSessionMap.h"
#include "PopupMenu.h"
#include "Pressable.h"
#include "StorageTracker.h"
#include "WebApplicationCache.h"
#include "WebDatabaseProvider.h"
#include "WebPage.h"
#include "WebProcess.h"
#include <JavaScriptCore/JSContextRef.h>
#include <JavaScriptCore/JSLock.h>
#include <JavaScriptCore/JSObjectRef.h>
#include <JavaScriptCore/JSValueRef.h>
#include <JavaScriptCore/VM.h>
#include <JavaScriptCore/Watchdog.h>
#include <WebCore/AuthenticationChallenge.h>
#include <WebCore/AuthenticationClient.h>
#include <WebCore/ApplicationCacheStorage.h>
#include <WebCore/CaptionUserPreferences.h>
#include <WebCore/CertificateInfo.h>
#include <WebCore/CertificateSummary.h>
#include <WebCore/CommonVM.h>
#include <WebCore/Credential.h>
#include <WebCore/CookieJar.h>
#include <WebCore/CurlCacheManager.h>
#include <WebCore/CurlContext.h>
#include <WebCore/CurlProxySettings.h>
#include <WebCore/Document.h>
#include <WebCore/DocumentFullscreen.h>
#include <WebCore/Editor.h>
#include <WebCore/Element.h>
#include <WebCore/Event.h>
#include <WebCore/ElementInlines.h>
#include <WebCore/EventHandler.h>
#include <WebCore/FileChooser.h>
#include <WebCore/FocusController.h>
#include <WebCore/FrameLoader.h>
#include <WebCore/FrameSelection.h>
#include <WebCore/FrameTree.h>
#include <WebCore/HstsStoreWiiU.h>
#include <WebCore/HTMLMediaElement.h>
#include <WebCore/HTMLFormControlElement.h>
#include <WebCore/HTMLFrameOwnerElement.h>
#include <WebCore/HTMLInputElement.h>
#include <WebCore/HTMLNames.h>
#include <WebCore/HTMLVideoElement.h>
#include <WebCore/HitTestResult.h>
#include <WebCore/ImageDecoder.h>
#include <WebCore/JSDOMGlobalObject.h>
#include <WebCore/LocalFrame.h>
#include <WebCore/LocalFrameInlines.h>
#include <WebCore/LocalFrameView.h>
#include <WebCore/MediaError.h>
#include <WebCore/MediaPlayer.h>
#include <WebCore/MediaPlayerPrivateWiiU.h>
#include <WebCore/MediaStartsWiiU.h>
#include <WebCore/MemoryCache.h>
#include <WebCore/NetworkStorageSession.h>
#include <WebCore/Page.h>
#include <WebCore/SecurityOrigin.h>
#include <WebCore/SessionHostsWiiU.h>
#include <WebCore/PageGroup.h>
#include <WebCore/PODInterval.h>
#include <WebCore/PopupMenuClient.h>
#include <WebCore/ProtectionSpace.h>
#include <WebCore/RenderBlock.h>
#include <WebCore/RenderMedia.h>
#include <WebCore/RenderObjectInlines.h>
#include <WebCore/RenderStyleInlines.h>
#include <WebCore/ResourceError.h>
#include <WebCore/ResourceRequest.h>
#include <WebCore/ResourceResponse.h>
#include <WebCore/Settings.h>
#include <WebCore/SharedBuffer.h>
#include <WebCore/TextTrack.h>
#include <WebCore/TextTrackList.h>
#include <WebCore/TimeRanges.h>
#include <WebCore/TypedElementDescendantIteratorInlines.h>
#include <WebCore/UserGestureIndicator.h>
#include <WebCore/VTTCue.h>
#include <WebCore/VideoHoleWiiU.h>
#include <WebCore/VisibleSelection.h>
#include <algorithm>
#include <cairo.h>
#include <cmath>
#include <coreinit/debug.h>
#include <cstdlib>
#include <cstring>
#include <optional>
#include <unordered_map>
#include <unordered_set>
#include <wtf/Language.h>
#include <wiiucompat.h>
#include <wtf/NeverDestroyed.h>
#include <wtf/text/MakeString.h>

// With WEBKIT_BROWSING_LOG set to anything but 0, failed loads and the script time limit go to the
// system log.
static bool browsingLog()
{
    static bool enabled = [] {
        const char* value = getenv("WEBKIT_BROWSING_LOG");
        return value && strcmp(value, "0");
    }();
    return enabled;
}

namespace Biscotti {

using namespace WebCore;

namespace {

String toString(const std::string& string)
{
    return String::fromUTF8(string.c_str());
}

std::string toStdString(const String& string)
{
    auto utf8 = string.utf8();
    return std::string(utf8.data(), utf8.length());
}

// WEBKIT_BEFOREUNLOAD=0 in the environment lets a page leave without the app's leaveSite question.
static bool beforeUnloadOn()
{
    static const bool on = [] {
        const char* value = getenv("WEBKIT_BEFOREUNLOAD");
        bool on = !value || strcmp(value, "0");
        OSReport("browsing: leave-site prompt %s\n", on ? "on" : "off (WEBKIT_BEFOREUNLOAD=0)");
        return on;
    }();
    return on;
}

#if ENABLE(VIDEO)
// WEBKIT_MEDIA_CONTROLS=0 in the environment leaves an app's own media controls nothing to draw.
bool mediaControlsOn()
{
    static const bool on = [] {
        const char* value = getenv("WEBKIT_MEDIA_CONTROLS");
        bool on = !value || strcmp(value, "0");
        OSReport("media: element state for the app's controls %s\n", on ? "on" : "off (WEBKIT_MEDIA_CONTROLS=0)");
        return on;
    }();
    return on;
}

// WEBKIT_FULLSCREEN=0 in the environment leaves the Fullscreen API out of every page, even in a Tab
// whose app shows fullscreen.
bool fullscreenOn()
{
    static const bool on = [] {
        const char* value = getenv("WEBKIT_FULLSCREEN");
        bool on = !value || strcmp(value, "0");
        OSReport("media: the Fullscreen API %s\n", on ? "for pages whose app shows fullscreen, WEBKIT_FULLSCREEN=0 to turn it off" : "off (WEBKIT_FULLSCREEN=0)");
        return on;
    }();
    return on;
}

// Each media element in the page and its frames.
template<typename Function>
void forEachMediaElement(Page& page, const Function& function)
{
    for (RefPtr frame = &page.mainFrame(); frame; frame = frame->tree().traverseNext()) {
        RefPtr localFrame = dynamicDowncast<LocalFrame>(*frame);
        RefPtr document = localFrame ? localFrame->document() : nullptr;
        if (document)
            document->forEachMediaElement([&](HTMLMediaElement& element) { function(element); });
    }
}

// The element's player when it's the Wii U's own.
static MediaPlayerPrivateWiiU* wiiuPlayer(HTMLMediaElement& element)
{
    MediaPlayer* player = element.player();
    auto* engine = player ? player->playerPrivate() : nullptr;
    if (!engine || engine->mediaPlayerType() != MediaPlayerType::WiiU)
        return nullptr;
    return static_cast<MediaPlayerPrivateWiiU*>(engine);
}

// The element's subtitles and captions tracks in the order textTracks lists them.
static Vector<RefPtr<TextTrack>> captionTracksOf(HTMLMediaElement& element)
{
    Vector<RefPtr<TextTrack>> tracks;
    auto* list = element.textTracks();
    for (unsigned index = 0; list && index < list->length(); ++index) {
        RefPtr track = list->item(index);
        if (track && (track->kind() == TextTrack::Kind::Subtitles || track->kind() == TextTrack::Kind::Captions))
            tracks.append(track);
    }
    return tracks;
}

static double settingOrNaN(const VTTCue::LineAndPositionSetting& setting)
{
    return WTF::switchOn(setting, [](double value) { return value; }, [](VTTCue::AutoKeyword) { return static_cast<double>(NAN); });
}

// The showing track's cues active now, in the order they start. WebCore keeps them up to date as
// the time moves whether or not anything draws them.
static void describeCaptions(HTMLMediaElement& element, MediaElement& described)
{
    auto tracks = captionTracksOf(element);
    described.captionTracks = tracks.size();
    for (auto& track : tracks)
        described.captionInfo.push_back({ toStdString(track->label()), toStdString(track->validBCP47Language()) });
    for (size_t index = 0; index < tracks.size(); ++index) {
        if (tracks[index]->mode() == TextTrack::Mode::Showing && described.captionTrack < 0)
            described.captionTrack = index;
    }
    if (described.captionTrack < 0)
        return;
    RefPtr showing = tracks[described.captionTrack];
    for (auto& interval : element.currentlyActiveCues()) {
        RefPtr cue = dynamicDowncast<VTTCue>(interval.data());
        if (!cue || cue->track() != showing.get())
            continue;
        MediaCue out;
        out.text = toStdString(cue->text());
        out.line = settingOrNaN(cue->line());
        out.snapToLines = cue->snapToLines();
        out.lineAlign = static_cast<int>(cue->lineAlign());
        out.position = settingOrNaN(cue->position());
        out.positionAlign = static_cast<int>(cue->positionAlign());
        out.size = cue->size();
        out.align = static_cast<int>(cue->align());
        out.vertical = cue->vertical() != VTTCue::DirectionSetting::Horizontal;
        out.startTime = cue->startTime();
        described.cues.push_back(std::move(out));
    }
    std::stable_sort(described.cues.begin(), described.cues.end(), [](auto& a, auto& b) { return a.startTime < b.startTime; });
}

// The CC button's pick, the way a page's script picks one: that track showing and the other
// subtitles and captions tracks disabled.
static void showCaptionTrack(HTMLMediaElement& element, int pick)
{
    auto tracks = captionTracksOf(element);
    for (size_t index = 0; index < tracks.size(); ++index) {
        if (static_cast<int>(index) != pick)
            tracks[index]->setMode(TextTrack::Mode::Disabled);
    }
    if (pick >= 0 && pick < static_cast<int>(tracks.size()))
        tracks[pick]->setMode(TextTrack::Mode::Showing);
    OSReport("media: captions %s on element %llu, %u tracks\n", pick >= 0 ? "on" : "off",
        static_cast<unsigned long long>(element.identifier().toUInt64()), static_cast<unsigned>(tracks.size()));
}

MediaElement describe(HTMLMediaElement& element)
{
    MediaElement described;
    described.id = element.identifier().toUInt64();
    auto* frame = element.document().frame();
    // A playing element's box is read after a layout, since play() and the screen changing hands invalidate its style.
    if (!element.paused() && frame && frame->view())
        element.document().updateLayout();
    // A RenderMedia, which is a RenderBox.
    RenderBox* box = element.renderer();
    described.rendered = box != nullptr;
    described.settled = !frame || !frame->view() || (!element.document().needsStyleRecalc() && !frame->view()->needsLayout());
    if (box && frame && frame->view()) {
        auto content = box->localToAbsoluteQuad(FloatRect(box->contentBoxRect())).enclosingBoundingBox();
        auto rect = frame->view()->contentsToRootView(content);
        described.box = { rect.x(), rect.y(), rect.width(), rect.height() };
        IntRect inView(0, 0, frame->view()->width(), frame->view()->height());
        described.inViewport = !rect.isEmpty() && inView.intersects(rect);
        described.shown = box->style().visibility() == Visibility::Visible && described.inViewport;
    }
    described.mediaDocument = element.document().isMediaDocument() && !element.document().ownerElement();
    described.video = element.isVideo();
    described.controls = element.controls();
    described.playsInline = element.hasAttributeWithoutSynchronization(HTMLNames::playsinlineAttr)
        || element.hasAttributeWithoutSynchronization(HTMLNames::webkit_playsinlineAttr);
    described.screen = videoHole() == &element;
#if ENABLE(FULLSCREEN_API)
    if (RefPtr fullscreen = element.document().fullscreen().fullscreenElement()) {
        described.fullscreen = fullscreen == &element || fullscreen->contains(element);
        described.fullscreenAround = fullscreen != &element && fullscreen->contains(element);
    }
#endif
    described.paused = element.paused();
    described.rate = element.playbackRate();
    described.ended = element.ended();
    described.seeking = element.seeking();
    described.readyState = static_cast<int>(element.readyState());
    described.networkState = static_cast<int>(element.networkState());
    if (auto* error = element.error())
        described.error = error->code();
    described.hasVideo = element.hasVideo();
    described.hasAudio = element.hasAudio();
    if (RefPtr video = dynamicDowncast<HTMLVideoElement>(element)) {
        described.videoWidth = video->videoWidth();
        described.videoHeight = video->videoHeight();
    }
    if (auto* wiiu = wiiuPlayer(element)) {
        described.qualityUp = wiiu->hasHigherQuality();
        auto qualities = wiiu->qualities();
        for (auto& variant : qualities.variants)
            described.qualities.push_back({ variant.name, variant.width, variant.height, variant.bandwidth, variant.frameRate });
        described.quality = qualities.playing;
        described.autoQuality = qualities.automatic;
        described.maxRate = wiiu->maxRate();
        auto audio = wiiu->audioTracks();
        for (auto& track : audio.tracks)
            described.audioInfo.push_back({ track.label, track.language });
        described.audioTrack = audio.playing;
    }
    described.loop = element.loop();
    static MainThreadNeverDestroyed<const AtomString> playlistAttribute("data-wiiu-playlist"_s);
    described.playlist = toStdString(element.getAttribute(playlistAttribute.get()));
    described.currentTime = element.currentTime();
    described.duration = element.duration();
    described.bufferedEnd = described.currentTime;
    auto buffered = element.buffered();
    auto& ranges = buffered->ranges();
    size_t index = ranges.find(MediaTime::createWithDouble(described.currentTime));
    if (index != notFound)
        described.bufferedEnd = ranges.end(index).toDouble();
    describeCaptions(element, described);
    return described;
}
#endif

Rect toRect(const IntRect& rect)
{
    return { rect.x(), rect.y(), rect.width(), rect.height() };
}

// Hosts let through with allowCertificate(), for the Unverified state.
std::unordered_set<std::string>& allowedHosts()
{
    static std::unordered_set<std::string> hosts;
    return hosts;
}

std::string subjectOf(const CertificateInfo::Certificate& certificate)
{
    auto summary = CertificateInfo(0, CertificateInfo::CertificateChain { certificate }).summary();
    return summary ? toStdString(summary->subject) : std::string();
}

bool toCertificate(const CertificateInfo& info, Certificate& certificate)
{
    auto& chain = info.certificateChain();
    if (chain.isEmpty())
        return false;
    certificate = { };
    certificate.subject = subjectOf(chain.first());
    if (chain.size() > 1)
        certificate.issuer = subjectOf(chain[1]);
    certificate.root = subjectOf(chain.last());
    if (auto summary = info.summary()) {
        certificate.notBefore = static_cast<int64_t>(summary->validFrom.seconds());
        certificate.notAfter = static_cast<int64_t>(summary->validUntil.seconds());
    }
    certificate.error = info.verificationError();
    if (certificate.error)
        certificate.errorText = toStdString(info.verificationErrorDescription());
    return true;
}

} // namespace

struct Tab::Impl {
    Impl(int width, int height, ViewClient&& viewClient, TabClient&& tabClient, uint32_t* pixels, int stride)
        : view(width, height, std::move(viewClient), pixels, stride)
        , client(std::move(tabClient))
    {
    }

    LocalFrame* mainFrame() { return page->mainFrame(); }

    std::string host()
    {
        auto* frame = mainFrame();
        return frame && frame->document() ? toStdString(frame->document()->url().host().toString()) : std::string();
    }

    Security currentSecurity()
    {
        auto* frame = mainFrame();
        if (!frame || !frame->document() || !frame->document()->url().protocolIs("https"_s))
            return Security::None;
        if (page->getCertificate().verificationError() || allowedHosts().count(host()))
            return Security::Unverified;
        return insecureContent ? Security::InsecureContent : Security::Secure;
    }

    void updateSecurity()
    {
        auto now = currentSecurity();
        if (now == security)
            return;
        security = now;
        if (client.securityChanged)
            client.securityChanged(now);
    }

    void decodeIcon(RefPtr<SharedBuffer>&& data)
    {
        if (!data || !client.iconChanged)
            return;
        auto decoder = ImageDecoder::create(*data, { }, AlphaOption::Premultiplied, GammaAndColorProfileOption::Applied);
        if (!decoder)
            return;
        decoder->setData(*data, true);
        auto image = decoder->frameCount() ? decoder->createFrameImageAtIndex(0) : nullptr;
        if (!image)
            return;
        cairo_surface_t* surface = image.get();
        if (cairo_surface_get_type(surface) != CAIRO_SURFACE_TYPE_IMAGE)
            return;
        cairo_surface_flush(surface);
        int width = cairo_image_surface_get_width(surface);
        int height = cairo_image_surface_get_height(surface);
        int stride = cairo_image_surface_get_stride(surface);
        auto* bytes = cairo_image_surface_get_data(surface);
        std::vector<uint32_t> pixels(width * height);
        for (int row = 0; row < height; ++row)
            memcpy(&pixels[row * width], bytes + row * stride, width * 4);
        client.iconChanged(pixels.data(), width, height);
    }

    // Forgets the questions the page before this one left waiting, without answering them: its loads
    // are over, and an answer now would reach whatever replaced them.
    void forgetPending()
    {
        challenge = std::nullopt;
        resubmission = { };
    }

    // WEBKIT_MEDIA_SESSION=0 in the environment leaves navigator.mediaSession out.
    static bool sessionWanted()
    {
        static const bool on = [] {
            const char* value = getenv("WEBKIT_MEDIA_SESSION");
            return !value || strcmp(value, "0");
        }();
        return on && mediaControlsOn();
    }

    void releaseSession()
    {
        sessionCalls.revoke();
        sessionActions.clear();
        sessionLogged.clear();
        if (!sessionRun)
            return;
        JSValueUnprotect(sessionContext, sessionRun);
        JSGlobalContextRelease(sessionContext);
        sessionRun = nullptr;
        sessionContext = nullptr;
    }

    // Gives the page navigator.mediaSession, for the player's previous and next buttons.
    void installSession()
    {
        releaseSession();
        if (!sessionWanted())
            return;
        auto context = page->topLevelFrame().jsContext();
        if (!context)
            return;
        JSObjectRef run = nullptr;
        auto error = installMediaSession(context, &sessionActions, &run, &sessionCalls);
        if (!error.empty()) {
            OSReport("media session: not installed on %s: %s\n", host().c_str(), error.c_str());
            return;
        }
        if (!run)
            return;
        sessionRun = run;
        sessionContext = JSGlobalContextRetain(context);
    }

    // Runs the page's handler for action. False when it has none.
    bool runSession(const char* action, double amount = -1)
    {
        if (!sessionRun) {
            OSReport("media session: no %s handler, no navigator.mediaSession on this page\n", action);
            return false;
        }
        bool handled = false;
        auto error = runMediaSession(sessionContext, sessionRun, action, amount, &handled);
        if (!error.empty())
            OSReport("media session: the page's %s handler threw: %s\n", action, error.c_str());
        else
            OSReport("media session: %s %s\n", action, handled ? "ran the page's handler" : "has no handler on this page");
        return handled;
    }

    // Logs what the page's handlers are once they change, and says whether action has one.
    bool sessionHas(const char* action)
    {
        if (sessionActions != sessionLogged) {
            sessionLogged = sessionActions;
            OSReport("media session: handlers on %s now %s\n", host().c_str(), sessionActions.empty() ? "none" : sessionActions.c_str());
        }
        std::string list = "," + sessionActions + ",";
        return list.find(std::string(",") + action + ",") != std::string::npos;
    }

    View view;
    TabClient client;
    WebKit::WebPage* page { nullptr };
    // navigator.mediaSession on the page shown now: the actions with a handler, as the page last
    // set them and as last logged, and the function that runs one, with its context.
    std::string sessionActions;
    std::string sessionLogged;
    JSObjectRef sessionRun { nullptr };
    JSGlobalContextRef sessionContext { nullptr };
    // The page's report function, which points at sessionActions.
    BridgeCalls sessionCalls;
    bool insecureContent { false };
    Security security { Security::None };
    std::optional<AuthenticationChallenge> challenge;
    FramePolicyFunction resubmission;
    RefPtr<WebKit::PopupMenuMorphOS> popup;
    // The URL a window's opening with, between asking whether it can and making it.
    String openingURL;
    bool openingGesture { true };
    bool openingVisible { true };
    // The word selectAt() started from, for an extend to run from.
    VisibleSelection selectionStart;
};

namespace {

// The client of the Tab a page belongs to, for JavaScriptCore's watchdog, which only knows the
// script's global object.
std::unordered_map<WebKit::WebPage*, TabClient*>& clientsByPage()
{
    static std::unordered_map<WebKit::WebPage*, TabClient*> clients;
    return clients;
}

} // namespace

Tab::Tab(int width, int height, ViewClient&& viewClient, TabClient&& tabClient, uint32_t* pixels, int stride)
    : m_impl(new Impl(width, height, std::move(viewClient), std::move(tabClient), pixels, stride))
{
    auto* impl = m_impl;
    impl->page = &impl->view.page();
    auto& page = *impl->page;
    clientsByPage()[impl->page] = &impl->client;

    // Each window object the main frame makes gets navigator.mediaSession after what the View puts
    // on it.
    auto clearedWindow = std::move(page._fDidClearMainWindowObject);
    page._fDidClearMainWindowObject = [impl, clearedWindow = std::move(clearedWindow)] {
        if (clearedWindow)
            clearedWindow();
        impl->installSession();
    };

    page._fCloseWindow = [impl] {
        if (impl->client.windowClosed)
            impl->client.windowClosed();
    };

    // Each load the main frame commits starts the security state over.
    auto changedURL = std::move(page._fChangedURL);
    page._fChangedURL = [impl, changedURL = std::move(changedURL)](const String& url) {
        impl->insecureContent = false;
        impl->forgetPending();
        impl->updateSecurity();
        if (changedURL)
            changedURL(url);
    };
    page._fDidLoadInsecureContent = [impl] {
        impl->insecureContent = true;
        impl->updateSecurity();
    };
    auto failed = std::move(page._fDidFailWithError);
    page._fDidFailWithError = [impl, failed = std::move(failed)](const ResourceError& error) {
        auto info = error.certificateInfo();
        if (browsingLog()) {
            // Addresses lose their user name, password, query and fragment, which can hold a login.
            char url[512];
            char description[512];
            wiiu_diag_cut_addresses(url, sizeof(url), error.failingURL().string().utf8().data());
            wiiu_diag_cut_addresses(description, sizeof(description), error.localizedDescription().utf8().data());
            OSReport("engine: load failed, type %d, %s %d, %s, %s, %s\n", static_cast<int>(error.type()), error.domain().utf8().data(),
                error.errorCode(), url, description, info ? (info->verificationError() ? "certificate rejected" : "certificate fine") : "no certificate");
        }
        bool rejected = info && info->verificationError();
        if (rejected && impl->client.certificateRejected) {
            Certificate certificate;
            toCertificate(*info, certificate);
            impl->client.certificateRejected(toStdString(error.failingURL().string()), toStdString(error.failingURL().host().toString()), certificate);
        } else if (!rejected && !error.isCancellation() && !error.isNull() && error.type() != ResourceError::Type::AccessControl && impl->client.pageFailed) {
            // AccessControl is a load handed off another way, like a download, not a failure.
            int curlError = error.domain() == "CurlErrorDomain"_s ? error.errorCode() : 0;
            impl->client.pageFailed(toStdString(error.failingURL().string()), toStdString(error.localizedDescription()), curlError);
        }
        if (failed)
            failed(error);
    };

    if (impl->client.httpErrorEmpty) {
        page._fHTTPErrorEmpty = [impl](const URL& url, int status) {
            impl->client.httpErrorEmpty(toStdString(url.string()), status);
        };
    }

    page._fHistoryChanged = [impl] {
        if (impl->client.historyChanged)
            impl->client.historyChanged();
    };
    page._fProgressStarted = [impl] {
        if (impl->client.progress)
            impl->client.progress(0);
    };
    page._fProgressUpdated = [impl](float progress) {
        if (impl->client.progress)
            impl->client.progress(progress);
    };
    page._fProgressFinished = [impl] {
        if (impl->client.progress)
            impl->client.progress(1);
    };
    page._fFavIconLoad = [impl](const URL&) {
        return static_cast<bool>(impl->client.iconChanged);
    };
    page._fFavIconLoaded = [impl](RefPtr<SharedBuffer>&& data, const URL&) {
        impl->decodeIcon(WTFMove(data));
    };

    // WebCore asks whether a window can open, then for its page.
    page._fCanOpenWindow = [impl](const String& url, const WindowFeatures&, bool userGesture, bool askerVisible) {
        if (!impl->client.newWindow && !impl->client.newWindowFor)
            return false;
        impl->openingURL = url;
        impl->openingGesture = userGesture;
        impl->openingVisible = askerVisible;
        return true;
    };
    page._fDoOpenWindow = [impl]() -> WebCore::Page* {
        auto url = toStdString(std::exchange(impl->openingURL, String()));
        Tab* tab = impl->client.newWindowFor
            ? impl->client.newWindowFor(url, impl->openingGesture, impl->openingVisible)
            : impl->client.newWindow(url);
        if (impl->client.newWindowFor)
            OSReport("browsing: window request gesture %s, asker %s, %s\n", impl->openingGesture ? "yes" : "no", impl->openingVisible ? "showing" : "hidden", tab ? "opened" : "turned down");
        return tab ? tab->m_impl->page->corePage() : nullptr;
    };

    page._fConfirm = [impl](const String& message) {
        return impl->client.confirm && impl->client.confirm(toStdString(message));
    };
    if (impl->client.leaveSite && beforeUnloadOn()) {
        page._fBeforeUnload = [impl](const String& message) {
            bool leave = impl->client.leaveSite(toStdString(message));
            OSReport("browsing: leave-site prompt, page %s\n", leave ? "leaves" : "stays");
            return leave;
        };
    }
    page._fPrompt = [impl](const String& message, const String& defaultText, String& result) {
        std::string text;
        if (!impl->client.prompt || !impl->client.prompt(toStdString(message), toStdString(defaultText), text))
            return false;
        result = toString(text);
        return true;
    };
    page._fAuthChallenge = [impl](const AuthenticationChallenge& challenge) {
        if (!impl->client.authenticationRequested)
            return false;
        if (impl->challenge) {
            auto previous = std::exchange(impl->challenge, std::nullopt);
            if (auto* authenticationClient = previous->authenticationClient())
                authenticationClient->receivedCancellation(*previous);
        }
        impl->challenge = challenge;
        auto& space = challenge.protectionSpace();
        impl->client.authenticationRequested(toStdString(space.host()), toStdString(space.realm()), space.isProxy());
        return true;
    };
    page._fFormResubmission = [impl](FramePolicyFunction&& function) {
        if (!impl->client.formResubmissionRequested) {
            function(PolicyAction::Use);
            return;
        }
        if (impl->resubmission)
            std::exchange(impl->resubmission, { })(PolicyAction::Ignore);
        impl->resubmission = WTFMove(function);
        impl->client.formResubmissionRequested();
    };
    page._fPolicyCancelled = [impl] {
        impl->resubmission = { };
    };
    page._fPopup = [impl](WebKit::PopupMenuMorphOS& popup, const IntRect& box) {
        auto* popupClient = popup.client();
        if (!impl->client.popupOpened || !popupClient) {
            popup.choose(-1);
            return;
        }
        if (impl->popup && impl->popup != &popup)
            std::exchange(impl->popup, nullptr)->choose(-1);
        impl->popup = &popup;
        Popup list;
        list.box = toRect(box);
        for (int index = 0; index < popupClient->listSize(); ++index) {
            PopupItem item;
            if (popupClient->itemIsSeparator(index))
                item.kind = PopupItem::Kind::Separator;
            else if (popupClient->itemIsLabel(index))
                item.kind = PopupItem::Kind::Group;
            item.text = toStdString(popupClient->itemText(index));
            item.enabled = popupClient->itemIsEnabled(index);
            list.items.push_back(std::move(item));
        }
        list.selected = popupClient->selectedIndex();
        impl->client.popupOpened(list);
    };
    page._fPopupClosed = [impl](WebKit::PopupMenuMorphOS& popup) {
        if (impl->popup != &popup)
            return;
        impl->popup = nullptr;
        if (impl->client.popupClosed)
            impl->client.popupClosed();
    };

    page._fFile = [impl](FileChooser& chooser) {
        auto& settings = chooser.settings();
        auto accept = makeStringByJoining(settings.acceptMIMETypes, ","_s);
        auto extensions = makeStringByJoining(settings.acceptFileExtensions, ","_s);
        if (!accept.isEmpty() && !extensions.isEmpty())
            accept = makeString(accept, ',', extensions);
        else if (accept.isEmpty())
            accept = extensions;
        chooser.cancelFileChoosing();
        if (impl->client.fileChooserRefusedFor)
            impl->client.fileChooserRefusedFor(toStdString(accept));
        else if (impl->client.fileChooserRefused)
            impl->client.fileChooserRefused();
    };
    page._fDownloadAsk = [impl](const ResourceResponse& response, const ResourceRequest& request, const String&, FramePolicyFunction&& function) {
        function(PolicyAction::Ignore);
        if (impl->client.downloadRefusedFor)
            impl->client.downloadRefusedFor(toStdString(request.url().string()), toStdString(response.mimeType()));
        else if (impl->client.downloadRefused)
            impl->client.downloadRefused(toStdString(request.url().string()));
    };
    page._fDownload = [impl](const URL& url, const String&) {
        if (impl->client.downloadRefused)
            impl->client.downloadRefused(toStdString(url.string()));
    };
    // Set only with a handler, so a Tab without one keeps the download and text paths.
    if (impl->client.pdfRefused) {
        page._fPdfAsk = [impl](const ResourceRequest& request, FramePolicyFunction&& function) {
            function(PolicyAction::Ignore);
            impl->client.pdfRefused(toStdString(request.url().string()));
        };
    }

#if ENABLE(VIDEO)
    // A <track default> of subtitles or captions shows from the start. WebCore's own preference
    // shows forced subtitles alone, and the player has no audio language to pick any other track by.
    page.corePage()->group().ensureCaptionPreferences().setCaptionDisplayMode(CaptionUserPreferences::CaptionDisplayMode::Automatic);
#endif

#if ENABLE(VIDEO) && ENABLE(FULLSCREEN_API)
    // Only a Tab whose app shows fullscreen gives its pages the API.
    if (impl->client.fullscreenChanged && fullscreenOn()) {
        page.corePage()->settings().setFullScreenEnabled(true);
        page._fEnterFullscreen = [impl] {
            // Nothing animates on the way in, so the page is in fullscreen as soon as it asks.
            impl->page->didEnterFullscreen(true);
            impl->client.fullscreenChanged(true);
        };
        page._fExitFullscreen = [impl] {
            impl->client.fullscreenChanged(false);
        };
    }
#endif

    page._fHasAutofill = [impl] {
        if (impl->client.loginFormFocused)
            impl->client.loginFormFocused(toStdString(impl->page->autofillOrigin()));
    };
    page._fStoreAutofill = [impl](const String& user, const String& password) {
        if (impl->client.loginSubmitted)
            impl->client.loginSubmitted(toStdString(impl->page->autofillOrigin()), toStdString(user), toStdString(password));
    };
}

Tab::~Tab()
{
    m_impl->forgetPending();
    m_impl->releaseSession();
    if (m_impl->popup)
        std::exchange(m_impl->popup, nullptr)->choose(-1);
    // The app is done with this Tab, so stopping the load and leaving fullscreen don't call it back,
    // through the TabClient or the ViewClient.
    m_impl->client = TabClient();
    m_impl->page->clearDelegateCallbacks();
    m_impl->page->stop();
    clientsByPage().erase(m_impl->page);
    delete m_impl;
}

View& Tab::view()
{
    return m_impl->view;
}

std::string Tab::url()
{
    auto* frame = m_impl->mainFrame();
    return frame && frame->document() ? toStdString(frame->document()->url().string()) : std::string();
}

std::string Tab::title()
{
    auto* frame = m_impl->mainFrame();
    return frame && frame->document() ? toStdString(frame->document()->title()) : std::string();
}

bool Tab::canGoBack()
{
    return m_impl->page->canGoBack();
}

bool Tab::canGoForward()
{
    return m_impl->page->canGoForward();
}

void Tab::goBack()
{
    m_impl->page->goBack();
}

void Tab::goForward()
{
    m_impl->page->goForward();
}

void Tab::reload()
{
    m_impl->page->reload(url().c_str());
}

void Tab::stop()
{
    m_impl->page->stop();
}

bool Tab::mayClose()
{
    auto* frame = m_impl->mainFrame();
    return !frame || frame->loader().shouldClose();
}

Security Tab::security()
{
    return m_impl->currentSecurity();
}

bool Tab::certificate(Certificate& certificate)
{
    auto* frame = m_impl->mainFrame();
    if (!frame || !frame->document() || !frame->document()->url().protocolIs("https"_s))
        return false;
    return toCertificate(m_impl->page->getCertificate(), certificate);
}

void Tab::allowCertificate(const std::string& host)
{
    allowedHosts().insert(host);
    CurlContext::singleton().sslHandle().allowAnyHTTPSCertificatesForHost(toString(host));
}

void Tab::setVisible(bool visible)
{
    if (visible == m_impl->page->isVisible())
        return;
    if (!visible) {
        m_impl->page->goHidden();
        return;
    }
    m_impl->page->goVisible();
    // The buffer may hold another Tab's page by now.
    m_impl->page->invalidate();
}

void Tab::authenticate(const std::string& user, const std::string& password)
{
    auto challenge = std::exchange(m_impl->challenge, std::nullopt);
    if (!challenge)
        return;
    if (auto* authenticationClient = challenge->authenticationClient())
        authenticationClient->receivedCredential(*challenge, Credential(toString(user), toString(password), CredentialPersistence::ForSession));
}

void Tab::cancelAuthentication()
{
    auto challenge = std::exchange(m_impl->challenge, std::nullopt);
    if (!challenge)
        return;
    if (auto* authenticationClient = challenge->authenticationClient())
        authenticationClient->receivedCancellation(*challenge);
}

void Tab::resubmitForm(bool send)
{
    if (m_impl->resubmission)
        std::exchange(m_impl->resubmission, { })(send ? PolicyAction::Use : PolicyAction::Ignore);
}

void Tab::choosePopupItem(int index)
{
    if (m_impl->popup)
        std::exchange(m_impl->popup, nullptr)->choose(index);
}

HitTest Tab::hitTest(int x, int y)
{
    HitTest hit;
    auto* frame = m_impl->mainFrame();
    if (!frame || !frame->view())
        return hit;
    constexpr OptionSet<HitTestRequest::Type> type { HitTestRequest::Type::ReadOnly, HitTestRequest::Type::Active,
        HitTestRequest::Type::DisallowUserAgentShadowContent, HitTestRequest::Type::AllowChildFrameContent };
    auto result = frame->eventHandler().hitTestResultAtPoint(frame->view()->windowToContents(IntPoint(x, y)), type);
    hit.link = toStdString(result.absoluteLinkURL().string());
    if (!hit.link.empty())
        hit.linkText = toStdString(result.textContent());
    hit.image = toStdString(result.absoluteImageURL().string());
    hit.media = toStdString(result.absoluteMediaURL().string());
    hit.video = !hit.media.empty() && result.mediaIsVideo();
    hit.editable = result.isContentEditable();
    hit.selection = result.isSelected();
    return hit;
}

uint64_t View::pressableAt(int x, int y)
{
    auto* frame = page().mainFrame();
    if (!frame || !frame->view())
        return 0;
    constexpr OptionSet<HitTestRequest::Type> type { HitTestRequest::Type::ReadOnly, HitTestRequest::Type::Active,
        HitTestRequest::Type::DisallowUserAgentShadowContent, HitTestRequest::Type::AllowChildFrameContent };
    auto result = frame->eventHandler().hitTestResultAtPoint(frame->view()->windowToContents(IntPoint(x, y)), type);
    // The facts Pressable.h needs, from the hit node's element outward, a few dozen at most.
    std::vector<PressableFacts> chain;
    std::vector<Element*> elements;
    for (RefPtr node = result.innerNonSharedNode(); node && chain.size() < 32; node = node->parentNode()) {
        auto* element = dynamicDowncast<Element>(*node);
        if (!element)
            continue;
        PressableFacts facts;
        facts.tag = element->localName().convertToASCIILowercase().string().utf8().data();
        facts.role = element->attributeWithoutSynchronization(HTMLNames::roleAttr).string().utf8().data();
        if (auto* input = dynamicDowncast<HTMLInputElement>(*element))
            facts.inputType = input->type().convertToASCIILowercase().string().utf8().data();
        facts.link = element->isLink();
        facts.pointer = element->renderer() && element->renderer()->style().cursorType() == CursorType::Pointer;
        facts.disabled = element->isDisabledFormControl();
        facts.editable = element->isTextField() || element->hasEditableStyle();
        chain.push_back(std::move(facts));
        elements.push_back(element);
    }
    int target = pressableTarget(chain);
    return target < 0 ? 0 : reinterpret_cast<uintptr_t>(elements[target]);
}

Tab::Pointed Tab::pointedAt(int x, int y, Rect& rect)
{
    auto* frame = m_impl->mainFrame();
    if (!frame || !frame->view())
        return Pointed::None;
    constexpr OptionSet<HitTestRequest::Type> type { HitTestRequest::Type::ReadOnly, HitTestRequest::Type::Active,
        HitTestRequest::Type::DisallowUserAgentShadowContent, HitTestRequest::Type::AllowChildFrameContent };
    auto result = frame->eventHandler().hitTestResultAtPoint(frame->view()->windowToContents(IntPoint(x, y)), type);
    // A control inside a link is the control, the nearest of the two going outward from the node.
    RefPtr<Element> target;
    auto kind = Pointed::None;
    for (RefPtr node = result.innerNonSharedNode(); node; node = node->parentNode()) {
        auto* element = dynamicDowncast<Element>(*node);
        if (!element || !element->renderer())
            continue;
        if (is<HTMLFormControlElement>(*element)) {
            target = element;
            kind = Pointed::Control;
            break;
        }
        if (element->isLink()) {
            target = element;
            kind = Pointed::Link;
            break;
        }
    }
    if (!target)
        return Pointed::None;
    auto bounds = m_impl->page->getElementBounds(target.get());
    if (bounds.isEmpty())
        return Pointed::None;
    rect = toRect(bounds);
    return kind;
}

std::string Tab::selectedText()
{
    RefPtr document = m_impl->selectionStart.start().document();
    RefPtr frame = document && document->frame() ? document->frame() : m_impl->page->corePage()->focusController().focusedOrMainFrame();
    return frame ? toStdString(frame->editor().selectedText()) : std::string();
}

bool Tab::selectAt(int x, int y, bool extend)
{
    auto* frame = m_impl->mainFrame();
    if (!frame || !frame->view())
        return false;
    auto point = frame->view()->windowToContents(IntPoint(x, y));
    if (!extend) {
        m_impl->selectionStart = { };
        constexpr OptionSet<HitTestRequest::Type> type { HitTestRequest::Type::ReadOnly, HitTestRequest::Type::Active,
            HitTestRequest::Type::DisallowUserAgentShadowContent, HitTestRequest::Type::AllowChildFrameContent };
        auto result = frame->eventHandler().hitTestResultAtPoint(point, type);
        if (!result.absoluteLinkURL().isEmpty() || result.isContentEditable())
            return false;
    } else if (m_impl->selectionStart.isNone())
        return false;
    // The position may be in a child frame, whose own selection it goes in.
    auto position = frame->visiblePositionForPoint(point);
    RefPtr document = position.deepEquivalent().document();
    RefPtr target = document ? document->frame() : nullptr;
    if (!target)
        return false;
    VisibleSelection word(position);
    word.expandUsingGranularity(TextGranularity::WordGranularity);
    if (!extend) {
        if (!word.isRange())
            return false;
        m_impl->selectionStart = word;
    } else {
        // From whichever comes first of the first word and this one to whichever ends last. A point
        // in another frame leaves the selection as it is.
        auto& start = m_impl->selectionStart;
        if (start.start().document() != document.get())
            return true;
        auto from = word.visibleStart() < start.visibleStart() ? word.visibleStart() : start.visibleStart();
        auto to = word.visibleEnd() > start.visibleEnd() ? word.visibleEnd() : start.visibleEnd();
        word = VisibleSelection(from, to);
    }
    target->selection().setSelection(word, FrameSelection::defaultSetSelectionOptions(UserTriggered::Yes));
    return true;
}

void Tab::clearSelection()
{
    RefPtr document = m_impl->selectionStart.start().document();
    m_impl->selectionStart = { };
    if (document && document->frame())
        document->frame()->selection().clear();
    if (auto* frame = m_impl->mainFrame())
        frame->selection().clear();
}

unsigned Tab::findCount(const std::string& text)
{
    if (text.empty())
        return 0;
    return m_impl->page->corePage()->markAllMatchesForText(toString(text), { FindOption::CaseInsensitive }, true, 999);
}

bool Tab::findNext(const std::string& text, bool forward)
{
    if (text.empty())
        return false;
    OptionSet<FindOption> options { FindOption::CaseInsensitive, FindOption::WrapAround };
    if (!forward)
        options.add(FindOption::Backwards);
    return m_impl->page->corePage()->findString(toString(text), options).has_value();
}

void Tab::clearFind()
{
    m_impl->page->corePage()->unmarkAllTextMatches();
    if (auto* frame = m_impl->mainFrame())
        frame->selection().clear();
}

void Tab::setZoom(double page, double text)
{
    m_impl->page->setPageAndTextZoomFactors(page, text);
}

double Tab::pageZoom()
{
    return m_impl->page->pageZoomFactor();
}

double Tab::textZoom()
{
    return m_impl->page->textZoomFactor();
}

void Tab::setScale(double scale, int x, int y)
{
    auto* frame = m_impl->mainFrame();
    if (!frame || !frame->view() || scale <= 0)
        return;
    // Keeps the page's point under (x, y) where it is: the new scroll position is that point at the
    // new scale, less the point in the view.
    double current = m_impl->page->pageScaleFactor();
    auto scroll = frame->view()->scrollPosition();
    double contentX = (scroll.x() + x) / current;
    double contentY = (scroll.y() + y) / current;
    // Rounded, since cutting toward zero walks the page up and left a pixel at a time.
    m_impl->page->scalePage(scale, IntPoint(static_cast<int>(std::lround(contentX * scale - x)), static_cast<int>(std::lround(contentY * scale - y))));
}

double Tab::scale()
{
    return m_impl->page->pageScaleFactor();
}

bool Tab::scrollState(ScrollState& state)
{
    auto* frame = m_impl->mainFrame();
    if (!frame || !frame->view())
        return false;
    auto& view = *frame->view();
    auto position = view.scrollPosition() - view.minimumScrollPosition();
    auto contents = view.contentsSize();
    state.visible = { position.width(), position.height(), view.visibleWidth(), view.visibleHeight() };
    state.contentWidth = contents.width();
    state.contentHeight = contents.height();
    return true;
}

bool Tab::blockAt(int x, int y, Rect& rect)
{
    auto* frame = m_impl->mainFrame();
    if (!frame || !frame->view())
        return false;
    constexpr OptionSet<HitTestRequest::Type> type { HitTestRequest::Type::ReadOnly, HitTestRequest::Type::Active,
        HitTestRequest::Type::DisallowUserAgentShadowContent, HitTestRequest::Type::AllowChildFrameContent };
    auto result = frame->eventHandler().hitTestResultAtPoint(frame->view()->windowToContents(IntPoint(x, y)), type);
    // The nearest element laid out as a block that's wide enough to read, so a tap on a word zooms to
    // its paragraph and not to the word.
    constexpr int minimumWidth = 160;
    for (RefPtr node = result.innerNonSharedNode(); node; node = node->parentNode()) {
        auto* element = dynamicDowncast<Element>(*node);
        if (!element)
            continue;
        auto* renderer = element->renderer();
        if (!renderer || !is<RenderBlock>(*renderer) || renderer->isRenderView())
            continue;
        auto bounds = m_impl->page->getElementBounds(element);
        if (bounds.width() < minimumWidth)
            continue;
        rect = toRect(bounds);
        return true;
    }
    return false;
}

void Tab::setSpatialNavigation(bool enabled)
{
    m_impl->page->corePage()->settings().setSpatialNavigationEnabled(enabled);
}

void Tab::setHistoryLength(int pages)
{
    if (auto list = m_impl->page->backForwardClient())
        list->setCapacity(std::max(1, pages));
}

bool Tab::focusedRect(Rect& rect)
{
    auto* frame = m_impl->page->corePage()->focusController().focusedOrMainFrame();
    auto* element = frame && frame->document() ? frame->document()->focusedElement() : nullptr;
    if (!element)
        return false;
    auto bounds = m_impl->page->getElementBounds(element);
    if (bounds.isEmpty())
        return false;
    rect = toRect(bounds);
    return true;
}

bool Tab::loginFieldFocused(std::string& origin)
{
    if (!m_impl->page->autofillFieldFocused())
        return false;
    origin = toStdString(m_impl->page->autofillOrigin());
    return true;
}

void Tab::fillLogin(const std::string& user, const std::string& password)
{
    m_impl->page->setAutofillElements(toString(user), toString(password));
}

std::vector<MediaElement> Tab::mediaElements()
{
    std::vector<MediaElement> elements;
#if ENABLE(VIDEO)
    auto* page = m_impl->page->corePage();
    if (!page || !mediaControlsOn())
        return elements;
    bool previous = m_impl->sessionHas("previoustrack");
    bool next = m_impl->sessionHas("nexttrack");
    bool seekTo = m_impl->sessionHas("seekto");
    bool seekBack = m_impl->sessionHas("seekbackward");
    bool seekForward = m_impl->sessionHas("seekforward");
    forEachMediaElement(*page, [&](HTMLMediaElement& element) {
        elements.push_back(describe(element));
        elements.back().sessionPrevious = previous;
        elements.back().sessionNext = next;
        elements.back().sessionSeekTo = seekTo;
        elements.back().sessionSeekBack = seekBack;
        elements.back().sessionSeekForward = seekForward;
    });
    // The set the documents keep has no order, and ids go up as elements are made.
    std::sort(elements.begin(), elements.end(), [](auto& a, auto& b) { return a.id < b.id; });
#endif
    return elements;
}

#if ENABLE(VIDEO)
static const char* commandName(MediaCommand command)
{
    switch (command) {
    case MediaCommand::Play:
        return "play";
    case MediaCommand::Pause:
        return "pause";
    case MediaCommand::Seek:
        return "seek";
    case MediaCommand::BeginScrub:
        return "scrub";
    case MediaCommand::EndScrub:
        return "scrub end";
    case MediaCommand::Quality:
        return "quality";
    case MediaCommand::Rate:
        return "rate";
    case MediaCommand::Captions:
        return "captions";
    case MediaCommand::SetQuality:
        return "quality pick";
    case MediaCommand::SetAudio:
        return "audio pick";
    case MediaCommand::Loop:
        return "loop";
    case MediaCommand::PreviousTrack:
        return "previous track";
    case MediaCommand::NextTrack:
        return "next track";
    case MediaCommand::SessionSeekTo:
        return "session seekto";
    case MediaCommand::SessionSeekBy:
        return "session seek by";
    }
    return "?";
}
#endif

bool Tab::mediaCommand(uint64_t id, MediaCommand command, double seconds, MediaInput from)
{
#if ENABLE(VIDEO)
    auto* page = m_impl->page->corePage();
    RefPtr<HTMLMediaElement> found;
    if (page && mediaControlsOn()) {
        forEachMediaElement(*page, [&](HTMLMediaElement& element) {
            if (element.identifier().toUInt64() == id)
                found = &element;
        });
    }
    if (!found)
        return false;
    // Every command is the user's, the way a tap on the element's own controls is, so one that
    // plays or loads gets the gesture a page needs for it.
    UserGestureIndicator gesture(IsProcessingUserGesture::Yes, &found->document());
    const char* input = from == MediaInput::Button ? "button" : "touch";
    const char* gestured = MediaStartsWiiU::gesture() ? "yes" : "no";
    // A scrub's seeks come a frame apart, so its end says how many there were.
    static uint64_t scrubbing;
    static unsigned scrubSeeks;
    if (command == MediaCommand::Seek && scrubbing == id)
        ++scrubSeeks;
    else if (command == MediaCommand::Seek)
        OSReport("media: command seek %.2f element %llu (gesture %s, from %s)\n", seconds, static_cast<unsigned long long>(id), gestured, input);
    else if (command == MediaCommand::Rate)
        OSReport("media: command rate %.2f element %llu (gesture %s, from %s)\n", seconds, static_cast<unsigned long long>(id), gestured, input);
    else if (command == MediaCommand::EndScrub) {
        OSReport("media: command scrub end element %llu, %u seeks, at %.2f (gesture %s, from %s)\n", static_cast<unsigned long long>(id),
            scrubSeeks, found->currentTime(), gestured, input);
        scrubbing = 0;
        scrubSeeks = 0;
    } else {
        if (command == MediaCommand::BeginScrub) {
            scrubbing = id;
            scrubSeeks = 0;
        }
        OSReport("media: command %s element %llu (gesture %s, from %s)\n", commandName(command), static_cast<unsigned long long>(id), gestured,
            input);
    }
    switch (command) {
    case MediaCommand::Play:
        found->play();
        break;
    case MediaCommand::Pause:
        found->pause();
        break;
    case MediaCommand::Seek:
        found->setCurrentTime(seconds);
        break;
    case MediaCommand::BeginScrub:
        found->beginScrubbing();
        break;
    case MediaCommand::EndScrub:
        found->endScrubbing();
        break;
    case MediaCommand::Quality:
        if (auto* wiiu = wiiuPlayer(*found))
            wiiu->stepQualityUp();
        break;
    case MediaCommand::Rate:
        found->setPlaybackRate(seconds);
        break;
    case MediaCommand::Captions:
        showCaptionTrack(*found, static_cast<int>(seconds));
        break;
    case MediaCommand::SetQuality:
        if (auto* wiiu = wiiuPlayer(*found))
            wiiu->setQuality(static_cast<int>(seconds));
        break;
    case MediaCommand::SetAudio:
        if (auto* wiiu = wiiuPlayer(*found))
            return wiiu->setAudioTrack(static_cast<int>(seconds));
        return false;
    case MediaCommand::Loop:
        found->setLoop(seconds != 0);
        break;
    case MediaCommand::PreviousTrack:
    case MediaCommand::NextTrack:
        return m_impl->runSession(command == MediaCommand::NextTrack ? "nexttrack" : "previoustrack");
    case MediaCommand::SessionSeekTo:
        return m_impl->runSession("seekto", std::max(seconds, 0.0));
    case MediaCommand::SessionSeekBy:
        return m_impl->runSession(seconds < 0 ? "seekbackward" : "seekforward", std::fabs(seconds));
    }
    return true;
#else
    return false;
#endif
}

bool Tab::videoPlayerEnded(uint64_t id)
{
#if ENABLE(VIDEO)
    auto* page = m_impl->page->corePage();
    RefPtr<HTMLMediaElement> found;
    if (page && mediaControlsOn()) {
        forEachMediaElement(*page, [&](HTMLMediaElement& element) {
            if (element.identifier().toUInt64() == id)
                found = &element;
        });
    }
    if (!found)
        return false;
    OSReport("media: wiiu_videoplayer_end to element %llu\n", static_cast<unsigned long long>(id));
    found->dispatchEvent(Event::create(AtomString("wiiu_videoplayer_end"_s), Event::CanBubble::No, Event::IsCancelable::Yes));
    return true;
#else
    return false;
#endif
}

bool Tab::fullscreenElement(FullscreenElement& out)
{
#if ENABLE(VIDEO) && ENABLE(FULLSCREEN_API)
    auto* frame = m_impl->mainFrame();
    RefPtr document = frame ? frame->document() : nullptr;
    RefPtr element = document ? document->fullscreen().fullscreenElement() : nullptr;
    if (!element || !element->isConnected())
        return false;
    out = { };
    out.box = toRect(m_impl->page->getElementBounds(element.get()));
    // A frame's element goes fullscreen as its <iframe> in each document above it.
    while (RefPtr owner = dynamicDowncast<HTMLFrameOwnerElement>(*element)) {
        RefPtr inner = owner->contentDocument();
        RefPtr innerElement = inner ? inner->fullscreen().fullscreenElement() : nullptr;
        if (!innerElement)
            break;
        element = innerElement;
    }
    if (RefPtr video = dynamicDowncast<HTMLVideoElement>(*element)) {
        out.media = video->identifier().toUInt64();
        return true;
    }
    // An element around the video, the one with the screen if it's in there, else the first.
    RefPtr hole = dynamicDowncast<HTMLMediaElement>(videoHole());
    if (hole && element->contains(*hole))
        out.media = hole->identifier().toUInt64();
    else if (RefPtr first = descendantsOfType<HTMLVideoElement>(*element).first())
        out.media = first->identifier().toUInt64();
    return true;
#else
    UNUSED_PARAM(out);
    return false;
#endif
}

void Tab::exitFullscreen()
{
    m_impl->page->exitFullscreen();
}

void deleteCookies()
{
    NetworkStorageSessionMap::defaultStorageSession().deleteAllCookies([] { });
}

void deleteSiteData()
{
    deleteCookies();
    deleteStoredData();
}

namespace {

// deleteHostData's store for SessionHostsWiiU::clearHost: the default session's cookie jar, local
// storage, and the memory and disk caches.
struct HostDataStore {
    static std::string text(const String& value)
    {
        auto utf8 = value.utf8();
        return std::string(utf8.data(), utf8.length());
    }

    std::vector<std::string> cookieDomains()
    {
        std::vector<std::string> domains;
        for (auto& cookie : NetworkStorageSessionMap::defaultStorageSession().getAllCookies())
            domains.push_back(text(cookie.domain));
        return domains;
    }

    void deleteCookieDomains(const std::vector<std::string>& domains)
    {
        Vector<String> names;
        for (auto& domain : domains)
            names.append(String::fromUTF8(domain.c_str()));
        NetworkStorageSessionMap::defaultStorageSession().deleteCookiesForHostnames(names, IncludeHttpOnlyCookies::Yes, ScriptWrittenCookiesOnly::No, [] { });
    }

    std::vector<std::string> storageHosts()
    {
        storage = WebKit::StorageTracker::tracker().origins();
        std::vector<std::string> hosts;
        for (auto& origin : storage)
            hosts.push_back(text(origin.host()));
        return hosts;
    }

    void deleteStorage(size_t index)
    {
        WebKit::StorageTracker::tracker().deleteOrigin(storage[index]);
    }

    std::vector<std::string> memoryHosts()
    {
        memory.clear();
        std::vector<std::string> hosts;
        for (auto& origin : MemoryCache::singleton().originsWithCache(WebKit::WebProcess::singleton().sessionID())) {
            if (!origin)
                continue;
            memory.append(origin);
            hosts.push_back(text(origin->host()));
        }
        return hosts;
    }

    void deleteMemory(const std::vector<size_t>& indices)
    {
        HashSet<RefPtr<SecurityOrigin>> origins;
        for (size_t index : indices)
            origins.add(memory[index]);
        MemoryCache::singleton().removeResourcesWithOrigins(WebKit::WebProcess::singleton().sessionID(), origins);
    }

    int deleteCache(std::string_view host)
    {
        return CurlCacheManager::singleton().removeEntriesCoveredBy(String::fromUTF8(std::string(host).c_str()));
    }

    Vector<SecurityOriginData> storage;
    Vector<RefPtr<SecurityOrigin>> memory;
};

} // namespace

HostDataDeleted deleteHostData(const std::string& host)
{
    HostDataStore store;
    auto cleared = SessionHostsWiiU::clearHost(store, host);
    HostDataDeleted deleted;
    deleted.cookies = cleared.cookies;
    deleted.storageOrigins = cleared.storageOrigins;
    deleted.memoryOrigins = cleared.memoryOrigins;
    deleted.cacheEntries = cleared.cacheEntries;
    // Counts only: the log never says which host.
    if (cleared.cookies >= 0)
        OSReport("cookies: cleared a host, %d cookies, %d storage origins, %d memory cache origins, %d disk cache entries\n",
            cleared.cookies, cleared.storageOrigins, cleared.memoryOrigins, cleared.cacheEntries);
    else
        OSReport("cookies: clearHost refused a host that isn't a plain name\n");
    return deleted;
}

bool signInAllowed()
{
    return !getenv("WEBKIT_CURL_VERBOSE");
}

void deleteStoredData()
{
    WebKit::StorageTracker::tracker().deleteAllOrigins();
    MemoryCache::singleton().evictResources();
    CurlCacheManager::singleton().removeAllEntries();
    WebApplicationCache::storage().deleteAllEntries();
    HstsStore::forgetHosts();
    // The server clears its whole folder, earlier sessions' databases too, but deleteAllDatabases
    // only reaches a server a page has made, so this makes it first if none has.
    auto& databases = WebDatabaseProvider::singleton();
    databases.idbConnectionToServerForSession(WebKit::WebProcess::singleton().sessionID());
    databases.deleteAllDatabases();
}

void setProxy(const std::string& host, unsigned port, const std::string& user, const std::string& password)
{
    auto& context = CurlContext::singleton();
    if (host.empty()) {
        context.setProxySettings(CurlProxySettings(CurlProxySettings::Mode::NoProxy));
        return;
    }
    CurlProxySettings settings(URL { makeString("http://"_s, toString(host), ':', port) }, String());
    if (!user.empty())
        settings.setUserPass(toString(user), toString(password));
    context.setProxySettings(settings);
}

void setLanguages(const std::vector<std::string>& languages)
{
    Vector<String> tags;
    for (auto& language : languages)
        tags.append(toString(language));
    overrideUserPreferredLanguages(tags);
}

namespace {

// Called on the engine thread once a script has run past the limit, with its global object.
bool scriptRanLong(JSC::JSGlobalObject* globalObject, void*, void*)
{
    auto* domGlobalObject = JSC::jsDynamicCast<JSDOMGlobalObject*>(globalObject);
    auto* document = domGlobalObject ? dynamicDowncast<Document>(domGlobalObject->scriptExecutionContext()) : nullptr;
    auto* page = document ? document->page() : nullptr;
    auto* webPage = page ? WebKit::WebPage::fromCorePage(page) : nullptr;
    auto client = webPage ? clientsByPage().find(webPage) : clientsByPage().end();
    if (browsingLog())
        OSReport("engine: script time limit reached, %s\n", client == clientsByPage().end() ? "no Tab for the page" : "asking its Tab");
    if (client == clientsByPage().end() || !client->second->scriptRunningLong)
        return false;
    return client->second->scriptRunningLong();
}

} // namespace

void setScriptTimeLimit(double seconds)
{
    auto& vm = commonVM();
    JSC::JSLockHolder locker(vm);
    vm.ensureWatchdog().setTimeLimit(seconds > 0 ? Seconds(seconds) : JSC::Watchdog::noTimeLimit, scriptRanLong);
}

} // namespace Biscotti
