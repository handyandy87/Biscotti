/*
 * window.wiiu.connect over the JavaScriptCore C API. Commands go straight to the driver and answer
 * whether it took them. Events go out from a timer on the engine thread, never from inside a call,
 * so onevent never runs while the page is still in a command.
 */

#include "WebKit.h"
#include "ConnectBinding.h"

#include <JavaScriptCore/JSContextRef.h>
#include <JavaScriptCore/JSObjectRef.h>
#include <JavaScriptCore/JSStringRef.h>
#include <JavaScriptCore/JSValueRef.h>
#include <cmath>
#include <coreinit/debug.h>
#include <utility>

namespace Biscotti {

static constexpr auto pollInterval = 100_ms;
static constexpr JSPropertyAttributes fixedProperty = kJSPropertyAttributeReadOnly | kJSPropertyAttributeDontDelete;

static JSValueRef toJSString(JSContextRef context, const std::string& string)
{
    JSStringRef jsString = JSStringCreateWithUTF8CString(string.c_str());
    JSValueRef value = JSValueMakeString(context, jsString);
    JSStringRelease(jsString);
    return value;
}

static JSValueRef fromJSON(JSContextRef context, const std::string& json)
{
    JSStringRef jsString = JSStringCreateWithUTF8CString(json.c_str());
    JSValueRef value = JSValueMakeFromJSONString(context, jsString);
    JSStringRelease(jsString);
    return value ? value : JSValueMakeNull(context);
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

static JSValueRef getProperty(JSContextRef context, JSObjectRef object, const char* name, JSValueRef* exception)
{
    JSStringRef jsName = JSStringCreateWithUTF8CString(name);
    JSValueRef value = JSObjectGetProperty(context, object, jsName, exception);
    JSStringRelease(jsName);
    return value;
}

static ConnectBinding* bindingOf(JSObjectRef object)
{
    return object ? static_cast<ConnectBinding*>(JSObjectGetPrivate(object)) : nullptr;
}

static JSValueRef getVersion(JSContextRef context, JSObjectRef, JSStringRef, JSValueRef*)
{
    return JSValueMakeNumber(context, Connect::kVersion);
}

// The driver's snapshot as an object, which is a copy: the page reads it again for a newer one.
static JSValueRef getSnapshot(JSContextRef context, JSObjectRef object, JSStringRef, JSValueRef*)
{
    auto* binding = bindingOf(object);
    if (!binding)
        return JSValueMakeNull(context);
    return fromJSON(context, Connect::snapshotJSON(binding->driver().snapshot()));
}

// One command call: the argument, when the command takes one, is read as its kind and checked
// with Connect::refusal before the driver sees it. True when the driver took it.
static JSValueRef run(Connect::Command command, JSContextRef context, JSObjectRef thisObject, size_t count, const JSValueRef arguments[], JSValueRef* exception)
{
    auto* binding = bindingOf(thisObject);
    if (!binding)
        return JSValueMakeBoolean(context, false);
    Connect::CommandRequest request;
    request.command = command;
    bool hasArgument = count && !JSValueIsUndefined(context, arguments[0]);
    switch (command) {
    case Connect::Command::Seek:
        request.number = hasArgument ? JSValueToNumber(context, arguments[0], exception) : NAN;
        break;
    case Connect::Command::Shuffle:
        request.flag = hasArgument && JSValueToBoolean(context, arguments[0]);
        break;
    case Connect::Command::Repeat:
        request.text = hasArgument ? toStdString(context, arguments[0], exception) : std::string();
        break;
    case Connect::Command::Like:
        request.text = hasArgument ? toStdString(context, arguments[0], exception) : std::string();
        request.flag = count > 1 && JSValueToBoolean(context, arguments[1]);
        break;
    case Connect::Command::PlayContext:
        request.text = hasArgument ? toStdString(context, arguments[0], exception) : std::string();
        if (count > 1 && JSValueIsString(context, arguments[1]))
            request.track = toStdString(context, arguments[1], exception);
        break;
    case Connect::Command::AddToQueue:
    case Connect::Command::RemoveFromQueue:
    case Connect::Command::PlayNext:
    case Connect::Command::PlayQueued:
        request.text = hasArgument ? toStdString(context, arguments[0], exception) : std::string();
        break;
    case Connect::Command::MoveInQueue:
        request.text = hasArgument ? toStdString(context, arguments[0], exception) : std::string();
        request.number = count > 1 ? JSValueToNumber(context, arguments[1], exception) : NAN;
        break;
    case Connect::Command::Transfer:
        // No argument, null or "" is this console.
        if (hasArgument && JSValueIsString(context, arguments[0]))
            request.text = toStdString(context, arguments[0], exception);
        break;
    case Connect::Command::SleepTimer:
        request.number = hasArgument ? JSValueToNumber(context, arguments[0], exception) : NAN;
        break;
    case Connect::Command::SetSetting:
        request.text = hasArgument ? toStdString(context, arguments[0], exception) : std::string();
        request.number = count > 1 ? JSValueToNumber(context, arguments[1], exception) : NAN;
        break;
    case Connect::Command::PairWithCode:
    case Connect::Command::Video:
        request.flag = !hasArgument || JSValueToBoolean(context, arguments[0]);
        break;
    default:
        break;
    }
    if (exception && *exception)
        return JSValueMakeBoolean(context, false);
    auto reason = Connect::refusal(request);
    if (!reason.empty()) {
        OSReport("window.wiiu.connect: %s refused: %s\n", Connect::commandName(command), reason.c_str());
        return JSValueMakeBoolean(context, false);
    }
    return JSValueMakeBoolean(context, binding->driver().command(request));
}

#define CONNECT_COMMAND(name, command) \
    static JSValueRef name(JSContextRef context, JSObjectRef, JSObjectRef thisObject, size_t count, const JSValueRef arguments[], JSValueRef* exception) \
    { \
        return run(Connect::Command::command, context, thisObject, count, arguments, exception); \
    }

CONNECT_COMMAND(play, Play)
CONNECT_COMMAND(pause, Pause)
CONNECT_COMMAND(seek, Seek)
CONNECT_COMMAND(next, Next)
CONNECT_COMMAND(previous, Previous)
CONNECT_COMMAND(shuffle, Shuffle)
CONNECT_COMMAND(repeat, Repeat)
CONNECT_COMMAND(like, Like)
CONNECT_COMMAND(forgetAccount, ForgetAccount)
CONNECT_COMMAND(playContext, PlayContext)
CONNECT_COMMAND(addToQueue, AddToQueue)
CONNECT_COMMAND(removeFromQueue, RemoveFromQueue)
CONNECT_COMMAND(moveInQueue, MoveInQueue)
CONNECT_COMMAND(clearQueue, ClearQueue)
CONNECT_COMMAND(playNext, PlayNext)
CONNECT_COMMAND(playQueued, PlayQueued)
CONNECT_COMMAND(transfer, Transfer)
CONNECT_COMMAND(sleepTimer, SleepTimer)
CONNECT_COMMAND(pairWithCode, PairWithCode)
CONNECT_COMMAND(setSetting, SetSetting)
CONNECT_COMMAND(retryNow, RetryNow)
CONNECT_COMMAND(video, Video)

#undef CONNECT_COMMAND

static std::string trimmed(const std::string& text)
{
    size_t first = text.find_first_not_of(" \t\r\n");
    if (first == std::string::npos)
        return { };
    size_t last = text.find_last_not_of(" \t\r\n");
    return text.substr(first, last - first + 1);
}

// catalog(kind, args): args is an object with uri, query and offset as the kind takes them. The
// request id, or 0 when it's refused.
static JSValueRef catalog(JSContextRef context, JSObjectRef, JSObjectRef thisObject, size_t count, const JSValueRef arguments[], JSValueRef* exception)
{
    auto* binding = bindingOf(thisObject);
    if (!binding || !count || !JSValueIsString(context, arguments[0]))
        return JSValueMakeNumber(context, 0);
    Connect::CatalogRequest request;
    request.kind = toStdString(context, arguments[0], exception);
    if (count > 1 && JSValueIsObject(context, arguments[1])) {
        JSObjectRef args = JSValueToObject(context, arguments[1], exception);
        JSValueRef uri = args ? getProperty(context, args, "uri", exception) : nullptr;
        JSValueRef query = args ? getProperty(context, args, "query", exception) : nullptr;
        JSValueRef offset = args ? getProperty(context, args, "offset", exception) : nullptr;
        if (uri && JSValueIsString(context, uri))
            request.uri = toStdString(context, uri, exception);
        if (query && JSValueIsString(context, query))
            request.query = trimmed(toStdString(context, query, exception));
        if (offset && JSValueIsNumber(context, offset)) {
            double number = JSValueToNumber(context, offset, exception);
            request.offset = std::isfinite(number) && number >= 0 && number <= Connect::kMaxCatalogOffset ? static_cast<int64_t>(number) : -1;
        }
    }
    if (exception && *exception)
        return JSValueMakeNumber(context, 0);
    auto reason = Connect::catalogRefusal(request);
    if (!reason.empty()) {
        OSReport("window.wiiu.connect: catalog refused: %s\n", reason.c_str());
        return JSValueMakeNumber(context, 0);
    }
    return JSValueMakeNumber(context, binding->driver().catalog(request));
}

static JSClassRef connectClass()
{
    static JSClassRef connectClass = [] {
        static const JSStaticValue values[] = {
            { "version", getVersion, nullptr, fixedProperty },
            { "snapshot", getSnapshot, nullptr, fixedProperty },
            { nullptr, nullptr, nullptr, 0 },
        };
        static const JSStaticFunction functions[] = {
            { "play", play, fixedProperty },
            { "pause", pause, fixedProperty },
            { "seek", seek, fixedProperty },
            { "next", next, fixedProperty },
            { "previous", previous, fixedProperty },
            { "shuffle", shuffle, fixedProperty },
            { "repeat", repeat, fixedProperty },
            { "like", like, fixedProperty },
            { "forgetAccount", forgetAccount, fixedProperty },
            { "playContext", playContext, fixedProperty },
            { "addToQueue", addToQueue, fixedProperty },
            { "removeFromQueue", removeFromQueue, fixedProperty },
            { "moveInQueue", moveInQueue, fixedProperty },
            { "clearQueue", clearQueue, fixedProperty },
            { "playNext", playNext, fixedProperty },
            { "playQueued", playQueued, fixedProperty },
            { "transfer", transfer, fixedProperty },
            { "sleepTimer", sleepTimer, fixedProperty },
            { "pairWithCode", pairWithCode, fixedProperty },
            { "setSetting", setSetting, fixedProperty },
            { "retryNow", retryNow, fixedProperty },
            { "video", video, fixedProperty },
            { "catalog", catalog, fixedProperty },
            { nullptr, nullptr, 0 },
        };
        JSClassDefinition definition = kJSClassDefinitionEmpty;
        definition.className = "WiiUConnect";
        definition.staticValues = values;
        definition.staticFunctions = functions;
        return JSClassCreate(&definition);
    }();
    return connectClass;
}

ConnectBinding::ConnectBinding(Connect::Driver& driver)
    : m_driver(driver)
    , m_timer([this] { poll(); })
{
}

ConnectBinding::~ConnectBinding()
{
    release();
}

void ConnectBinding::clear()
{
    release();
}

void ConnectBinding::install(JSGlobalContextRef context)
{
    release();
    m_context = JSGlobalContextRetain(context);
    m_object = JSObjectMake(context, connectClass(), this);
    JSValueProtect(context, m_object);
    // Whatever happened before this page asked is in its first snapshot, not in its events, except
    // the lyrics ones, which the first poll sends.
    m_held = Connect::eventsKeptAtInstall(m_driver.takeEvents());
    m_timer.startRepeating(pollInterval);
}

void ConnectBinding::release()
{
    m_timer.stop();
    m_held.clear();
    if (!m_object)
        return;
    JSObjectSetPrivate(m_object, nullptr);
    JSValueUnprotect(m_context, m_object);
    JSGlobalContextRelease(m_context);
    m_object = nullptr;
    m_context = nullptr;
}

void ConnectBinding::poll()
{
    auto events = std::exchange(m_held, { });
    for (auto& event : m_driver.takeEvents())
        events.push_back(std::move(event));
    for (auto& event : events) {
        // What the page did in an earlier onevent can have taken its object away.
        if (!m_object)
            break;
        fire(event.type.c_str(), event.json);
    }
}

void ConnectBinding::fire(const char* type, const std::string& json)
{
    JSContextRef context = m_context;
    JSObjectRef object = m_object;
    JSValueRef handler = getProperty(context, object, "onevent", nullptr);
    if (!handler || !JSValueIsObject(context, handler) || !JSObjectIsFunction(context, JSValueToObject(context, handler, nullptr)))
        return;
    JSValueRef arguments[] = { toJSString(context, type), fromJSON(context, json) };
    JSValueRef exception = nullptr;
    JSObjectCallAsFunction(context, JSValueToObject(context, handler, nullptr), object, 2, arguments, &exception);
    if (exception)
        OSReport("window.wiiu.connect onevent(%s) threw: %s\n", type, toStdString(context, exception, nullptr).c_str());
}

} // namespace Biscotti
