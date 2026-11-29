/*
 * window.wiiu over the JavaScriptCore C API. The object itself stays open, as it always was, and
 * each member on it is read-only and can't be deleted.
 */

#include "WebKit.h"
#include "Bridge.h"
#include "AppBridge.h"
#include "ChatBridge.h"
#include "TrailerBridge.h"
#include "WakeBridge.h"
#include "CommunityBridge.h"
#include "CookieBridge.h"
#include "BiscottiBrowsing.h"
#include "InputBridge.h"
#include "IdleBridge.h"
#include "Lifecycle.h"
#include "MediaSessionBridge.h"
#include "SoundBridge.h"

#include <JavaScriptCore/JSContextRef.h>
#include <JavaScriptCore/JSObjectRef.h>
#include <JavaScriptCore/JSStringRef.h>
#include <JavaScriptCore/JSValueRef.h>
#include <climits>
#include <cstdio>
#include <iterator>

namespace Biscotti {

static constexpr JSPropertyAttributes fixedProperty = kJSPropertyAttributeReadOnly | kJSPropertyAttributeDontDelete;

static JSValueRef toJSString(JSContextRef context, const std::string& string)
{
    JSStringRef jsString = JSStringCreateWithUTF8CString(string.c_str());
    JSValueRef value = JSValueMakeString(context, jsString);
    JSStringRelease(jsString);
    return value;
}

static void setProperty(JSContextRef context, JSObjectRef object, const char* name, JSValueRef value, JSPropertyAttributes attributes)
{
    JSStringRef jsName = JSStringCreateWithUTF8CString(name);
    JSObjectSetProperty(context, object, jsName, value, attributes, nullptr);
    JSStringRelease(jsName);
}

static std::string jsString(JSContextRef context, JSValueRef value)
{
    JSStringRef jsString = JSValueToStringCopy(context, value, nullptr);
    if (!jsString)
        return { };
    std::string string(JSStringGetMaximumUTF8CStringSize(jsString), '\0');
    string.resize(JSStringGetUTF8CString(jsString, string.data(), string.size()) - 1);
    JSStringRelease(jsString);
    return string;
}

static std::string exceptionText(JSContextRef context, JSValueRef exception)
{
    auto text = jsString(context, exception);
    return text.empty() ? "an exception" : text;
}

// Runs a bridge script, which evaluates to a function, with the arguments. Gives the exception's
// text, or "" when it ran and the function's answer is in result.
static std::string runScript(JSGlobalContextRef context, const char* script, const char* name, const JSValueRef* arguments, size_t count, JSValueRef* result = nullptr)
{
    JSValueRef exception = nullptr;
    JSStringRef source = JSStringCreateWithUTF8CString(script);
    JSStringRef sourceURL = JSStringCreateWithUTF8CString(name);
    JSValueRef function = JSEvaluateScript(context, source, nullptr, sourceURL, 1, &exception);
    JSStringRelease(sourceURL);
    JSStringRelease(source);
    if (exception || !function || !JSValueIsObject(context, function))
        return exception ? exceptionText(context, exception) : "the script gave no function";
    JSValueRef answer = JSObjectCallAsFunction(context, JSValueToObject(context, function, nullptr), nullptr, count, arguments, &exception);
    if (result)
        *result = answer;
    return exception ? exceptionText(context, exception) : std::string();
}

// A number argument as an int, when it's a number from low to high. The page's own scripts can change
// the builtins a bridge script calls, so the range is checked here before any conversion.
static bool intArgument(JSContextRef context, JSValueRef value, int low, int high, int& out)
{
    if (!JSValueIsNumber(context, value))
        return false;
    double number = JSValueToNumber(context, value, nullptr);
    if (!(number >= low && number <= high))
        return false;
    out = static_cast<int>(number);
    return true;
}

static JSValueRef callExit(JSContextRef context, JSObjectRef function, JSObjectRef, size_t, const JSValueRef[], JSValueRef*)
{
    auto* handler = static_cast<std::function<void()>*>(JSObjectGetPrivate(function));
    if (handler && *handler)
        (*handler)();
    return JSValueMakeUndefined(context);
}

static JSValueRef callSoundPlay(JSContextRef context, JSObjectRef function, JSObjectRef, size_t count, const JSValueRef arguments[], JSValueRef*)
{
    auto* slot = static_cast<Sounds**>(JSObjectGetPrivate(function));
    if (!slot || !*slot || !count)
        return JSValueMakeBoolean(context, false);
    std::string name = jsString(context, arguments[0]);
    std::string target = count > 1 ? jsString(context, arguments[1]) : std::string();
    if (target.empty())
        return JSValueMakeBoolean(context, (*slot)->play(name));
    int channel = -1;
    if (count > 2 && !intArgument(context, arguments[2], -1, INT_MAX, channel))
        return JSValueMakeBoolean(context, false);
    return JSValueMakeBoolean(context, (*slot)->play(name, target, channel));
}

static JSValueRef callSoundSpeakers(JSContextRef context, JSObjectRef function, JSObjectRef, size_t, const JSValueRef[], JSValueRef*)
{
    auto* slot = static_cast<Sounds**>(JSObjectGetPrivate(function));
    return JSValueMakeNumber(context, slot && *slot ? (*slot)->speakers() : 0);
}

static JSValueRef callInputRemotes(JSContextRef context, JSObjectRef function, JSObjectRef, size_t, const JSValueRef[], JSValueRef*)
{
    auto* slot = static_cast<Remotes**>(JSObjectGetPrivate(function));
    return toJSString(context, remotesJSON(slot && *slot ? (*slot)->list() : std::vector<RemoteInfo>()));
}

static JSValueRef callInputRumble(JSContextRef context, JSObjectRef function, JSObjectRef, size_t count, const JSValueRef arguments[], JSValueRef*)
{
    auto* slot = static_cast<Remotes**>(JSObjectGetPrivate(function));
    if (!slot || !*slot || count < 5)
        return JSValueMakeBoolean(context, false);
    int channel, on, off, times;
    if (!intArgument(context, arguments[0], -1, INT_MAX, channel) || !intArgument(context, arguments[2], 0, INT_MAX, on)
        || !intArgument(context, arguments[3], 0, INT_MAX, off) || !intArgument(context, arguments[4], 0, INT_MAX, times))
        return JSValueMakeBoolean(context, false);
    return JSValueMakeBoolean(context, (*slot)->rumble(channel, jsString(context, arguments[1]), on, off, times));
}

static JSValueRef callSoundMute(JSContextRef context, JSObjectRef function, JSObjectRef, size_t count, const JSValueRef arguments[], JSValueRef*)
{
    auto* slot = static_cast<Sounds**>(JSObjectGetPrivate(function));
    if (slot && *slot)
        (*slot)->setMuted(count && JSValueToBoolean(context, arguments[0]));
    return JSValueMakeUndefined(context);
}

static JSValueRef callIdleState(JSContextRef context, JSObjectRef function, JSObjectRef, size_t, const JSValueRef[], JSValueRef*)
{
    auto* slot = static_cast<Idle**>(JSObjectGetPrivate(function));
    return toJSString(context, slot && *slot ? (*slot)->state() : "active");
}

static JSValueRef callIdleKeepAwake(JSContextRef context, JSObjectRef function, JSObjectRef, size_t count, const JSValueRef arguments[], JSValueRef*)
{
    auto* slot = static_cast<Idle**>(JSObjectGetPrivate(function));
    if (slot && *slot)
        (*slot)->keepAwake(count && JSValueToBoolean(context, arguments[0]));
    return JSValueMakeUndefined(context);
}

static JSValueRef callIdleSetCard(JSContextRef context, JSObjectRef function, JSObjectRef, size_t count, const JSValueRef arguments[], JSValueRef*)
{
    auto* slot = static_cast<Idle**>(JSObjectGetPrivate(function));
    if (!slot || !*slot)
        return JSValueMakeUndefined(context);
    auto argument = [&](size_t i) { return i < count ? jsString(context, arguments[i]) : std::string(); };
    (*slot)->setCard(argument(0), argument(1), argument(2), argument(3));
    return JSValueMakeUndefined(context);
}

void BridgeCalls::keep(JSGlobalContextRef context, JSObjectRef function)
{
    if (m_context && m_context != context)
        revoke();
    if (!m_context)
        m_context = JSGlobalContextRetain(context);
    JSValueProtect(context, function);
    m_functions.push_back(function);
}

void BridgeCalls::revoke()
{
    for (auto function : m_functions) {
        JSObjectSetPrivate(function, nullptr);
        JSValueUnprotect(m_context, function);
    }
    m_functions.clear();
    if (m_context)
        JSGlobalContextRelease(m_context);
    m_context = nullptr;
}

// A native function with data as its private data, kept in calls when that isn't null.
static JSObjectRef makeFunction(JSGlobalContextRef context, const char* name, JSObjectCallAsFunctionCallback call, void* data, BridgeCalls* calls)
{
    JSClassDefinition definition = kJSClassDefinitionEmpty;
    definition.className = name;
    definition.callAsFunction = call;
    JSClassRef functionClass = JSClassCreate(&definition);
    JSObjectRef function = JSObjectMake(context, functionClass, data);
    JSClassRelease(functionClass);
    if (calls && data)
        calls->keep(context, function);
    return function;
}

static JSValueRef callVideoMode(JSContextRef context, JSObjectRef function, JSObjectRef, size_t argumentCount, const JSValueRef arguments[], JSValueRef*)
{
    auto* holder = static_cast<VideoMode::Driver* const*>(JSObjectGetPrivate(function));
    auto* driver = holder ? *holder : nullptr;
    std::string op = argumentCount ? jsString(context, arguments[0]) : std::string();
    if (op == "viewMode")
        return JSValueMakeNumber(context, driver ? driver->viewMode() : 0);
    if (op == "setViewMode") {
        int mode;
        if (driver && argumentCount > 1 && intArgument(context, arguments[1], 0, 1, mode))
            driver->setViewMode(mode);
        return JSValueMakeUndefined(context);
    }
    if (op == "end")
        return JSValueMakeBoolean(context, driver && driver->end());
    return JSValueMakeUndefined(context);
}

static JSObjectRef windowWiiu(JSGlobalContextRef context)
{
    JSStringRef name = JSStringCreateWithUTF8CString("wiiu");
    JSValueRef value = JSObjectGetProperty(context, JSContextGetGlobalObject(context), name, nullptr);
    JSStringRelease(name);
    return value && JSValueIsObject(context, value) ? JSValueToObject(context, value, nullptr) : nullptr;
}

std::string installBridge(JSGlobalContextRef context, JSObjectRef player, JSObjectRef discovery, JSObjectRef connect, const Capabilities* capabilities, JSObjectRef gamePad)
{
    JSObjectRef wiiu = JSObjectMake(context, nullptr, nullptr);
    if (player)
        setProperty(context, wiiu, "player", player, fixedProperty);
    if (discovery)
        setProperty(context, wiiu, "discovery", discovery, fixedProperty);
    if (connect)
        setProperty(context, wiiu, "connect", connect, fixedProperty);
    if (gamePad)
        setProperty(context, wiiu, "gamepad", gamePad, fixedProperty);
    // Before the rest, so a page keeps its player, discovery, connect and gamepad even if the script
    // fails.
    setProperty(context, JSContextGetGlobalObject(context), "wiiu", wiiu, fixedProperty);
    if (!capabilities)
        return { };


    JSValueRef arguments[] = {
        wiiu,
        JSValueMakeNumber(context, kBridgeMajor),
        JSValueMakeNumber(context, kBridgeMinor),
        JSValueMakeNumber(context, kBridgePatch),
        toJSString(context, capabilitiesJSON(*capabilities)),
    };
    return runScript(context, bridgeScript(), "wiiu-bridge", arguments, std::size(arguments));
}

std::string installLifecycle(JSGlobalContextRef context, std::function<void()>* exitHandler, BridgeCalls* calls)
{
    JSObjectRef wiiu = windowWiiu(context);
    if (!wiiu)
        return "no window.wiiu";

    JSValueRef exitFunction = exitHandler ? JSValueRef(makeFunction(context, "exit", callExit, exitHandler, calls)) : JSValueMakeNull(context);

    JSValueRef arguments[] = { wiiu, exitFunction };
    return runScript(context, lifecycleScript(), "wiiu-lifecycle", arguments, std::size(arguments));
}

static JSValueRef callAppAddress(JSContextRef context, JSObjectRef function, JSObjectRef, size_t, const JSValueRef[], JSValueRef*)
{
    auto* address = static_cast<std::function<std::string()>*>(JSObjectGetPrivate(function));
    return toJSString(context, address && *address ? (*address)() : std::string());
}

std::string installApp(JSGlobalContextRef context, std::function<void()>* exitHandler, std::function<std::string()>* address, BridgeCalls* calls)
{
    JSObjectRef wiiu = windowWiiu(context);
    if (!wiiu)
        return "no window.wiiu";
    JSValueRef arguments[] = {
        wiiu,
        exitHandler ? JSValueRef(makeFunction(context, "exit", callExit, exitHandler, calls)) : JSValueMakeNull(context),
        address ? JSValueRef(makeFunction(context, "address", callAppAddress, address, calls)) : JSValueMakeNull(context),
        toJSString(context, appKeysJSON()),
    };
    return runScript(context, appScript(), "wiiu-app", arguments, std::size(arguments));
}

static JSValueRef callChatStart(JSContextRef context, JSObjectRef function, JSObjectRef, size_t, const JSValueRef[], JSValueRef*)
{
    auto* start = static_cast<std::function<bool()>*>(JSObjectGetPrivate(function));
    return JSValueMakeBoolean(context, start && *start && (*start)());
}

// value's UTF-8 in out when it's a string of at most most UTF-16 units, checked before the copy.
static bool stringWithin(JSContextRef context, JSValueRef value, size_t most, std::string& out)
{
    if (!JSValueIsString(context, value))
        return false;
    JSStringRef string = JSValueToStringCopy(context, value, nullptr);
    if (!string)
        return false;
    bool fits = JSStringGetLength(string) <= most;
    if (fits) {
        out.assign(JSStringGetMaximumUTF8CStringSize(string), '\0');
        out.resize(JSStringGetUTF8CString(string, out.data(), out.size()) - 1);
    }
    JSStringRelease(string);
    return fits;
}

// Hands the app the script's JSON, or "null" for no string. A string over most units is dropped:
// the script never makes one, so the page changed what the script calls.
static JSValueRef sendJSON(JSContextRef context, JSObjectRef function, size_t count, const JSValueRef arguments[], size_t most)
{
    auto* send = static_cast<std::function<void(const std::string&)>*>(JSObjectGetPrivate(function));
    if (!send || !*send)
        return JSValueMakeUndefined(context);
    if (!count || !JSValueIsString(context, arguments[0])) {
        (*send)("null");
        return JSValueMakeUndefined(context);
    }
    std::string json;
    if (stringWithin(context, arguments[0], most, json))
        (*send)(json);
    return JSValueMakeUndefined(context);
}

static JSValueRef callChatUpdate(JSContextRef context, JSObjectRef function, JSObjectRef, size_t count, const JSValueRef arguments[], JSValueRef*)
{
    return sendJSON(context, function, count, arguments, kChatJSONMost);
}

static JSValueRef callTrailerSend(JSContextRef context, JSObjectRef function, JSObjectRef, size_t count, const JSValueRef arguments[], JSValueRef*)
{
    return sendJSON(context, function, count, arguments, kTrailerJSONMost);
}

std::string installChat(JSGlobalContextRef context, std::function<bool()>* start, std::function<void(const std::string&)>* update,
    std::function<void(const std::string&)>* messages, std::function<void(const std::string&)>* emotes,
    std::function<void(const std::string&)>* notice, BridgeCalls* calls)
{
    JSObjectRef wiiu = windowWiiu(context);
    if (!wiiu)
        return "no window.wiiu";
    JSValueRef arguments[] = {
        wiiu,
        makeFunction(context, "start", callChatStart, start, calls),
        makeFunction(context, "update", callChatUpdate, update, calls),
        // messages always gets a string, so update's call does for it too.
        makeFunction(context, "messages", callChatUpdate, messages, calls),
        makeFunction(context, "emotes", callChatUpdate, emotes, calls),
        makeFunction(context, "notice", callChatUpdate, notice, calls),
        toJSString(context, chatLimitsJSON()),
    };
    return runScript(context, chatScript(), "wiiu-chat", arguments, std::size(arguments));
}

static JSValueRef callWakeNetwork(JSContextRef context, JSObjectRef function, JSObjectRef, size_t, const JSValueRef[], JSValueRef*)
{
    auto* slot = static_cast<std::unique_ptr<Wake::Service>*>(JSObjectGetPrivate(function));
    auto* wake = slot ? slot->get() : nullptr;
    Wake::Service::Info info;
    if (!wake || !wake->info(info))
        return toJSString(context, "null");
    // The addresses are dotted quads, so there is nothing to escape.
    return toJSString(context, "{\"address\":\"" + info.address + "\",\"netmask\":\"" + info.netmask + "\",\"broadcast\":\"" + info.broadcast + "\"}");
}

static JSValueRef callWakeSend(JSContextRef context, JSObjectRef function, JSObjectRef, size_t count, const JSValueRef arguments[], JSValueRef*)
{
    auto* slot = static_cast<std::unique_ptr<Wake::Service>*>(JSObjectGetPrivate(function));
    auto* wake = slot ? slot->get() : nullptr;
    if (!wake || count < 3 || !JSValueIsString(context, arguments[0]) || !JSValueIsNumber(context, arguments[1]) || !JSValueIsString(context, arguments[2]))
        return toJSString(context, Wake::refusalName(Wake::Refusal::Packet));
    double port = JSValueToNumber(context, arguments[1], nullptr);
    if (!(port >= 0 && port <= 65535))
        return toJSString(context, Wake::refusalName(Wake::Refusal::Port));
    return toJSString(context, Wake::refusalName(wake->send(jsString(context, arguments[0]), static_cast<uint16_t>(port), jsString(context, arguments[2]))));
}

std::string installWake(JSGlobalContextRef context, std::unique_ptr<Wake::Service>* slot, BridgeCalls* calls)
{
    JSObjectRef wiiu = windowWiiu(context);
    if (!wiiu)
        return "no window.wiiu";
    JSValueRef arguments[] = {
        wiiu,
        makeFunction(context, "network", callWakeNetwork, slot, calls),
        makeFunction(context, "send", callWakeSend, slot, calls),
    };
    return runScript(context, wakeScript(), "wiiu-wake", arguments, std::size(arguments));
}

// text as the inside of a JSON string.
static std::string jsonEscape(const std::string& text)
{
    std::string out;
    for (unsigned char c : text) {
        if (c == '"' || c == '\\') {
            out += '\\';
            out += static_cast<char>(c);
        } else if (c < 0x20) {
            char escape[8];
            snprintf(escape, sizeof(escape), "\\u%04x", c);
            out += escape;
        } else
            out += static_cast<char>(c);
    }
    return out;
}

static JSValueRef callCommunityInfo(JSContextRef context, JSObjectRef function, JSObjectRef, size_t, const JSValueRef[], JSValueRef*)
{
    auto* community = static_cast<Community::Service*>(JSObjectGetPrivate(function));
    if (!community)
        return toJSString(context, "null");
    return toJSString(context, "{\"revival\":\"" + std::string(Community::revivalName(community->revival())) + "\",\"name\":\"" + jsonEscape(community->name())
        + "\",\"pending\":" + (community->pending() ? "true" : "false") + "}");
}

// Parses the script's extras text into extras. On a line that doesn't parse, extras holds only the
// name in badField, so the service refuses the call by that name.
static void communityExtras(const std::string& text, Community::Extras& extras)
{
    std::string field;
    if (Community::parseExtras(text, extras, field))
        return;
    extras = { };
    extras.badField = field.empty() ? "extras" : field;
}

// The request number for the script, -1 for a call the service dropped with too many answers
// waiting, which the script answers busy.
static JSValueRef communityRequest(JSContextRef context, unsigned request)
{
    return JSValueMakeNumber(context, request ? static_cast<double>(request) : -1);
}

static JSValueRef callCommunityPost(JSContextRef context, JSObjectRef function, JSObjectRef, size_t count, const JSValueRef arguments[], JSValueRef*)
{
    auto* community = static_cast<Community::Service*>(JSObjectGetPrivate(function));
    if (!community || count < 4 || !JSValueIsString(context, arguments[0]) || !JSValueIsString(context, arguments[1]) || !JSValueIsString(context, arguments[2]))
        return JSValueMakeNumber(context, 0);
    Community::Post post;
    post.text = jsString(context, arguments[0]);
    post.topic = jsString(context, arguments[1]);
    post.searchKey = jsString(context, arguments[2]);
    post.spoiler = JSValueToBoolean(context, arguments[3]);
    // The extras' text, from the script. One that doesn't parse goes on as a field refusal, which
    // the service answers like any other.
    if (count >= 5 && JSValueIsString(context, arguments[4]))
        communityExtras(jsString(context, arguments[4]), post.extras);
    return communityRequest(context, community->post(post));
}

static JSValueRef callCommunityOpen(JSContextRef context, JSObjectRef function, JSObjectRef, size_t count, const JSValueRef arguments[], JSValueRef*)
{
    auto* community = static_cast<Community::Service*>(JSObjectGetPrivate(function));
    if (!community || count < 1 || !JSValueIsString(context, arguments[0]))
        return JSValueMakeNumber(context, 0);
    Community::Extras extras;
    communityExtras(jsString(context, arguments[0]), extras);
    return communityRequest(context, community->open(extras));
}

std::string installCommunity(JSGlobalContextRef context, Community::Service* community, JSObjectRef* notify, BridgeCalls* calls)
{
    *notify = nullptr;
    JSObjectRef wiiu = windowWiiu(context);
    if (!wiiu)
        return "no window.wiiu";
    JSValueRef arguments[] = {
        wiiu,
        makeFunction(context, "info", callCommunityInfo, community, calls),
        makeFunction(context, "post", callCommunityPost, community, calls),
        makeFunction(context, "open", callCommunityOpen, community, calls),
    };
    JSValueRef result = nullptr;
    auto error = runScript(context, communityScript(), "wiiu-community", arguments, std::size(arguments), &result);
    if (!error.empty())
        return error;
    JSObjectRef returned = result && JSValueIsObject(context, result) ? JSValueToObject(context, result, nullptr) : nullptr;
    if (!returned || !JSObjectIsFunction(context, returned))
        return "the script gave no notify function";
    JSValueProtect(context, returned);
    *notify = returned;
    return { };
}

std::string notifyCommunity(JSGlobalContextRef context, JSObjectRef notify, const Community::Result& result)
{
    std::string json = "{\"result\":\"" + jsonEscape(result.result) + "\",\"reason\":\"" + jsonEscape(result.reason) + "\",\"retryMs\":" + std::to_string(result.retryMs)
        + ",\"field\":\"" + jsonEscape(result.field) + "\",\"passed\":\"" + Community::fieldList(result.passed) + "\",\"unsupported\":\""
        + Community::fieldList(result.unsupported) + "\"}";
    JSValueRef arguments[] = { JSValueMakeNumber(context, result.request), toJSString(context, json) };
    JSValueRef exception = nullptr;
    JSObjectCallAsFunction(context, notify, nullptr, std::size(arguments), arguments, &exception);
    return exception ? exceptionText(context, exception) : std::string();
}

std::string notifyCommunityPending(JSGlobalContextRef context, JSObjectRef notify, bool pending)
{
    JSValueRef arguments[] = { JSValueMakeNumber(context, 0), toJSString(context, pending ? "{\"pending\":true}" : "{\"pending\":false}") };
    JSValueRef exception = nullptr;
    JSObjectCallAsFunction(context, notify, nullptr, std::size(arguments), arguments, &exception);
    return exception ? exceptionText(context, exception) : std::string();
}

std::string installTrailer(JSGlobalContextRef context, std::function<void(const std::string&)>* send, BridgeCalls* calls)
{
    JSObjectRef wiiu = windowWiiu(context);
    if (!wiiu)
        return "no window.wiiu";
    JSValueRef arguments[] = {
        wiiu,
        makeFunction(context, "send", callTrailerSend, send, calls),
        JSValueMakeNumber(context, kTrailerWhyLimit),
    };
    return runScript(context, trailerScript(), "wiiu-trailer", arguments, std::size(arguments));
}

std::string installSound(JSGlobalContextRef context, Sounds** slot, const std::vector<std::string>& names, BridgeCalls* calls)
{
    JSObjectRef wiiu = windowWiiu(context);
    if (!wiiu)
        return "no window.wiiu";
    std::string json = "[";
    for (size_t i = 0; i < names.size(); ++i) {
        if (i)
            json += ',';
        appendJSONString(json, names[i]);
    }
    json += ']';
    JSValueRef arguments[] = {
        wiiu,
        makeFunction(context, "play", callSoundPlay, slot, calls),
        makeFunction(context, "mute", callSoundMute, slot, calls),
        toJSString(context, json),
        makeFunction(context, "speakers", callSoundSpeakers, slot, calls),
    };
    return runScript(context, soundScript(), "wiiu-sound", arguments, std::size(arguments));
}

std::string installInput(JSGlobalContextRef context, Remotes** slot, const std::vector<std::string>& patterns, BridgeCalls* calls)
{
    JSObjectRef wiiu = windowWiiu(context);
    if (!wiiu)
        return "no window.wiiu";
    std::string json = "[";
    for (size_t i = 0; i < patterns.size(); ++i) {
        if (i)
            json += ',';
        appendJSONString(json, patterns[i]);
    }
    json += ']';
    JSValueRef arguments[] = {
        wiiu,
        makeFunction(context, "remotes", callInputRemotes, slot, calls),
        makeFunction(context, "rumble", callInputRumble, slot, calls),
        toJSString(context, json),
    };
    return runScript(context, inputScript(), "wiiu-input", arguments, std::size(arguments));
}

std::string installVideoMode(JSGlobalContextRef context, VideoMode::Driver* const* driver, BridgeCalls* calls)
{
    JSObjectRef wiiu = windowWiiu(context);
    if (!wiiu)
        return "no window.wiiu";

    JSObjectRef native = makeFunction(context, "videoplayer", callVideoMode, const_cast<VideoMode::Driver**>(driver), calls);

    JSValueRef arguments[] = { wiiu, native };
    return runScript(context, VideoMode::script(), "wiiu-videoplayer", arguments, std::size(arguments));
}

std::string installIdle(JSGlobalContextRef context, Idle** slot, JSObjectRef* notify, BridgeCalls* calls)
{
    *notify = nullptr;
    JSObjectRef wiiu = windowWiiu(context);
    if (!wiiu)
        return "no window.wiiu";
    JSValueRef arguments[] = {
        wiiu,
        makeFunction(context, "state", callIdleState, slot, calls),
        makeFunction(context, "keepAwake", callIdleKeepAwake, slot, calls),
        makeFunction(context, "setCard", callIdleSetCard, slot, calls),
    };
    JSValueRef result = nullptr;
    auto error = runScript(context, idleScript(), "wiiu-idle", arguments, std::size(arguments), &result);
    if (!error.empty())
        return error;
    JSObjectRef returned = result && JSValueIsObject(context, result) ? JSValueToObject(context, result, nullptr) : nullptr;
    if (!returned || !JSObjectIsFunction(context, returned))
        return "the script gave no notify function";
    JSValueProtect(context, returned);
    *notify = returned;
    return { };
}

static JSValueRef callCookiesClearHost(JSContextRef context, JSObjectRef, JSObjectRef, size_t count, const JSValueRef arguments[], JSValueRef*)
{
    if (!count)
        return JSValueMakeNumber(context, -1);
    return JSValueMakeNumber(context, deleteHostData(jsString(context, arguments[0])).cookies);
}

static JSValueRef callCookiesSignInAllowed(JSContextRef context, JSObjectRef, JSObjectRef, size_t, const JSValueRef[], JSValueRef*)
{
    return JSValueMakeBoolean(context, signInAllowed());
}

std::string installCookies(JSGlobalContextRef context, bool sealed)
{
    JSObjectRef wiiu = windowWiiu(context);
    if (!wiiu)
        return "no window.wiiu";
    JSValueRef arguments[] = {
        wiiu,
        makeFunction(context, "clearHost", callCookiesClearHost, nullptr, nullptr),
        makeFunction(context, "signInAllowed", callCookiesSignInAllowed, nullptr, nullptr),
        JSValueMakeBoolean(context, sealed),
    };
    return runScript(context, cookiesScript(), "wiiu-cookies", arguments, std::size(arguments));
}

std::string notifyIdle(JSGlobalContextRef context, JSObjectRef notify, const std::string& state)
{
    JSValueRef arguments[] = { toJSString(context, state) };
    JSValueRef exception = nullptr;
    JSObjectCallAsFunction(context, notify, nullptr, std::size(arguments), arguments, &exception);
    return exception ? exceptionText(context, exception) : std::string();
}

static JSValueRef callMediaSessionReport(JSContextRef context, JSObjectRef function, JSObjectRef, size_t count, const JSValueRef arguments[], JSValueRef*)
{
    auto* actions = static_cast<std::string*>(JSObjectGetPrivate(function));
    if (actions)
        *actions = count ? jsString(context, arguments[0]) : std::string();
    return JSValueMakeUndefined(context);
}

std::string installMediaSession(JSGlobalContextRef context, std::string* actions, JSObjectRef* run, BridgeCalls* calls)
{
    *run = nullptr;
    JSObjectRef global = JSContextGetGlobalObject(context);
    JSObjectRef navigatorObject = nullptr;
    {
        JSStringRef name = JSStringCreateWithUTF8CString("navigator");
        JSValueRef value = JSObjectGetProperty(context, global, name, nullptr);
        JSStringRelease(name);
        navigatorObject = value && JSValueIsObject(context, value) ? JSValueToObject(context, value, nullptr) : nullptr;
    }
    if (!navigatorObject)
        return "no navigator";
    JSValueRef arguments[] = {
        navigatorObject,
        global,
        makeFunction(context, "report", callMediaSessionReport, actions, calls),
    };
    JSValueRef result = nullptr;
    auto error = runScript(context, mediaSessionScript(), "wiiu-media-session", arguments, std::size(arguments), &result);
    if (!error.empty())
        return error;
    if (!result || JSValueIsNull(context, result))
        return { };
    JSObjectRef returned = JSValueIsObject(context, result) ? JSValueToObject(context, result, nullptr) : nullptr;
    if (!returned || !JSObjectIsFunction(context, returned))
        return "the script gave no run function";
    JSValueProtect(context, returned);
    *run = returned;
    return { };
}

std::string runMediaSession(JSGlobalContextRef context, JSObjectRef run, const std::string& action, double amount, bool* handled)
{
    *handled = false;
    JSValueRef arguments[] = {
        toJSString(context, action),
        amount >= 0 ? JSValueMakeNumber(context, amount) : JSValueMakeUndefined(context),
    };
    JSValueRef exception = nullptr;
    JSValueRef result = JSObjectCallAsFunction(context, run, nullptr, std::size(arguments), arguments, &exception);
    if (exception) {
        *handled = true;
        return exceptionText(context, exception);
    }
    *handled = result && JSValueToBoolean(context, result);
    return { };
}

} // namespace Biscotti
