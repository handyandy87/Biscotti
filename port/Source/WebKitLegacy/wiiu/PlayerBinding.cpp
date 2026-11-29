/*
 * window.wiiu.player over the JavaScriptCore C API. Getters read the status the binding polled
 * last or re-read after a call, so a page reading them back right after a call sees its effect.
 * Events go out from the poll, never from inside a call, so onevent never runs while the page is
 * still in one of the player's own methods.
 */

#include "WebKit.h"
#include "PlayerBinding.h"

#include <JavaScriptCore/APICast.h>
#include <JavaScriptCore/JSContextRef.h>
#include <JavaScriptCore/JSObjectRef.h>
#include <JavaScriptCore/JSStringRef.h>
#include <JavaScriptCore/JSValueRef.h>
#include <WebCore/Document.h>
#include <WebCore/Element.h>
#include <WebCore/FrameDestructionObserverInlines.h>
#include <WebCore/JSElement.h>
#include <WebCore/LocalFrame.h>
#include <WebCore/NodeInlines.h>
#include <WebCore/VideoHoleWiiU.h>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <coreinit/debug.h>

namespace Biscotti {

using namespace WebCore;

static constexpr auto pollInterval = 100_ms;
// How often "time" goes out while the position moves, like a media element's timeupdate.
static constexpr auto timeInterval = 250_ms;
static constexpr JSPropertyAttributes fixedProperty = kJSPropertyAttributeReadOnly | kJSPropertyAttributeDontDelete;

static const char* stateName(Player::State state)
{
    switch (state) {
    case Player::State::Idle:
        return "idle";
    case Player::State::Loading:
        return "loading";
    case Player::State::Ready:
        return "ready";
    case Player::State::Playing:
        return "playing";
    case Player::State::Paused:
        return "paused";
    case Player::State::Buffering:
        return "buffering";
    case Player::State::Ended:
        return "ended";
    case Player::State::Error:
        return "error";
    }
    return "idle";
}

static bool operator==(const Player::Quality& a, const Player::Quality& b)
{
    return a.name == b.name && a.bandwidth == b.bandwidth && a.width == b.width && a.height == b.height && a.frameRate == b.frameRate;
}

static bool operator==(const Player::Ad& a, const Player::Ad& b)
{
    return a.active == b.active && a.rollType == b.rollType && a.podPosition == b.podPosition && a.podLength == b.podLength
        && a.duration == b.duration && a.startTime == b.startTime;
}

static std::string lowercase(std::string string)
{
    for (auto& c : string)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return string;
}

static JSValueRef toJSString(JSContextRef context, const std::string& string)
{
    JSStringRef jsString = JSStringCreateWithUTF8CString(string.c_str());
    JSValueRef value = JSValueMakeString(context, jsString);
    JSStringRelease(jsString);
    return value;
}

static void setProperty(JSContextRef context, JSObjectRef object, const char* name, JSValueRef value, JSPropertyAttributes attributes = kJSPropertyAttributeNone)
{
    JSStringRef jsName = JSStringCreateWithUTF8CString(name);
    JSObjectSetProperty(context, object, jsName, value, attributes, nullptr);
    JSStringRelease(jsName);
}

static std::string toStdString(JSContextRef context, JSValueRef value, JSValueRef* exception)
{
    JSStringRef jsString = JSValueToStringCopy(context, value, exception);
    if (!jsString)
        return { };
    std::string string(JSStringGetMaximumUTF8CStringSize(jsString), '\0');
    string.resize(JSStringGetUTF8CString(jsString, string.data(), string.size()) - 1);
    JSStringRelease(jsString);
    return string;
}

static double numberArgument(JSContextRef context, size_t count, const JSValueRef arguments[], size_t index, double fallback, JSValueRef* exception)
{
    if (index >= count || JSValueIsUndefined(context, arguments[index]))
        return fallback;
    double number = JSValueToNumber(context, arguments[index], exception);
    return std::isnan(number) ? fallback : number;
}

static PlayerBinding* bindingOf(JSObjectRef object)
{
    return object ? static_cast<PlayerBinding*>(JSObjectGetPrivate(object)) : nullptr;
}

// Getters and setters. A dead object (from a page since left, or a View since gone) reads as idle
// and empty and ignores calls.

#define PLAYER_GETTER(name) static JSValueRef name(JSContextRef context, JSObjectRef object, JSStringRef, JSValueRef*)

PLAYER_GETTER(getState)
{
    auto* binding = bindingOf(object);
    return toJSString(context, stateName(binding ? binding->status().state : Player::State::Idle));
}

PLAYER_GETTER(getPaused)
{
    auto* binding = bindingOf(object);
    return JSValueMakeBoolean(context, binding ? binding->status().paused : true);
}

PLAYER_GETTER(getCurrentTime)
{
    auto* binding = bindingOf(object);
    return JSValueMakeNumber(context, binding ? binding->status().currentTime : 0);
}

PLAYER_GETTER(getDuration)
{
    auto* binding = bindingOf(object);
    return JSValueMakeNumber(context, binding ? binding->status().duration : 0);
}

PLAYER_GETTER(getBuffered)
{
    auto* binding = bindingOf(object);
    Vector<JSValueRef> ranges;
    if (binding) {
        for (auto& range : binding->status().buffered) {
            JSValueRef ends[] = { JSValueMakeNumber(context, range.first), JSValueMakeNumber(context, range.second) };
            ranges.append(JSObjectMakeArray(context, 2, ends, nullptr));
        }
    }
    return JSObjectMakeArray(context, ranges.size(), ranges.span().data(), nullptr);
}

PLAYER_GETTER(getQualities)
{
    auto* binding = bindingOf(object);
    Vector<JSValueRef> qualities;
    if (binding) {
        for (auto& quality : binding->status().qualities) {
            JSObjectRef item = JSObjectMake(context, nullptr, nullptr);
            setProperty(context, item, "name", toJSString(context, quality.name));
            setProperty(context, item, "bandwidth", JSValueMakeNumber(context, quality.bandwidth));
            setProperty(context, item, "width", JSValueMakeNumber(context, quality.width));
            setProperty(context, item, "height", JSValueMakeNumber(context, quality.height));
            setProperty(context, item, "frameRate", JSValueMakeNumber(context, quality.frameRate));
            qualities.append(item);
        }
    }
    return JSObjectMakeArray(context, qualities.size(), qualities.span().data(), nullptr);
}

PLAYER_GETTER(getQuality)
{
    auto* binding = bindingOf(object);
    return JSValueMakeNumber(context, binding ? binding->status().quality : -1);
}

PLAYER_GETTER(getAutoQuality)
{
    auto* binding = bindingOf(object);
    return JSValueMakeBoolean(context, binding ? binding->status().autoQuality : true);
}

PLAYER_GETTER(getVideoWidth)
{
    auto* binding = bindingOf(object);
    return JSValueMakeNumber(context, binding ? binding->status().videoWidth : 0);
}

PLAYER_GETTER(getVideoHeight)
{
    auto* binding = bindingOf(object);
    return JSValueMakeNumber(context, binding ? binding->status().videoHeight : 0);
}

PLAYER_GETTER(getReconnecting)
{
    auto* binding = bindingOf(object);
    return JSValueMakeBoolean(context, binding && binding->status().reconnecting);
}

PLAYER_GETTER(getError)
{
    auto* binding = bindingOf(object);
    if (!binding || binding->status().state != Player::State::Error)
        return JSValueMakeNull(context);
    auto& error = binding->status().error;
    JSObjectRef item = JSObjectMake(context, nullptr, nullptr);
    setProperty(context, item, "status", JSValueMakeNumber(context, error.status));
    setProperty(context, item, "url", toJSString(context, error.url));
    setProperty(context, item, "body", toJSString(context, error.body));
    setProperty(context, item, "message", toJSString(context, error.message));
    return item;
}

PLAYER_GETTER(getAd)
{
    auto* binding = bindingOf(object);
    if (!binding || !binding->status().ad.active)
        return JSValueMakeNull(context);
    auto& ad = binding->status().ad;
    JSObjectRef item = JSObjectMake(context, nullptr, nullptr);
    setProperty(context, item, "rollType", toJSString(context, lowercase(ad.rollType)));
    setProperty(context, item, "podPosition", JSValueMakeNumber(context, ad.podPosition));
    setProperty(context, item, "podLength", JSValueMakeNumber(context, ad.podLength));
    setProperty(context, item, "duration", JSValueMakeNumber(context, ad.duration));
    setProperty(context, item, "startTime", JSValueMakeNumber(context, ad.startTime));
    return item;
}

// null when no caption is up, so a page can clear what it drew.
PLAYER_GETTER(getCaption)
{
    auto* binding = bindingOf(object);
    if (!binding || binding->status().caption.text.empty())
        return JSValueMakeNull(context);
    JSObjectRef item = JSObjectMake(context, nullptr, nullptr);
    setProperty(context, item, "text", toJSString(context, binding->status().caption.text));
    setProperty(context, item, "startTime", JSValueMakeNumber(context, binding->status().caption.startTime));
    return item;
}

PLAYER_GETTER(getVolume)
{
    auto* binding = bindingOf(object);
    return JSValueMakeNumber(context, binding ? binding->status().volume : 1);
}

PLAYER_GETTER(getMuted)
{
    auto* binding = bindingOf(object);
    return JSValueMakeBoolean(context, binding ? binding->status().muted : false);
}

static bool setVolume(JSContextRef context, JSObjectRef object, JSStringRef, JSValueRef value, JSValueRef* exception)
{
    auto* binding = bindingOf(object);
    double volume = JSValueToNumber(context, value, exception);
    if (binding && !std::isnan(volume)) {
        binding->player().setVolume(std::clamp(volume, 0.0, 1.0));
        binding->refresh();
    }
    return true;
}

static bool setMuted(JSContextRef context, JSObjectRef object, JSStringRef, JSValueRef value, JSValueRef*)
{
    if (auto* binding = bindingOf(object)) {
        binding->player().setMuted(JSValueToBoolean(context, value));
        binding->refresh();
    }
    return true;
}

// Methods.

#define PLAYER_METHOD(name) static JSValueRef name(JSContextRef context, JSObjectRef, JSObjectRef thisObject, size_t count, const JSValueRef arguments[], JSValueRef* exception)

PLAYER_METHOD(attach)
{
    UNUSED_PARAM(exception);
    auto* binding = bindingOf(thisObject);
    if (!binding || !count)
        return JSValueMakeUndefined(context);
    auto* globalObject = toJS(context);
    auto* wrapper = JSC::jsDynamicCast<JSElement*>(toJS(globalObject, arguments[0]));
    if (wrapper)
        binding->attach(wrapper->wrapped());
    return JSValueMakeUndefined(context);
}

PLAYER_METHOD(detach)
{
    UNUSED_PARAM(count);
    UNUSED_PARAM(arguments);
    UNUSED_PARAM(exception);
    if (auto* binding = bindingOf(thisObject))
        binding->detach();
    return JSValueMakeUndefined(context);
}

PLAYER_METHOD(load)
{
    auto* binding = bindingOf(thisObject);
    if (!binding || !count)
        return JSValueMakeUndefined(context);
    auto url = toStdString(context, arguments[0], exception);
    if (exception && *exception)
        return JSValueMakeUndefined(context);
    double startTime = numberArgument(context, count, arguments, 1, 0, exception);
    if (exception && *exception)
        return JSValueMakeUndefined(context);
    if (!url.empty())
        binding->player().load(url, std::isfinite(startTime) ? std::max(startTime, 0.0) : 0);
    binding->refresh();
    return JSValueMakeUndefined(context);
}

PLAYER_METHOD(unload)
{
    UNUSED_PARAM(count);
    UNUSED_PARAM(arguments);
    UNUSED_PARAM(exception);
    if (auto* binding = bindingOf(thisObject)) {
        binding->player().unload();
        binding->refresh();
    }
    return JSValueMakeUndefined(context);
}

PLAYER_METHOD(play)
{
    UNUSED_PARAM(count);
    UNUSED_PARAM(arguments);
    UNUSED_PARAM(exception);
    if (auto* binding = bindingOf(thisObject)) {
        binding->player().play();
        binding->refresh();
    }
    return JSValueMakeUndefined(context);
}

PLAYER_METHOD(pause)
{
    UNUSED_PARAM(count);
    UNUSED_PARAM(arguments);
    UNUSED_PARAM(exception);
    if (auto* binding = bindingOf(thisObject)) {
        binding->player().pause();
        binding->refresh();
    }
    return JSValueMakeUndefined(context);
}

PLAYER_METHOD(seek)
{
    auto* binding = bindingOf(thisObject);
    double seconds = numberArgument(context, count, arguments, 0, -1, exception);
    if (binding && std::isfinite(seconds) && seconds >= 0) {
        binding->player().seek(seconds);
        binding->refresh();
    }
    return JSValueMakeUndefined(context);
}

PLAYER_METHOD(setQuality)
{
    auto* binding = bindingOf(thisObject);
    double index = numberArgument(context, count, arguments, 0, -1, exception);
    if (binding && !(exception && *exception)) {
        // A NaN, an infinity or anything past int range would be undefined in the cast.
        int quality = std::isfinite(index) && index >= 0 ? static_cast<int>(std::min(index, 1000000.0)) : -1;
        binding->player().setQuality(quality);
        binding->refresh();
    }
    return JSValueMakeUndefined(context);
}

static JSClassRef playerClass()
{
    static JSClassRef playerClass = [] {
        static const JSStaticValue values[] = {
            { "state", getState, nullptr, fixedProperty },
            { "paused", getPaused, nullptr, fixedProperty },
            { "currentTime", getCurrentTime, nullptr, fixedProperty },
            { "duration", getDuration, nullptr, fixedProperty },
            { "buffered", getBuffered, nullptr, fixedProperty },
            { "qualities", getQualities, nullptr, fixedProperty },
            { "quality", getQuality, nullptr, fixedProperty },
            { "autoQuality", getAutoQuality, nullptr, fixedProperty },
            { "videoWidth", getVideoWidth, nullptr, fixedProperty },
            { "videoHeight", getVideoHeight, nullptr, fixedProperty },
            { "error", getError, nullptr, fixedProperty },
            { "reconnecting", getReconnecting, nullptr, fixedProperty },
            { "ad", getAd, nullptr, fixedProperty },
            { "caption", getCaption, nullptr, fixedProperty },
            { "volume", getVolume, setVolume, kJSPropertyAttributeDontDelete },
            { "muted", getMuted, setMuted, kJSPropertyAttributeDontDelete },
            { nullptr, nullptr, nullptr, 0 },
        };
        static const JSStaticFunction functions[] = {
            { "attach", attach, fixedProperty },
            { "detach", detach, fixedProperty },
            { "load", load, fixedProperty },
            { "unload", unload, fixedProperty },
            { "play", play, fixedProperty },
            { "pause", pause, fixedProperty },
            { "seek", seek, fixedProperty },
            { "setQuality", setQuality, fixedProperty },
            { nullptr, nullptr, 0 },
        };
        JSClassDefinition definition = kJSClassDefinitionEmpty;
        definition.className = "WiiUPlayer";
        definition.staticValues = values;
        definition.staticFunctions = functions;
        return JSClassCreate(&definition);
    }();
    return playerClass;
}

PlayerBinding::PlayerBinding(Player& player)
    : m_player(player)
    , m_timer([this] { poll(); })
{
}

PlayerBinding::~PlayerBinding()
{
    clear();
}

void PlayerBinding::clear()
{
    release();
    m_player.unload();
    setVideoHole(nullptr);
}

void PlayerBinding::install(LocalFrame& frame, JSGlobalContextRef context)
{
    clear();
    m_frame = WeakPtr<LocalFrame> { frame };
    m_context = JSGlobalContextRetain(context);
    m_object = JSObjectMake(context, playerClass(), this);
    JSValueProtect(context, m_object);

    m_status = m_player.status();
    m_reported = m_status;
    m_lastTime = MonotonicTime::now();
    m_timer.startRepeating(pollInterval);
}

void PlayerBinding::release()
{
    m_timer.stop();
    if (!m_object)
        return;
    JSObjectSetPrivate(m_object, nullptr);
    JSValueUnprotect(m_context, m_object);
    JSGlobalContextRelease(m_context);
    m_object = nullptr;
    m_context = nullptr;
    m_frame = nullptr;
}

void PlayerBinding::attach(Element& element)
{
    if (element.document().frame() != m_frame.get())
        return;
    setVideoHole(&element);
}

void PlayerBinding::detach()
{
    auto* hole = videoHole();
    if (hole && (!m_frame || hole->document().frame() == m_frame.get()))
        setVideoHole(nullptr);
}

void PlayerBinding::poll()
{
    m_status = m_player.status();
    if (!m_object)
        return;

    auto now = MonotonicTime::now();
    auto current = m_status;
    bool state = current.state != m_reported.state || current.paused != m_reported.paused
        || current.reconnecting != m_reported.reconnecting;
    bool quality = current.quality != m_reported.quality || current.autoQuality != m_reported.autoQuality
        || current.qualities != m_reported.qualities;
    bool volume = current.volume != m_reported.volume || current.muted != m_reported.muted;
    bool ad = !(current.ad == m_reported.ad);
    bool caption = current.caption.changes != m_reported.caption.changes;
    bool time = current.currentTime != m_reported.currentTime && (state || now - m_lastTime >= timeInterval);
    if (!time)
        current.currentTime = m_reported.currentTime;
    else
        m_lastTime = now;
    // What the page does in onevent is news for the next poll, so this goes first.
    m_reported = current;

    if (state)
        fire("state");
    if (quality && m_object)
        fire("quality");
    if (volume && m_object)
        fire("volume");
    if (time && m_object)
        fire("time");
    if (ad && m_object)
        fire("ad");
    if (caption && m_object) {
        if (!m_captionLogged) {
            m_captionLogged = true;
            OSReport("window.wiiu.player: first caption at %.1f s\n", current.currentTime);
        }
        fire("caption");
    }
}

void PlayerBinding::fire(const char* type)
{
    JSContextRef context = m_context;
    JSObjectRef object = m_object;
    JSStringRef name = JSStringCreateWithUTF8CString("onevent");
    JSValueRef handler = JSObjectGetProperty(context, object, name, nullptr);
    JSStringRelease(name);
    if (!JSValueIsObject(context, handler) || !JSObjectIsFunction(context, JSValueToObject(context, handler, nullptr)))
        return;
    JSValueRef argument = toJSString(context, type);
    JSValueRef exception = nullptr;
    JSObjectCallAsFunction(context, JSValueToObject(context, handler, nullptr), object, 1, &argument, &exception);
    if (exception)
        OSReport("window.wiiu.player onevent(%s) threw: %s\n", type, toStdString(context, exception, nullptr).c_str());
}

} // namespace Biscotti
