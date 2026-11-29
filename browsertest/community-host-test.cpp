// Mac only: window.wiiu.community in a real JavaScriptCore, the Mac's own framework. Bridge.cpp as
// it is (the Makefile takes its WebKit.h include out), installBridge and installCommunity on a
// global context, and a Community::Service over the fake backend and a fake clock, so the page's
// calls go through the C API callbacks the console uses and the answers come back through
// notifyCommunity the way the engine's timer hands them. Not in the CI lists: Linux has no
// JavaScriptCore framework.
//
//   make community-host-test

#include "Bridge.h"
#include "TestPng.h"

#include <JavaScriptCore/JavaScriptCore.h>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <string>
#include <thread>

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

static bool answers(JSGlobalContextRef context, const char* name, const std::string& source, const std::string& expected)
{
    auto got = run(context, source);
    return check(got == expected, name, got == expected ? std::string() : got);
}

// The engine's timer: hands every result the service has to the page.
static unsigned deliver(Biscotti::Community::Service& service, JSGlobalContextRef context, JSObjectRef notify)
{
    unsigned delivered = 0;
    for (int i = 0; i < 1500 && !delivered; ++i) {
        for (auto& result : service.takeResults()) {
            auto error = Biscotti::notifyCommunity(context, notify, result);
            if (!error.empty())
                printf("notify threw: %s\n", error.c_str());
            ++delivered;
        }
        if (!delivered)
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    return delivered;
}

int main()
{
    using namespace Biscotti;
    std::atomic<uint64_t> now { 5000000 };
    Community::FakeBackend* fake = nullptr;
    Community::Config config;
    config.titleId = 0x00050000AAAA0001ULL;
    config.accessKey = 0x1234ABCDu;
    config.roseverse = { 4101, "Rose \"room\"" };
    Community::Service service(config, { }, [&] {
        auto backend = std::make_unique<Community::FakeBackend>();
        fake = backend.get();
        return backend;
    }, [&] { return now.load(); });

    JSGlobalContextRef context = JSGlobalContextCreate(nullptr);
    Capabilities capabilities;
    capabilities.community = true;
    check(installBridge(context, nullptr, nullptr, nullptr, &capabilities).empty(), "installBridge");
    JSObjectRef notify = nullptr;
    auto error = installCommunity(context, &service, &notify);
    check(error.empty() && notify, "installCommunity", error);

    answers(context, "has('community')", "wiiu.has('community') + ' ' + wiiu.has('community.version') + ' ' + wiiu.capabilities.community.version", "true true 4");
    answers(context, "wiiu.community.version", "wiiu.community.version", "4");
    answers(context, "no revival before the engine has looked", "wiiu.community.revival + '|' + wiiu.community.name", "|");
    service.prepare();
    for (int i = 0; i < 1000 && service.revival() == Community::Revival::None; ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    answers(context, "revival and name once it has", "wiiu.community.revival + '|' + wiiu.community.name", "roseverse|Rose \"room\"");

    run(context, "var seen = []; wiiu.community.post({ text: 'Listening to a song', topic: 'Song - Artist', searchKey: 'track:abc', spoiler: true }).then(function (r) { seen.push(JSON.stringify(r)); });");
    answers(context, "the Promise waits for the engine", "String(seen.length)", "0");
    check(fake->waitForPosts(1, 3000), "the post reached the fake backend");
    check(fake->lastPost().text == "Listening to a song" && fake->lastPost().topic == "Song - Artist" && fake->lastPost().searchKey == "track:abc" && fake->lastPost().spoiler,
        "with the text, topic, key and spoiler the page gave");
    check(fake->lastTitleId() == 0x00050000AAAA0001ULL && fake->lastAccessKey() == 0x1234ABCDu && fake->lastCommunityId() == 4101, "and the app's own title id, key and the community");
    check(deliver(service, context, notify) == 1, "one result comes back");
    answers(context, "the Promise settled by the time notify returns (microtasks ran)", "seen.join('|')", "{\"ok\":true,\"result\":\"posted\",\"reason\":\"\",\"retryMs\":0,\"field\":\"\",\"passed\":[],\"unsupported\":[]}");

    // A second at once: refused with the gap.
    run(context, "wiiu.community.post({ text: 'again' }).then(function (r) { seen.push(JSON.stringify(r)); });");
    check(deliver(service, context, notify) == 1, "the refusal comes back too");
    answers(context, "gap refusal with the whole wait", "seen[1]", "{\"ok\":false,\"result\":\"refused\",\"reason\":\"gap\",\"retryMs\":60000,\"field\":\"\",\"passed\":[],\"unsupported\":[]}");
    check(fake->posts() == 1, "and never reached the backend");

    // A cancel comes back with the result most failures share, so the page reads a screen failure.
    now += 60000;
    fake->setReturn(0xA1109680u, false);
    run(context, "wiiu.community.post({ text: 'back out' }).then(function (r) { seen.push(JSON.stringify(r)); });");
    check(deliver(service, context, notify) == 1, "the cancel comes back");
    answers(context, "a cancel is a screen failure", "seen[2]", "{\"ok\":false,\"result\":\"failed\",\"reason\":\"screen\",\"retryMs\":0,\"field\":\"\",\"passed\":[],\"unsupported\":[]}");

    now += 60000;
    fake->setReturn(0, true);
    fake->setReply({ Community::Outcome::Failed, "init" });
    run(context, "wiiu.community.post({ text: 'fails' }).then(function (r) { seen.push(JSON.stringify(r)); });");
    check(deliver(service, context, notify) == 1, "the failure comes back");
    answers(context, "failed with its reason", "seen[3]", "{\"ok\":false,\"result\":\"failed\",\"reason\":\"init\",\"retryMs\":0,\"field\":\"\",\"passed\":[],\"unsupported\":[]}");

    // Text with quotes, a newline and emoji gets there as typed.
    fake->setReply({ Community::Outcome::Launched, "" });
    run(context, "wiiu.community.post({ text: 'say \"hi\"\\n\\ud83d\\ude00 \\u00e9' }).then(function (r) { seen.push(r.result); });");
    check(deliver(service, context, notify) == 1, "a post with quotes and an emoji comes back");
    check(fake->lastPost().text == "say \"hi\"\n\xf0\x9f\x98\x80 \xc3\xa9", "the text arrives as UTF-8, unchanged", fake->lastPost().text);
    answers(context, "and posted", "seen[4]", "posted");

    // A lone surrogate would be cut off by JavaScriptCore's conversion to UTF-8, so the script
    // refuses it and nothing reaches the backend.
    now += 60000;
    unsigned before = fake->posts();
    run(context, "wiiu.community.post({ text: 'bad \\ud800 text' }).then(function (r) { seen.push(r.reason); });");
    run(context, "0");
    answers(context, "a lone surrogate is a text refusal", "seen[5]", "text");
    check(fake->posts() == before, "and nothing reached the backend");

    // A page that calls with the wrong types never gets past the script.
    answers(context, "post() of nothing resolves refused", "var q; wiiu.community.post().then(function (r) { q = r.reason; }); 'x'", "x");
    answers(context, "its answer, after the microtasks, is a text refusal", "String(q)", "text");

    // Extras through JavaScriptCore: bytes as hex, the page's community, the answer's lists.
    now += 60000;
    run(context, "wiiu.community.post({ text: 'card', communityId: 43, appData: new Uint8Array([1, 2, 255]), unproven: { appData: true } })"
                 ".then(function (r) { seen.push(r.result + ' ' + r.passed.join()); });");
    check(deliver(service, context, notify) == 1, "a post with extras comes back");
    check(fake->lastExtras().appData == std::vector<uint8_t>({ 1, 2, 255 }) && fake->lastCommunityId() == 43, "the engine gets the bytes and the page's community");
    answers(context, "posted with both listed as passed", "seen[6]", "posted communityId,appData");

    // An 800x450 JPEG header through the engine's check, flagged.
    now += 60000;
    run(context, "var j = new Uint8Array(40); j.set([0xff,0xd8,0xff,0xc0,0,17,8,1,194,3,32,3,1,34,0,2,17,1,3,17,1,0xff,0xd9]);"
                 "wiiu.community.post({ text: 'shot', externalImage: j.buffer, unproven: { externalImage: true } }).then(function (r) { seen.push(r.result + ' ' + r.passed.join()); });");
    check(deliver(service, context, notify) == 1, "a post with an image comes back");
    answers(context, "posted with the image", "seen[7]", "posted externalImage");
    run(context, "var k = new Uint8Array(40); k.set([0xff,0xd8,0xff,0xc0,0,17,8,1,224,2,128,3,1,34,0,2,17,1,3,17,1,0xff,0xd9]);"
                 "wiiu.community.post({ text: 'shot', externalImage: k, unproven: { externalImage: true } }).then(function (r) { seen.push(r.reason + ' ' + r.field); });");
    check(deliver(service, context, notify) == 1, "a 640x480 JPEG passes the page's header check and comes back");
    answers(context, "the engine refuses its size", "seen[8]", "field externalImage");

    // open, and a library that can't take a post id.
    run(context, "wiiu.community.open().then(function (r) { seen.push(r.ok + ' ' + r.result); });");
    check(deliver(service, context, notify) == 1, "open comes back");
    answers(context, "opened", "seen[9]", "true opened");
    check(fake->opens() == 1 && fake->lastCommunityId() == 4101, "on the Config's community");
    fake->setUnsupported(Community::fieldBit(Community::Field::PostId));
    run(context, "wiiu.community.open({ postId: 'AYMH', unproven: { postId: true } }).then(function (r) { seen.push(r.reason + ' ' + r.field + ' ' + r.unsupported.join()); });");
    check(deliver(service, context, notify) == 1, "the library's refusal comes back");
    answers(context, "named", "seen[10]", "unsupported postId postId");
    check(fake->opens() == 1, "and no portal opened");

    // A canvas's PNG data URL, turned into the JPEG on the service's thread.
    fake->setUnsupported(0);
    service.setPngDecoder(TestPng::decode);
    auto png = TestPng::write(800, 450, TestPng::chipRgba());
    static const char alphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string url = "data:image/png;base64,";
    for (size_t i = 0; i < png.size(); i += 3) {
        uint32_t group = png[i] << 16 | (i + 1 < png.size() ? png[i + 1] << 8 : 0) | (i + 2 < png.size() ? png[i + 2] : 0);
        url += alphabet[group >> 18 & 63];
        url += alphabet[group >> 12 & 63];
        url += i + 1 < png.size() ? alphabet[group >> 6 & 63] : '=';
        url += i + 2 < png.size() ? alphabet[group & 63] : '=';
    }
    now += 60000;
    run(context, "wiiu.community.post({ text: 'chip', externalImage: '" + url + "', unproven: { externalImage: true } }).then(function (r) { seen.push(r.result + ' ' + r.passed.join()); });");
    check(deliver(service, context, notify) == 1, "a post with a PNG data URL comes back");
    answers(context, "posted with the image", "seen[11]", "posted externalImage");
    unsigned width = 0, height = 0;
    auto sent = fake->lastExtras().externalImage;
    check(Community::jpegSize(sent.data(), sent.size(), width, height) && width == 800 && height == 450 && sent.size() <= Community::kChipTarget,
        "the fake was handed an 800x450 JPEG", std::to_string(sent.size()) + " bytes");

    // A loop of posts the engine refuses: 32 answers wait for it, the rest come back busy at once.
    run(context, "var burst = []; for (var i = 0; i < 40; i++) wiiu.community.post({ text: 'a', topic: '" + std::string(80, 't') + "' }).then(function (r) { burst.push(r.reason); });");
    answers(context, "the dropped calls are refused busy without waiting", "String(burst.length) + ' ' + burst.join()", "8 busy,busy,busy,busy,busy,busy,busy,busy");
    check(deliver(service, context, notify) == 32, "the 32 that waited come back");
    answers(context, "refused for their topic", "String(burst.length) + ' ' + burst[8] + ' ' + burst[39]", "40 topic topic");

    // A page that keeps window.wiiu.community after its owner revoked the calls reaches no service.
    {
        JSGlobalContextRef kept = JSGlobalContextCreate(nullptr);
        installBridge(kept, nullptr, nullptr, nullptr, &capabilities);
        BridgeCalls calls;
        JSObjectRef keptNotify = nullptr;
        check(installCommunity(kept, &service, &keptNotify, &calls).empty() && calls.size() == 3, "installCommunity hands its three functions over");
        run(kept, "var community = wiiu.community;");
        answers(kept, "info reaches the service before the revoke", "community.revival", "roseverse");
        calls.revoke();
        now += 60000;
        unsigned before = fake->posts();
        answers(kept, "info answers nothing after the revoke", "community.revival + '|' + community.name", "|");
        run(kept, "community.post({ text: 'late' })");
        check(fake->posts() == before && service.takeResults().empty(), "a post after the revoke never reaches the service");
        JSValueUnprotect(kept, keptNotify);
        JSGlobalContextRelease(kept);
    }

    // pending through the real calls: true while the library's setup holds the post, false once the
    // answer is out, and the change reaches window as an event.
    {
        JSGlobalContextRef paged = JSGlobalContextCreate(nullptr);
        run(paged, "var window = this; var events = [];"
                   "function CustomEvent(type, init) { this.type = type; this.detail = init.detail; }"
                   "window.dispatchEvent = function (e) { events.push(e.type + ':' + e.detail.pending); return true; };");
        installBridge(paged, nullptr, nullptr, nullptr, &capabilities);
        JSObjectRef pagedNotify = nullptr;
        check(installCommunity(paged, &service, &pagedNotify).empty(), "installCommunity on a page with window");
        now += 60000;
        answers(paged, "pending: false with nothing going", "String(wiiu.community.pending)", "false");
        unsigned slowFrom = fake->posts();
        fake->hold(true);
        run(paged, "var done = ''; var during = ''; wiiu.community.post({ text: 'slow' }).then(function (r) { done = r.result; }); during = String(wiiu.community.pending);");
        answers(paged, "pending: true right after post() returns", "during", "true");
        check(fake->waitForPosts(slowFrom + 1, 3000), "the slow post reached the fake");
        answers(paged, "pending: still true while the setup holds it", "String(wiiu.community.pending)", "true");
        check(notifyCommunityPending(paged, pagedNotify, true).empty(), "the true event goes out");
        fake->release();
        check(deliver(service, paged, pagedNotify) == 1, "the slow post comes back");
        answers(paged, "pending: false once it's answered", "String(wiiu.community.pending) + ' ' + done", "false posted");
        check(notifyCommunityPending(paged, pagedNotify, false).empty(), "the false event goes out");
        answers(paged, "pending: window heard both changes", "events.join()", "wiiucommunitypending:true,wiiucommunitypending:false");
        JSValueUnprotect(paged, pagedNotify);
        JSGlobalContextRelease(paged);
    }

    printf("%s\n", failures ? "FAILED" : "all passed");
    return failures ? 1 : 0;
}
