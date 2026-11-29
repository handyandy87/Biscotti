/*
 * window.wiiu.gamepad over the JavaScriptCore C API. The object itself is made by gamePadScript()
 * around three native calls; the engine thread hands it buttons and sticks through the function the
 * script gives back, once an edge and at most once a loop for the sticks, and only when they moved.
 */
#include "WebKit.h"
#include "GamePadBinding.h"
#include "GamePadScript.h"
#include <JavaScriptCore/JSContextRef.h>
#include <JavaScriptCore/JSObjectRef.h>
#include <JavaScriptCore/JSStringRef.h>
#include <JavaScriptCore/JSValueRef.h>
#include <cmath>
#include <coreinit/debug.h>

namespace Biscotti {

// A stick has to move this far on an axis for the page to hear of it again.
static constexpr float stickStep = 1.0f / 64;

static JSValueRef toJSString(JSContextRef context, const char* string)
{
    JSStringRef jsString = JSStringCreateWithUTF8CString(string ? string : "");
    JSValueRef value = JSValueMakeString(context, jsString);
    JSStringRelease(jsString);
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

static std::string exceptionText(JSContextRef context, JSValueRef exception)
{
    JSValueRef ignored = nullptr;
    return toStdString(context, exception, &ignored);
}

static GamePadBinding* bindingOf(JSObjectRef function)
{
    return function ? static_cast<GamePadBinding*>(JSObjectGetPrivate(function)) : nullptr;
}

// setMapping(name, action): what the app's table says, false for a dead object or a name or action
// it doesn't know.
static JSValueRef setMapping(JSContextRef context, JSObjectRef function, JSObjectRef, size_t count, const JSValueRef arguments[], JSValueRef* exception)
{
    auto* binding = bindingOf(function);
    if (!binding || count < 2 || !binding->handlers().setMapping)
        return JSValueMakeBoolean(context, false);
    auto name = toStdString(context, arguments[0], exception);
    auto action = toStdString(context, arguments[1], exception);
    if (*exception)
        return JSValueMakeBoolean(context, false);
    bool done = binding->handlers().setMapping(name, action);
    OSReport("window.wiiu.gamepad: setMapping(%s, %s) %s\n", name.c_str(), action.c_str(), done ? "done" : "refused");
    return JSValueMakeBoolean(context, done);
}

// releaseKeys(true) leaves the buttons and sticks to the app's keys and scrolling, false takes them.
static JSValueRef releaseKeys(JSContextRef context, JSObjectRef function, JSObjectRef, size_t count, const JSValueRef arguments[], JSValueRef*)
{
    auto* binding = bindingOf(function);
    if (!binding || !binding->handlers().releaseKeys)
        return JSValueMakeBoolean(context, false);
    bool toApp = !count || JSValueToBoolean(context, arguments[0]);
    binding->handlers().releaseKeys(toApp);
    OSReport("window.wiiu.gamepad: releaseKeys(%s), the %s has the GamePad\n", toApp ? "true" : "false", toApp ? "app" : "page");
    return JSValueMakeBoolean(context, true);
}

// A function object with the binding as its private data, so a call after the page left finds none.
static JSObjectRef nativeFunction(JSContextRef context, GamePadBinding* binding, JSObjectCallAsFunctionCallback call)
{
    JSClassDefinition definition = kJSClassDefinitionEmpty;
    definition.className = "WiiUGamePadCall";
    definition.callAsFunction = call;
    JSClassRef functionClass = JSClassCreate(&definition);
    JSObjectRef function = JSObjectMake(context, functionClass, binding);
    JSClassRelease(functionClass);
    return function;
}

GamePadBinding::GamePadBinding(View::GamePad handlers)
    : m_handlers(std::move(handlers))
{
}

GamePadBinding::~GamePadBinding()
{
    release();
}

void GamePadBinding::clear()
{
    release();
    m_pressed = 0;
    if (m_handlers.newPage)
        m_handlers.newPage();
}

void GamePadBinding::install(JSGlobalContextRef context, std::string& error)
{
    release();
    JSValueRef exception = nullptr;
    JSStringRef script = JSStringCreateWithUTF8CString(gamePadScript());
    JSStringRef sourceURL = JSStringCreateWithUTF8CString("wiiu-gamepad");
    JSValueRef made = JSEvaluateScript(context, script, nullptr, sourceURL, 1, &exception);
    JSStringRelease(sourceURL);
    JSStringRelease(script);
    if (exception || !made || !JSValueIsObject(context, made)) {
        error = exception ? exceptionText(context, exception) : "the script gave no function";
        return;
    }
    JSObjectRef calls[] = {
        nativeFunction(context, this, setMapping),
        nativeFunction(context, this, releaseKeys),
    };
    JSValueRef arguments[] = { calls[0], calls[1] };
    // The script has had both calls, so a failure from here cuts them off before it returns.
    auto fail = [&](std::string why) {
        for (auto call : calls)
            JSObjectSetPrivate(call, nullptr);
        error = std::move(why);
    };
    JSValueRef pair = JSObjectCallAsFunction(context, JSValueToObject(context, made, nullptr), nullptr, std::size(arguments), arguments, &exception);
    if (exception || !pair || !JSValueIsObject(context, pair))
        return fail(exception ? exceptionText(context, exception) : "the script gave no object");
    JSObjectRef both = JSValueToObject(context, pair, nullptr);
    JSValueRef object = JSObjectGetPropertyAtIndex(context, both, 0, nullptr);
    JSValueRef dispatch = JSObjectGetPropertyAtIndex(context, both, 1, nullptr);
    if (!JSValueIsObject(context, object) || !JSValueIsObject(context, dispatch))
        return fail("the script gave no object and dispatch");
    m_context = JSGlobalContextRetain(context);
    m_object = JSValueToObject(context, object, nullptr);
    m_dispatch = JSValueToObject(context, dispatch, nullptr);
    JSValueProtect(context, m_object);
    JSValueProtect(context, m_dispatch);
    for (int i = 0; i < 2; ++i) {
        m_calls[i] = calls[i];
        JSValueProtect(context, m_calls[i]);
    }
    for (int axis = 0; axis < 4; ++axis)
        m_sent[axis] = m_sticks[axis] = 0;
}

void GamePadBinding::release()
{
    if (!m_object)
        return;
    for (auto& call : m_calls) {
        JSObjectSetPrivate(call, nullptr);
        JSValueUnprotect(m_context, call);
        call = nullptr;
    }
    JSValueUnprotect(m_context, m_object);
    JSValueUnprotect(m_context, m_dispatch);
    JSGlobalContextRelease(m_context);
    m_object = nullptr;
    m_dispatch = nullptr;
    m_context = nullptr;
}

void GamePadBinding::button(const char* name, uint32_t bit, bool down)
{
    m_pressed = down ? m_pressed | bit : m_pressed & ~bit;
    dispatch(down ? "buttondown" : "buttonup", name);
}

void GamePadBinding::sticks(float leftX, float leftY, float rightX, float rightY)
{
    float now[4] { leftX, leftY, rightX, rightY };
    bool moved = false;
    for (int axis = 0; axis < 4; ++axis) {
        m_sticks[axis] = now[axis];
        if (std::fabs(now[axis] - m_sent[axis]) >= stickStep || (now[axis] == 0) != (m_sent[axis] == 0))
            moved = true;
    }
    if (!moved)
        return;
    for (int axis = 0; axis < 4; ++axis)
        m_sent[axis] = now[axis];
    dispatch("stick", nullptr);
}

void GamePadBinding::dispatch(const char* type, const char* name)
{
    if (!m_object)
        return;
    JSContextRef context = m_context;
    JSValueRef arguments[] = {
        toJSString(context, type),
        name ? toJSString(context, name) : JSValueMakeNull(context),
        JSValueMakeNumber(context, m_pressed),
        JSValueMakeNumber(context, m_sticks[0]),
        JSValueMakeNumber(context, m_sticks[1]),
        JSValueMakeNumber(context, m_sticks[2]),
        JSValueMakeNumber(context, m_sticks[3]),
    };
    JSValueRef exception = nullptr;
    JSObjectCallAsFunction(context, m_dispatch, nullptr, std::size(arguments), arguments, &exception);
    if (exception)
        OSReport("window.wiiu.gamepad: a %s listener threw: %s\n", type, exceptionText(context, exception).c_str());
}

} // namespace Biscotti
