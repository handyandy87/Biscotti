// Mac only: every installer in Bridge.cpp run in a real JavaScriptCore with stand-ins for the app's
// side, so the page's calls cross the C API the way the console's do. Bridge.cpp as it is (the
// Makefile takes its WebKit.h include out). Not in the CI lists: Linux has no JavaScriptCore
// framework.
//
//   make bridge-host-test

#include "Bridge.h"
#include "Biscotti.h"

#include <JavaScriptCore/JavaScriptCore.h>
#include <cstdio>
#include <string>

namespace Biscotti {
// Bridge.cpp's installCookies calls these, and nothing here does.
int deleteHostData(const std::string&) { return 0; }
bool signInAllowed() { return true; }
}

using namespace Biscotti;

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

static void answers(JSGlobalContextRef context, const char* name, const std::string& source, const std::string& expected)
{
    auto got = run(context, source);
    check(got == expected, name, got == expected ? std::string() : got);
}

struct FakeSounds : Sounds {
    std::vector<std::string> names() override { return { "decide" }; }
    bool play(const std::string& name) override { lastTarget = "app:" + name; return true; }
    bool play(const std::string&, const std::string& target, int channel) override
    {
        lastTarget = target;
        lastChannel = channel;
        return true;
    }
    void setMuted(bool on) override { muted = on; }
    std::string lastTarget;
    int lastChannel { -2 };
    bool muted { false };
};

struct FakeRemotes : Remotes {
    std::vector<RemoteInfo> list() override { return { }; }
    std::vector<std::string> patterns() override { return { "hover" }; }
    bool rumble(int channel, const std::string& pattern, int on, int off, int count) override
    {
        last = std::to_string(channel) + "," + pattern + "," + std::to_string(on) + "," + std::to_string(off) + "," + std::to_string(count);
        return true;
    }
    std::string last;
};

struct FakeIdle : Idle {
    std::string state() override { return "active"; }
    void keepAwake(bool on) override { awake = on; }
    void setCard(const std::string& title, const std::string&, const std::string&, const std::string&) override { card = title; }
    bool awake { false };
    std::string card;
};

