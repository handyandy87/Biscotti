/*
 * window.wiiu.discovery over the JavaScriptCore C API. start() hands the run to the service's own
 * thread and returns; events go out from a timer on the engine thread, never from inside a call,
 * so onevent never runs while the page is still in start() or stop().
 */

#include "WebKit.h"
#include "DiscoveryBinding.h"

#include <JavaScriptCore/JSContextRef.h>
#include <JavaScriptCore/JSObjectRef.h>
#include <JavaScriptCore/JSStringRef.h>
#include <JavaScriptCore/JSValueRef.h>
#include <climits>
#include <cmath>
#include <coreinit/debug.h>
#include <cstdlib>
#include <cstring>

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

static void setProperty(JSContextRef context, JSObjectRef object, const char* name, JSValueRef value)
{
    JSStringRef jsName = JSStringCreateWithUTF8CString(name);
    JSObjectSetProperty(context, object, jsName, value, kJSPropertyAttributeNone, nullptr);
    JSStringRelease(jsName);
}

static JSValueRef getProperty(JSContextRef context, JSObjectRef object, const char* name, JSValueRef* exception)
{
    JSStringRef jsName = JSStringCreateWithUTF8CString(name);
    JSValueRef value = JSObjectGetProperty(context, object, jsName, exception);
    JSStringRelease(jsName);
    return value;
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

// A member of start()'s options as a number, fallback when it's missing or not one.
static double numberOption(JSContextRef context, JSObjectRef options, const char* name, double fallback, JSValueRef* exception)
{
    JSValueRef value = getProperty(context, options, name, exception);
    if (!value || JSValueIsUndefined(context, value))
        return fallback;
    double number = JSValueToNumber(context, value, exception);
    return std::isnan(number) ? fallback : number;
}

static unsigned milliseconds(double value)
{
    return value <= 0 ? 0 : value >= 3600000 ? 3600000 : static_cast<unsigned>(value);
}

static DiscoveryBinding* bindingOf(JSObjectRef object)
{
    return object ? static_cast<DiscoveryBinding*>(JSObjectGetPrivate(object)) : nullptr;
}

static JSValueRef getVersion(JSContextRef context, JSObjectRef, JSStringRef, JSValueRef*)
{
    return JSValueMakeNumber(context, Discovery::kVersion);
}

// Seconds until start() takes another run: 0 when it can now, -1 when none will come back.
static JSValueRef getNextStart(JSContextRef context, JSObjectRef object, JSStringRef, JSValueRef*)
{
    auto* binding = bindingOf(object);
    if (!binding)
        return JSValueMakeNumber(context, 0);
    unsigned ms = binding->service().nextStartMs();
    return JSValueMakeNumber(context, ms == UINT_MAX ? -1 : std::ceil(ms / 1000.0));
}

static JSValueRef getRunning(JSContextRef context, JSObjectRef object, JSStringRef, JSValueRef*)
{
    auto* binding = bindingOf(object);
    return JSValueMakeBoolean(context, binding && binding->service().running());
}

// start({ protocol, port, probe, timeoutMs, intervalMs }): true when the run started. A dead
// object, or options the service refuses, give false.
static JSValueRef start(JSContextRef context, JSObjectRef, JSObjectRef thisObject, size_t count, const JSValueRef arguments[], JSValueRef* exception)
{
    auto* binding = bindingOf(thisObject);
    if (!binding)
        return JSValueMakeBoolean(context, false);
    if (!count || !JSValueIsObject(context, arguments[0])) {
        OSReport("window.wiiu.discovery: start refused: no options\n");
        return JSValueMakeBoolean(context, false);
    }
    JSObjectRef options = JSValueToObject(context, arguments[0], exception);
    if (!options)
        return JSValueMakeBoolean(context, false);

    Discovery::Request request;
    JSValueRef protocol = getProperty(context, options, "protocol", exception);
    if (protocol && !JSValueIsUndefined(context, protocol))
        request.protocol = toStdString(context, protocol, exception);
    double port = numberOption(context, options, "port", 0, exception);
    request.port = port >= 1 && port <= 65535 && port == std::floor(port) ? static_cast<uint16_t>(port) : 0;
    JSValueRef probe = getProperty(context, options, "probe", exception);
    if (probe && JSValueIsString(context, probe))
        request.probe = toStdString(context, probe, exception);
    request.timeoutMs = milliseconds(numberOption(context, options, "timeoutMs", request.timeoutMs, exception));
    request.intervalMs = milliseconds(numberOption(context, options, "intervalMs", request.intervalMs, exception));
    if (*exception)
        return JSValueMakeBoolean(context, false);

    auto refusal = binding->service().start(request);
    if (refusal != Discovery::Refusal::None) {
        OSReport("window.wiiu.discovery: start refused: %s\n", Discovery::refusalName(refusal));
        return JSValueMakeBoolean(context, false);
    }
    binding->started();
    return JSValueMakeBoolean(context, true);
}

static JSValueRef stop(JSContextRef context, JSObjectRef, JSObjectRef thisObject, size_t, const JSValueRef[], JSValueRef*)
{
    if (auto* binding = bindingOf(thisObject))
        binding->stopped();
    return JSValueMakeUndefined(context);
}

static JSClassRef discoveryClass()
{
    static JSClassRef discoveryClass = [] {
        static const JSStaticValue values[] = {
            { "version", getVersion, nullptr, fixedProperty },
            { "running", getRunning, nullptr, fixedProperty },
            { "nextStartSeconds", getNextStart, nullptr, fixedProperty },
            { nullptr, nullptr, nullptr, 0 },
        };
        static const JSStaticFunction functions[] = {
            { "start", start, fixedProperty },
            { "stop", stop, fixedProperty },
            { nullptr, nullptr, 0 },
        };
        JSClassDefinition definition = kJSClassDefinitionEmpty;
        definition.className = "WiiUDiscovery";
        definition.staticValues = values;
        definition.staticFunctions = functions;
        return JSClassCreate(&definition);
    }();
    return discoveryClass;
}

// BISCOTTI_DISCOVERY_STARTS=fixed brings back the old budget: 16 starts a page load, none back
// until the next load.
static Discovery::Limits startLimits()
{
    Discovery::Limits limits;
    const char* mode = getenv("BISCOTTI_DISCOVERY_STARTS");
    if (mode && !strcmp(mode, "fixed")) {
        limits.maxStarts = 16;
        limits.refillMs = 0;
    }
    OSReport("window.wiiu.discovery: %u starts, %s\n", limits.maxStarts,
        limits.refillMs ? "one back every 20 s" : "none back until the page loads again");
    return limits;
}

DiscoveryBinding::DiscoveryBinding(std::vector<uint16_t> ports)
    : m_service(std::move(ports), startLimits())
    , m_timer([this] { poll(); })
{
    m_service.setLog([](const std::string& line) { OSReport("window.wiiu.discovery: %s\n", line.c_str()); });
}

DiscoveryBinding::~DiscoveryBinding()
{
    release();
}

void DiscoveryBinding::clear()
{
    release();
}

void DiscoveryBinding::install(JSGlobalContextRef context)
{
    release();
    m_service.resetStarts();
    m_context = JSGlobalContextRetain(context);
    m_object = JSObjectMake(context, discoveryClass(), this);
    JSValueProtect(context, m_object);
}

void DiscoveryBinding::release()
{
    m_timer.stop();
    m_service.stop();
    if (!m_object)
        return;
    JSObjectSetPrivate(m_object, nullptr);
    JSValueUnprotect(m_context, m_object);
    JSGlobalContextRelease(m_context);
    m_object = nullptr;
    m_context = nullptr;
}

void DiscoveryBinding::started()
{
    ++m_generation;
    m_timer.startRepeating(pollInterval);
}

void DiscoveryBinding::stopped()
{
    ++m_generation;
    m_service.stop();
    m_timer.stop();
}

void DiscoveryBinding::poll()
{
    unsigned generation = m_generation;
    for (auto& event : m_service.takeEvents()) {
        // What the page did in an earlier onevent can have taken its object away or started over.
        if (!m_object || generation != m_generation)
            break;
        JSContextRef context = m_context;
        JSObjectRef detail = JSObjectMake(context, nullptr, nullptr);
        switch (event.type) {
        case Discovery::Event::Type::Answer:
            setProperty(context, detail, "address", toJSString(context, event.address));
            setProperty(context, detail, "port", JSValueMakeNumber(context, event.port));
            setProperty(context, detail, "data", toJSString(context, event.data));
            fire("answer", detail);
            break;
        case Discovery::Event::Type::Done:
            setProperty(context, detail, "answers", JSValueMakeNumber(context, event.answers));
            setProperty(context, detail, "dropped", JSValueMakeNumber(context, event.dropped));
            fire("done", detail);
            break;
        case Discovery::Event::Type::Error:
            setProperty(context, detail, "error", toJSString(context, Discovery::errorName(event.error)));
            setProperty(context, detail, "dropped", JSValueMakeNumber(context, event.dropped));
            fire("error", detail);
            break;
        }
    }
    if (generation == m_generation && !m_service.running())
        m_timer.stop();
}

void DiscoveryBinding::fire(const char* type, JSValueRef detail)
{
    JSContextRef context = m_context;
    JSObjectRef object = m_object;
    JSValueRef handler = getProperty(context, object, "onevent", nullptr);
    if (!handler || !JSValueIsObject(context, handler) || !JSObjectIsFunction(context, JSValueToObject(context, handler, nullptr)))
        return;
    JSValueRef arguments[] = { toJSString(context, type), detail };
    JSValueRef exception = nullptr;
    JSObjectCallAsFunction(context, JSValueToObject(context, handler, nullptr), object, 2, arguments, &exception);
    if (exception)
        OSReport("window.wiiu.discovery onevent(%s) threw: %s\n", type, toStdString(context, exception, nullptr).c_str());
}

} // namespace Biscotti
