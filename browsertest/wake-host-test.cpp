// Mac only: window.wiiu.wake in a real JavaScriptCore, the Mac's own framework. Bridge.cpp as it is
// (the Makefile takes its WebKit.h include out), installBridge and installWake on a global context,
// and a Wake::Service over fakes, so the page's calls go through the C API callbacks the console
// uses. Not in the CI lists: Linux has no JavaScriptCore framework.
//
//   make wake-host-test

#include "Bridge.h"
#include "wake-fakes.h"

#include <JavaScriptCore/JavaScriptCore.h>
#include <cstdio>
#include <string>

namespace Biscotti {
// Bridge.cpp's installCookies calls these, and nothing here does.
int deleteHostData(const std::string&) { return 0; }
bool signInAllowed() { return true; }
}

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

// Runs source once and checks the answer against expected.
static bool answers(JSGlobalContextRef context, const char* name, const std::string& source, const std::string& expected)
{
    auto got = run(context, source);
    return check(got == expected, name, got == expected ? std::string() : got);
}

int main()
{
    using namespace Biscotti;
    auto script = std::make_shared<Script>();
    auto wake = service(script);

    JSGlobalContextRef context = JSGlobalContextCreate(nullptr);
    Capabilities capabilities;
    capabilities.wake = true;
    check(installBridge(context, nullptr, nullptr, nullptr, &capabilities).empty(), "installBridge");
    auto error = installWake(context, &wake);
    check(error.empty(), "installWake", error);

    answers(context, "wiiu.version is the bridge's", "String(wiiu.version)", bridgeVersionString());
    answers(context, "has('wake')", "wiiu.has('wake') + ' ' + wiiu.has('wake.version') + ' ' + wiiu.capabilities.wake.version", "true true 1");
    answers(context, "wiiu.wake.version", "wiiu.wake.version", "1");
    answers(context, "network() reads the fake network", "JSON.stringify(wiiu.wake.network())", "{\"address\":\"192.168.1.20\",\"netmask\":\"255.255.255.0\",\"broadcast\":\"192.168.1.255\"}");

    std::string send = "var packet = 'ff'.repeat(6) + 'a0b1c2d3e4f5'.repeat(16);"
                       "JSON.stringify(wiiu.wake.send({ address: '192.168.1.255', port: 9, packet: packet }))";
    answers(context, "send() goes through", send, "{\"ok\":true,\"reason\":\"\"}");
    check(script->sent.size() == 1 && script->sent[0].address == 0xc0a801ff && script->sent[0].port == 9, "to 192.168.1.255:9");
    check(script->sent.size() == 1 && script->sent[0].bytes.size() == 102 && script->sent[0].bytes.substr(0, 6) == std::string(6, '\xff')
            && script->sent[0].bytes.substr(6, 6) == "\xa0\xb1\xc2\xd3\xe4\xf5",
        "the datagram is the magic packet");

    // The page's own checks, and then the engine's.
    answers(context, "port 80", "JSON.stringify(wiiu.wake.send({ address: '192.168.1.255', port: 80, packet: packet }))", "{\"ok\":false,\"reason\":\"port\"}");
    answers(context, "the console's own address, refused by the engine", "JSON.stringify(wiiu.wake.send({ address: '192.168.1.20', port: 9, packet: packet }))", "{\"ok\":false,\"reason\":\"address\"}");
    answers(context, "another device's address, refused by the engine", "JSON.stringify(wiiu.wake.send({ address: '192.168.1.161', port: 9, packet: packet }))", "{\"ok\":false,\"reason\":\"address\"}");
    answers(context, "another subnet's broadcast, refused by the engine", "JSON.stringify(wiiu.wake.send({ address: '10.0.0.255', port: 9, packet: packet }))", "{\"ok\":false,\"reason\":\"address\"}");
    answers(context, "a short packet", "JSON.stringify(wiiu.wake.send({ address: '192.168.1.255', port: 9, packet: 'ff' }))", "{\"ok\":false,\"reason\":\"packet\"}");
    std::string notMagic = "JSON.stringify(wiiu.wake.send({ address: '192.168.1.255', port: 9, packet: 'ab'.repeat(102) }))";
    answers(context, "102 bytes that aren't a magic packet, refused by the engine", notMagic, "{\"ok\":false,\"reason\":\"packet\"}");
    check(script->sent.size() == 1, "refusals sent nothing", std::to_string(script->sent.size()));

    // The rate limit, seen from the page: 9 more go, then rate.
    std::string many = "var r = []; for (var i = 0; i < 12; i++) r.push(wiiu.wake.send({ address: '255.255.255.255', port: 7, packet: packet }).reason); r.join()";
    answers(context, "ten sends in all, then rate", many, ",,,,,,,,,rate,rate,rate");

    script->network = { false, 0, 0 };
    answers(context, "network() is null with the network down", "String(wiiu.wake.network())", "null");
    wake = service(script);
    context = JSGlobalContextCreate(nullptr);
    installBridge(context, nullptr, nullptr, nullptr, &capabilities);
    installWake(context, &wake);
    script->now += 1000000;
    answers(context, "send() with the network down", send, "{\"ok\":false,\"reason\":\"network\"}");

    // The View drops the service (setWake(false)) while the page keeps its functions.
    wake.reset();
    answers(context, "network() after the service is gone", "String(wiiu.wake.network())", "null");
    answers(context, "send() after the service is gone", "JSON.stringify(wiiu.wake.send({ address: '192.168.1.255', port: 9, packet: packet }))",
        "{\"ok\":false,\"reason\":\"packet\"}");

    printf("%s\n", failures ? "FAILED" : "all passed");
    return failures ? 1 : 0;
}
