// Mac only: window.wiiu.gamepad in a real JavaScriptCore, the Mac's own framework. GamePadBinding.cpp
// as it is (the Makefile takes its WebKit.h include out), so the page's calls go through the C API
// callbacks the console uses.
//
//   make gamepad-host-test

#include "BindingValues.h"
#include "GamePadBinding.h"

#include <JavaScriptCore/JavaScriptCore.h>
#include <cstdio>
#include <new>
#include <string>

static int failures;

static bool check(bool ok, const char* name, const std::string& detail = { })
{
    printf("%s %s%s%s\n", ok ? "PASS" : "FAIL", name, detail.empty() ? "" : ": ", detail.c_str());
    if (!ok)
        ++failures;
    return ok;
}

static std::string run(JSGlobalContextRef context, const std::string& source)
{
    JSStringRef text = JSStringCreateWithUTF8CString(source.c_str());
    JSValueRef exception = nullptr;
    JSValueRef value = JSEvaluateScript(context, text, nullptr, nullptr, 1, &exception);
    JSStringRelease(text);
    if (exception || !value)
        return "exception";
    JSStringRef string = JSValueToStringCopy(context, value, nullptr);
    std::string out(JSStringGetMaximumUTF8CStringSize(string), '\0');
    out.resize(JSStringGetUTF8CString(string, out.data(), out.size()) - 1);
    JSStringRelease(string);
    return out;
}

// The string and property helpers every binding shares.
static void bindingValues(JSGlobalContextRef context)
{
    using namespace Biscotti;
    JSValueRef exception = nullptr;
    const std::string accents = "Pok\xC3\xA9mon \xF0\x9F\x8E\xAE";
    check(toStdString(context, toJSString(context, accents), &exception) == accents && !exception, "a UTF-8 string comes back as it went in");
    check(toStdString(context, toJSString(context, static_cast<const char*>(nullptr)), &exception).empty() && !exception, "a null string is empty");

    JSObjectRef object = JSObjectMake(context, nullptr, nullptr);
    setProperty(context, object, "open", JSValueMakeNumber(context, 1));
    setProperty(context, object, "fixed", JSValueMakeNumber(context, 2), kJSPropertyAttributeReadOnly);
    setProperty(context, object, "open", JSValueMakeNumber(context, 3));
    setProperty(context, object, "fixed", JSValueMakeNumber(context, 4));
    check(toStdString(context, getProperty(context, object, "open", &exception), &exception) == "3"
        && toStdString(context, getProperty(context, object, "fixed", &exception), &exception) == "2", "setProperty takes its attributes, none by default");

    JSStringRef source = JSStringCreateWithUTF8CString("({ toString() { throw 'no' } })");
    JSValueRef thrower = JSEvaluateScript(context, source, nullptr, nullptr, 1, nullptr);
    JSStringRelease(source);
    check(toStdString(context, thrower, &exception).empty() && exception, "a toString that throws gives an empty string and the exception");
}

int main()
{
    using namespace Biscotti;
    int released = 0;
    int mapped = 0;
    View::GamePad handlers;
    handlers.releaseKeys = [&](bool) { ++released; };
    handlers.setMapping = [&](const std::string&, const std::string&) { ++mapped; return true; };
    // The binding lives in storage the test owns, so the next one lands at the same address and a
    // call through a stale pointer would reach it.
    alignas(GamePadBinding) unsigned char storage[sizeof(GamePadBinding)];
    auto* binding = new (storage) GamePadBinding(handlers);

    JSGlobalContextRef context = JSGlobalContextCreate(nullptr);
    bindingValues(context);
    std::string error;
    binding->install(context, error);
    check(error.empty() && binding->object(), "install", error);
    JSStringRef name = JSStringCreateWithUTF8CString("gamepad");
    JSObjectSetProperty(context, JSContextGetGlobalObject(context), name, binding->object(), kJSPropertyAttributeNone, nullptr);
    JSStringRelease(name);

    check(run(context, "gamepad.releaseKeys(true)") == "true" && released == 1, "releaseKeys reaches the app");
    check(run(context, "gamepad.setMapping('a', 'b')") == "true" && mapped == 1, "setMapping reaches the app");

    // The View drops the binding (setGamePad({})) while the page keeps the object, then makes another.
    binding->~GamePadBinding();
    int releasedLater = 0;
    int mappedLater = 0;
    View::GamePad later;
    later.releaseKeys = [&](bool) { ++releasedLater; };
    later.setMapping = [&](const std::string&, const std::string&) { ++mappedLater; return true; };
    binding = new (storage) GamePadBinding(later);
    JSGarbageCollect(context);
    check(run(context, "gamepad.releaseKeys(true)") == "false" && released == 1 && !releasedLater, "releaseKeys after the binding is gone does nothing");
    check(run(context, "gamepad.setMapping('a', 'b')") == "false" && mapped == 1 && !mappedLater, "setMapping after the binding is gone does nothing");
    binding->~GamePadBinding();
    JSGlobalContextRelease(context);

    // A script that fails after it was handed the calls: the page keeps them, and they reach
    // nothing once the binding is gone.
    {
        int releasedFailed = 0;
        View::GamePad failing;
        failing.releaseKeys = [&](bool) { ++releasedFailed; };
        binding = new (storage) GamePadBinding(failing);
        JSGlobalContextRef broken = JSGlobalContextCreate(nullptr);
        run(broken, "Object.freeze = function (o) { this.kept = o; throw new Error('no'); }.bind(this)");
        std::string failed;
        binding->install(broken, failed);
        check(!failed.empty() && !binding->object(), "install fails when the script throws", failed);
        binding->~GamePadBinding();
        int releasedAfter = 0;
        View::GamePad after;
        after.releaseKeys = [&](bool) { ++releasedAfter; };
        binding = new (storage) GamePadBinding(after);
        check(run(broken, "kept.releaseKeys(true)") == "false" && !releasedFailed && !releasedAfter, "the calls of a failed install reach nothing");
        binding->~GamePadBinding();
        JSGlobalContextRelease(broken);
    }
    printf("%s\n", failures ? "FAILED" : "all passed");
    return failures ? 1 : 0;
}