int main()
{
    JSGlobalContextRef context = JSGlobalContextCreate(nullptr);
    Capabilities capabilities;
    check(installBridge(context, nullptr, nullptr, nullptr, &capabilities).empty(), "installBridge");

    // The lifecycle, app and idle scripts keep the page's window and its event calls.
    run(context, "var window = this; this.CustomEvent = function (type) { this.type = type; };"
        "this.dispatchEvent = function () { return true; }; this.addEventListener = function () { };");
    bool exited = false;
    std::function<void()> exitHandler = [&] { exited = true; };
    check(installLifecycle(context, &exitHandler).empty(), "installLifecycle");
    std::function<std::string()> address = [] { return std::string("192.168.1.2"); };
    check(installApp(context, &exitHandler, &address).empty(), "installApp");

    std::string chatSent;
    std::function<bool()> chatStart = [] { return true; };
    std::function<void(const std::string&)> chatUpdate = [&](const std::string& text) { chatSent = "update " + text; };
    std::function<void(const std::string&)> chatMessages = [&](const std::string& text) { chatSent = "messages " + text; };
    std::function<void(const std::string&)> chatEmotes = [&](const std::string& text) { chatSent = "emotes " + text; };
    std::function<void(const std::string&)> chatNotice = [&](const std::string& text) { chatSent = "notice " + text; };
    check(installChat(context, &chatStart, &chatUpdate, &chatMessages, &chatEmotes, &chatNotice).empty(), "installChat");
    std::string trailerSent;
    std::function<void(const std::string&)> trailerSend = [&](const std::string& text) { trailerSent = text; };
    check(installTrailer(context, &trailerSend).empty(), "installTrailer");

    FakeSounds sounds;
    Sounds* soundSlot = &sounds;
    check(installSound(context, &soundSlot, sounds.names()).empty(), "installSound");
    FakeRemotes remotes;
    Remotes* remoteSlot = &remotes;
    check(installInput(context, &remoteSlot, remotes.patterns()).empty(), "installInput");
    FakeIdle idle;
    Idle* idleSlot = &idle;
    JSObjectRef notify = nullptr;
    check(installIdle(context, &idleSlot, &notify).empty() && notify, "installIdle");
    check(installCookies(context, true).empty(), "installCookies");

    answers(context, "app.address reads the app's", "wiiu.app.address", "192.168.1.2");
    run(context, "wiiu.exit()");
    check(exited, "wiiu.exit() reaches the app");
    answers(context, "chat.start", "String(wiiu.chat.start())", "true");
    run(context, "wiiu.chat.update({channel: 'a'})");
    check(chatSent.rfind("update ", 0) == 0, "chat.update reaches the app", chatSent);
    run(context, "wiiu.chat.update({channel: 'a', title: 'Any% run', uptime: 3725})");
    check(chatSent.find("\"title\":\"Any% run\"") != std::string::npos && chatSent.find("\"uptime\":3725") != std::string::npos,
        "chat.update carries title and uptime to the app", chatSent);
    run(context, "wiiu.chat.messages([{id: 'm', badges: ['subscriber'], badgeUrls: ['https://static-cdn.jtvnw.net/badges/v1/s/2x', 'https://example.com/x']}])");
    check(chatSent.rfind("messages ", 0) == 0 && chatSent.find("\"badgeUrls\":[\"https://static-cdn.jtvnw.net/badges/v1/s/2x\"]") != std::string::npos,
        "chat.messages carries a badge picture URL to the app and drops one off the CDN", chatSent);
    run(context, "wiiu.chat.notice('This room is in slow mode.')");
    check(chatSent == "notice This room is in slow mode.", "chat.notice carries the refusal text to the app", chatSent);

    run(context, "wiiu.sound.play('decide', {target: 'remote', channel: 2})");
    check(sounds.lastTarget == "remote" && sounds.lastChannel == 2, "sound.play carries a target and channel");
    run(context, "wiiu.sound.play('decide', {target: 'remote', channel: 1e300})");
    check(sounds.lastChannel == 99, "a channel past int range arrives as 99", std::to_string(sounds.lastChannel));
    run(context, "wiiu.sound.mute()");
    check(sounds.muted, "sound.mute() mutes");

    run(context, "wiiu.input.rumble({channel: 1, on: 1e300, off: -1})");
    check(remotes.last == "1,,2147483647,0,1", "rumble numbers arrive inside int range", remotes.last);
    run(context, "wiiu.input.rumble({channel: 1e300, pattern: 'hover'})");
    check(remotes.last == "2147483647,hover,0,0,0", "a huge channel arrives at int's top", remotes.last);

    // A page that changes String.prototype.slice gets past the scripts' cuts, and the engine drops
    // what's over its own limit instead of handing it on.
    run(context, "var realSlice = String.prototype.slice; String.prototype.slice = function () { return this + ''; }");
    trailerSent.clear();
    run(context, "wiiu.trailer.step(wiiu.trailer.resolve('aaaaaaaaaaa'), 'w'.repeat(2000))");
    check(trailerSent.find("\"op\":\"resolve\"") != std::string::npos, "a trailer step over kTrailerJSONMost never reaches the app", trailerSent.substr(0, 80));
    chatSent.clear();
    run(context, "wiiu.chat.update({channel: 'c'.repeat(" + std::to_string(kChatJSONMost) + ")})");
    check(chatSent.empty(), "chat JSON over kChatJSONMost never reaches the app", std::to_string(chatSent.size()));
    run(context, "String.prototype.slice = realSlice");

    // A page that changes the builtins the scripts call gets its numbers refused, not converted.
    run(context, "var realMin = Math.min; Math.min = function () { return Infinity; }");
    remotes.last.clear();
    answers(context, "rumble with an infinite count is refused", "String(wiiu.input.rumble({channel: 0, on: 1, off: 1, count: 1}))", "false");
    check(remotes.last.empty(), "and never reaches the app", remotes.last);
    sounds.lastChannel = -2;
    answers(context, "sound.play with an infinite channel is refused", "String(wiiu.sound.play('decide', {target: 'remote', channel: 1}))", "false");
    check(sounds.lastChannel == -2, "and never reaches the app", std::to_string(sounds.lastChannel));
    run(context, "Math.min = realMin");

    run(context, "wiiu.idle.keepAwake(); wiiu.idle.setCard({title: 't'})");
    check(idle.awake && idle.card == "t", "idle.keepAwake and setCard reach the app");
    answers(context, "cookies.clearHost refuses a path", "String(wiiu.cookies.clearHost('a.com/x'))", "-1");
    answers(context, "cookies.clearHost takes a host", "String(wiiu.cookies.clearHost('A.com'))", "0");

    JSGlobalContextRelease(context);

    // A page that keeps its window.wiiu past its owner: once the owner revokes, no call reaches the
    // pointers it was given.
    {
        JSGlobalContextRef kept = JSGlobalContextCreate(nullptr);
        check(installBridge(kept, nullptr, nullptr, nullptr, &capabilities).empty(), "installBridge for the kept page");
        run(kept, "var window = this; this.CustomEvent = function (type) { this.type = type; };"
            "this.dispatchEvent = function () { return true; }; this.addEventListener = function () { };");
        BridgeCalls calls;
        int exits = 0, addresses = 0, starts = 0, updates = 0, sends = 0;
        std::function<void()> exitLater = [&] { ++exits; };
        std::function<std::string()> addressLater = [&] { ++addresses; return std::string("10.0.0.1"); };
        std::function<bool()> startLater = [&] { ++starts; return true; };
        std::function<void(const std::string&)> updateLater = [&](const std::string&) { ++updates; };
        std::function<void(const std::string&)> sendLater = [&](const std::string&) { ++sends; };
        FakeSounds soundsLater;
        Sounds* soundLater = &soundsLater;
        FakeRemotes remotesLater;
        Remotes* remoteLater = &remotesLater;
        FakeIdle idleLater;
        Idle* idleSlotLater = &idleLater;
        JSObjectRef notifyLater = nullptr;
        bool installed = installLifecycle(kept, &exitLater, &calls).empty()
            && installApp(kept, &exitLater, &addressLater, &calls).empty()
            && installChat(kept, &startLater, &updateLater, &updateLater, &updateLater, &updateLater, &calls).empty()
            && installTrailer(kept, &sendLater, &calls).empty()
            && installSound(kept, &soundLater, soundsLater.names(), &calls).empty()
            && installInput(kept, &remoteLater, remotesLater.patterns(), &calls).empty()
            && installIdle(kept, &idleSlotLater, &notifyLater, &calls).empty();
        check(installed && calls.size() == 17, "every installer hands its functions over", std::to_string(calls.size()));
        run(kept, "var page = wiiu; var played = page.sound.play;");
        run(kept, "page.chat.start()");
        check(starts == 1, "a call reaches the app before the revoke");
        calls.revoke();
        JSGarbageCollect(kept);
        check(calls.size() == 0, "revoke lets every function go");
        for (const char* call : { "page.exit()", "page.app.exit()", "page.chat.start()", "page.chat.update({channel: 'a'})",
                 "page.chat.messages([])", "page.trailer.cancel()", "page.sound.play('decide', {target: 'remote', channel: 1})",
                 "page.sound.mute(true)", "page.input.rumble({channel: 1, pattern: 'hover'})", "page.idle.keepAwake()",
                 "page.idle.setCard({title: 't'})" })
            check(run(kept, call) != "exception", call);
        answers(kept, "app.address answers empty after the revoke", "page.app.address", "");
        answers(kept, "sound.play answers false after the revoke", "String(played('decide'))", "false");
        answers(kept, "idle.state answers active after the revoke", "page.idle.state", "active");
        check(!exits && !addresses && starts == 1 && !updates && !sends, "no app function runs after the revoke");
        check(soundsLater.lastTarget.empty() && !soundsLater.muted && remotesLater.last.empty() && !idleLater.awake && idleLater.card.empty(),
            "no slot is read after the revoke");
        JSValueUnprotect(kept, notifyLater);
        JSGlobalContextRelease(kept);
    }

    printf(failures ? "%d failed\n" : "all passed\n", failures);
    return failures ? 1 : 0;
}
