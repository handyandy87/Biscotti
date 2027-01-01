// Mac and CI checks for Community against the fake backend: what post() refuses and in which order,
// the 60 s gap on a fake clock, a post that goes, the post screen's answer read after the app gets
// the foreground back, failures, the one-at-a-time rule across the process, the
// revival check, the Config from the environment, that no log line carries text, an id or a key, and
// where the olv backend says its nn_olv.rpl came from, the order and answers of its post setters,
// a post the app's exit stops before the post screen, the wait for the thread at the end (whole
// while the app runs, bounded at the exit), the exit's drain, a HOME release that stops a post
// before its switch request, the setup ahead of the first post, the homebrew community table, and the chip picture's PNG to JPEG conversion. Given a folder, it
// leaves chip.png and chip.jpg there for chip-roundtrip.py.
//
//   make community-test
//   community-test [folder]

#include "Community.h"
#include "CommunityOlvPost.h"
#include "CommunityOlvSource.h"
#include "HomebrewCommunity.h"
#include "TestPng.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

using namespace Biscotti::Community;
static int failures;

static bool check(bool ok, const char* name, const std::string& detail = { })
{
    printf("%s %s%s%s\n", ok ? "PASS" : "FAIL", name, detail.empty() ? "" : ": ", detail.c_str());
    if (!ok)
        ++failures;
    return ok;
}

// What a test hands the service: the fake it keeps a pointer to, a clock it sets, and the log.
struct Rig {
    FakeBackend* fake { nullptr };
    std::atomic<uint64_t> now { 1000000 };
    std::mutex logLock;
    std::vector<std::string> lines;
    std::unique_ptr<Service> service;

    explicit Rig(Config config, Revival revival = Revival::Roseverse, Limits limits = { })
    {
        service = std::make_unique<Service>(std::move(config), limits, [this, revival] {
            auto backend = std::make_unique<FakeBackend>();
            backend->setRevival(revival);
            fake = backend.get();
            return backend;
        }, [this] { return now.load(); });
        service->setLog([this](const std::string& line) {
            std::lock_guard<std::mutex> hold(logLock);
            lines.push_back(line);
        });
    }

    // Results as they come, up to count or timeoutMs.
    std::vector<Result> wait(size_t count, unsigned timeoutMs = 3000)
    {
        std::vector<Result> all;
        auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
        while (all.size() < count && std::chrono::steady_clock::now() < deadline) {
            for (auto& result : service->takeResults())
                all.push_back(std::move(result));
            if (all.size() < count)
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        return all;
    }

    // The line, now or within timeoutMs. For lines the service's thread writes on its own time.
    bool logGets(const std::string& text, unsigned timeoutMs = 3000)
    {
        auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
        while (!logHas(text)) {
            if (std::chrono::steady_clock::now() >= deadline)
                return false;
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        return true;
    }

    bool logHas(const std::string& text)
    {
        std::lock_guard<std::mutex> hold(logLock);
        for (auto& line : lines) {
            if (line.find(text) != std::string::npos)
                return true;
        }
        return false;
    }
};

// A Config with a community on each revival and an app's own title id and key.
static Config fullConfig()
{
    Config config;
    config.titleId = 0x00050000AAAA0001ULL;
    config.accessKey = 0x1234ABCDu;
    config.roseverse = { 4101, "ConnectU Rose" };
    config.juxt = { 4202, "ConnectU Juxt" };
    config.protaverse = { 4303, "ConnectU Prota" };
    return config;
}

static Post sample()
{
    Post post;
    post.text = "Listening to a song";
    post.topic = "Song - Artist";
    post.searchKey = "track:abc";
    return post;
}

static Result one(Rig& rig, const Post& post)
{
    rig.service->post(post);
    auto results = rig.wait(1);
    return results.empty() ? Result { } : results[0];
}

static void encoding()
{
    std::vector<uint16_t> units;
    check(utf8ToUtf16("abc", units) && units.size() == 3, "ascii is one unit each");
    check(utf8ToUtf16("\xc3\xa9", units) && units.size() == 1 && units[0] == 0xe9, "two byte sequence");
    check(utf8ToUtf16("\xe2\x82\xac", units) && units.size() == 1 && units[0] == 0x20ac, "three byte sequence");
    check(utf8ToUtf16("\xf0\x9f\x98\x80", units) && units.size() == 2 && units[0] == 0xd83d && units[1] == 0xde00, "four bytes make a surrogate pair");
    check(utf8ToUtf16("", units) && units.empty(), "empty is fine");
    check(!utf8ToUtf16("\xc3", units) && units.empty(), "a cut-off sequence is refused and out is emptied");
    check(!utf8ToUtf16("\xc0\xaf", units), "an overlong slash is refused");
    check(!utf8ToUtf16("\xe0\x80\x80", units), "an overlong three byte sequence is refused");
    check(!utf8ToUtf16("\xed\xa0\x80", units), "a surrogate is refused");
    check(!utf8ToUtf16("\xf4\x90\x80\x80", units), "past U+10FFFF is refused");
    check(!utf8ToUtf16("\xf5\x80\x80\x80", units), "a lead byte past F4 is refused");
    check(!utf8ToUtf16("\x80", units), "a stray continuation byte is refused");
    check(!utf8ToUtf16(std::string("a\0b", 3), units), "a NUL is refused");
    check(!utf8ToUtf16("a\xc3\x28", units), "a bad continuation byte is refused");
}

static void refusals()
{
    {
        Rig rig(fullConfig());
        Post post = sample();
        post.text = std::string(201, 'a');
        auto result = one(rig, post);
        check(result.result == "refused" && result.reason == "text", "201 units of text is refused", result.reason);
        check(rig.fake->posts() == 0, "a refused post never reaches the backend");
        post.text = std::string(200, 'a');
        result = one(rig, post);
        check(result.result == "posted", "200 units of text goes", result.reason);
    }
    {
        // 100 emoji is 200 units, 101 is 202.
        Rig rig(fullConfig());
        Post post = sample();
        for (int i = 0; i < 101; ++i)
            post.text += "\xf0\x9f\x98\x80";
        check(one(rig, post).reason == "text", "units are counted, not bytes or characters");
        post.text.clear();
        for (int i = 0; i < 100; ++i)
            post.text += "\xf0\x9f\x98\x80";
        check(one(rig, post).result == "posted", "100 emoji is 200 units and goes");
    }
    {
        Rig rig(fullConfig());
        Post post = sample();
        post.text = "bad \xff";
        check(one(rig, post).reason == "text", "text that isn't UTF-8 is refused");
        post = sample();
        post.topic = std::string(51, 't');
        check(one(rig, post).reason == "topic", "a 51 unit topic is refused");
        post = sample();
        post.searchKey = std::string(51, 'k');
        check(one(rig, post).reason == "searchKey", "a 51 unit search key is refused");
        post = sample();
        post.text = "";
        post.topic = std::string(50, 't');
        post.searchKey = std::string(50, 'k');
        check(one(rig, post).result == "posted" && rig.fake->lastPost().topic == post.topic && rig.fake->lastPost().searchKey == post.searchKey,
            "empty text with a 50 unit topic and key goes intact");
    }
    {
        // No title id, no access key, no communities: nothing may reach the backend.
        Rig rig(Config { });
        auto result = one(rig, sample());
        check(result.result == "refused" && result.reason == "community", "an empty Config is a community refusal", result.reason);
        check(rig.fake->posts() == 0 && rig.fake->detections() == 0, "an empty Config never touches the backend");
        check(!rig.service->configured(), "an empty Config isn't configured");
    }
    {
        Config config = fullConfig();
        config.accessKey = 0;
        Rig rig(config);
        check(one(rig, sample()).reason == "community", "no access key is a community refusal");
        config = fullConfig();
        config.titleId = 0;
        Rig second(config);
        check(one(second, sample()).reason == "community", "no title id is a community refusal");
        config = fullConfig();
        config.roseverse = { };
        config.juxt = { };
        config.protaverse = { };
        Rig third(config);
        check(one(third, sample()).reason == "community", "no community anywhere is a community refusal");
    }
    {
        // A community on Juxt only, and the console is on Roseverse.
        Config config = fullConfig();
        config.roseverse = { };
        config.protaverse = { };
        Rig rig(config, Revival::Roseverse);
        check(rig.service->configured(), "one community is enough to be configured");
        auto result = one(rig, sample());
        check(result.result == "refused" && result.reason == "community", "no community for the revival there", result.reason);
        check(rig.fake->posts() == 0, "and nothing posts");
        check(rig.service->revival() == Revival::Roseverse, "the revival was still found");
    }
    {
        Rig rig(fullConfig(), Revival::None);
        auto result = one(rig, sample());
        check(result.result == "refused" && result.reason == "revival", "no revival is a revival refusal", result.reason);
        check(rig.fake->posts() == 0, "no revival, nothing posts");
        check(rig.service->revival() == Revival::None && rig.service->name().empty(), "no revival, no name");
        // The library may load later, so the next post asks again.
        rig.fake->setRevival(Revival::Juxt);
        result = one(rig, sample());
        check(result.result == "posted" && rig.service->revival() == Revival::Juxt, "a revival that shows up later is found by the next post");
        check(rig.fake->lastCommunityId() == 4202, "and the post goes to Juxt's community", std::to_string(rig.fake->lastCommunityId()));
    }
    {
        // Shape comes before the config, which comes before the gap.
        Rig rig(Config { });
        Post post = sample();
        post.text = std::string(300, 'x');
        check(one(rig, post).reason == "text", "text is checked before the config");
    }
}

static void outcomes()
{
    Rig rig(fullConfig());
    Post post = sample();
    post.spoiler = true;
    unsigned request = rig.service->post(post);
    auto results = rig.wait(1);
    check(results.size() == 1 && results[0].request == request && results[0].result == "posted" && results[0].reason.empty(), "a post that goes");
    check(rig.fake->lastTitleId() == 0x00050000AAAA0001ULL && rig.fake->lastAccessKey() == 0x1234ABCDu && rig.fake->lastCommunityId() == 4101,
        "the backend got the app's title id, key and the revival's community");
    check(rig.fake->lastPost().text == post.text && rig.fake->lastPost().topic == post.topic && rig.fake->lastPost().searchKey == post.searchKey
            && rig.fake->lastPost().spoiler,
        "the backend got the text, topic, key and spoiler flag as given");
    check(rig.service->revival() == Revival::Roseverse && rig.service->name() == "ConnectU Rose", "the page's revival and name");

    check(results.size() == 1 && results[0].outcome == "posted" && results[0].hasRawResult && results[0].rawResult == 0 && !results[0].postId.empty(),
        "posted is a result of 0 with a post id, kept for the next result shape");

    // A failure before the launch carries its reason and starts no gap.
    rig.now += 61000;
    rig.fake->setReply({ Outcome::Failed, "screen" });
    auto result = one(rig, post);
    check(result.result == "failed" && result.reason == "screen" && result.outcome.empty(), "a failure carries its reason", result.reason + "/" + result.result);
    rig.fake->setReply({ Outcome::Failed, "" });
    result = one(rig, post);
    check(result.result == "failed" && result.reason == "screen", "a failure before the launch starts no gap, and no reason says screen", result.result + "/" + result.reason);
    rig.fake->setReply({ Outcome::Refused, refusalName(Refusal::Unsupported) });
    result = one(rig, post);
    check(result.result == "refused" && result.reason == "unsupported", "a backend refusal comes back as one", result.reason);
    rig.fake->setReply({ Outcome::Launched, "" });
    check(one(rig, post).result == "posted", "and starts no gap either");
}

// The post screen's answer, read after the app has the foreground back: what counts as posted, what
// a cancel looks like, events that come twice, late or not at all, and the gap after each one.
static void returns()
{
    {
        Rig rig(fullConfig());
        rig.fake->setManualTrip(true);
        unsigned request = rig.service->post(sample());
        check(rig.fake->waitForLaunches(1, 3000), "the launch reaches the backend");
        noteForeground(false);
        check(rig.wait(1, 150).empty() && rig.service->active(), "launched and away is no answer yet");
        rig.fake->comeBack();
        check(rig.wait(1, 150).empty(), "an answer in the arguments with no acquire is still no answer");
        rig.now += 30000;
        noteForeground(true);
        auto results = rig.wait(1);
        check(results.size() == 1 && results[0].request == request && results[0].result == "posted" && !results[0].postId.empty(),
            "the acquire with the answer there is posted");
        check(rig.fake->collects() == 1, "the answer is read once", std::to_string(rig.fake->collects()));
        noteForeground(false);
        noteForeground(true);
        check(rig.wait(1, 150).empty() && rig.fake->collects() == 1, "a second trip after the answer delivers nothing more");
        auto gapResult = one(rig, sample());
        check(gapResult.reason == "gap" && gapResult.retryMs == 60000, "the gap counts from the answer, not the launch", std::to_string(gapResult.retryMs));
    }
    {
        // A cancel and almost every failure come back as the same result, so neither is told apart.
        Rig rig(fullConfig());
        rig.fake->setReturn(0xA1109680u, false);
        auto result = one(rig, sample());
        check(result.result == "failed" && result.reason == "screen" && result.outcome == "ended-without-post" && result.hasRawResult
                && result.rawResult == 0xA1109680u && result.postId.empty(),
            "0xA1109680 ends without a post and keeps the raw result", result.result + "/" + result.outcome);
        auto again = one(rig, sample());
        check(again.reason == "gap" && again.retryMs == 60000, "and starts the gap, with no cancel exemption", again.reason);
    }
    for (uint32_t raw : { 0xE1106380u, 0xA111F480u, 0x01100080u }) {
        Rig rig(fullConfig());
        rig.fake->setReturn(raw, true);
        auto result = one(rig, sample());
        check(result.result == "failed" && result.outcome == "ended-without-post" && result.rawResult == raw && result.postId.empty(),
            "a result other than 0 ends without a post, even with a post id", std::to_string(raw));
    }
    {
        Rig rig(fullConfig());
        rig.fake->setReturn(0, false);
        auto result = one(rig, sample());
        check(result.result == "failed" && result.outcome == "ended-without-post" && result.hasRawResult && result.rawResult == 0,
            "0 without a post id ends without a post", result.result);
        check(one(rig, sample()).reason == "gap", "and starts the gap");
    }
    {
        // An earlier post's answer read a second time doesn't confirm a new post.
        Rig rig(fullConfig());
        rig.fake->setReturnPostId("AYMHAAABAAAYUKk9MS0TYA");
        check(one(rig, sample()).result == "posted", "a post id seen first confirms");
        rig.now += 60000;
        auto result = one(rig, sample());
        check(result.result == "failed" && result.outcome == "ended-without-post", "the same post id again doesn't", result.result);
        check(rig.logHas("the last post's id again") && !rig.logHas("AYMHAAAB"), "the log says so without the id");
    }
    {
        // An acquire before the answer is there waits for the next one, and two acquires before the
        // thread looks are one look.
        Rig rig(fullConfig());
        rig.fake->setReturn(0, true);
        check(one(rig, sample()).result == "posted", "an answer sits in the arguments from the last post");
        rig.now += 60000;
        rig.fake->setManualTrip(true);
        rig.fake->setReturn(0xA1109680u, false);
        rig.service->post(sample());
        check(rig.fake->waitForPosts(2, 3000), "the second launch reaches the backend");
        check(rig.wait(1, 150).empty(), "the last post's answer in the arguments isn't read without an acquire");
        rig.fake->comeBack();
        noteForeground(true);
        noteForeground(true);
        auto results = rig.wait(2, 300);
        check(results.size() == 1 && results[0].rawResult == 0xA1109680u, "an acquire with no release before it still reads the answer, once", std::to_string(results.size()));
        check(rig.fake->collects() == 2, "one read per launch", std::to_string(rig.fake->collects()));
    }
    {
        Rig rig(fullConfig());
        rig.fake->setManualTrip(true);
        FakeBackend* fake = rig.fake;
        fake->holdLaunch(true);
        rig.service->post(sample());
        check(fake->waitForLaunches(1, 3000), "a launch call that's still running");
        // The release, the answer and the acquire all come while the launch call runs.
        noteForeground(false);
        fake->comeBack();
        noteForeground(true);
        fake->release();
        auto results = rig.wait(1);
        check(results.size() == 1 && results[0].result == "posted", "events from inside the launch call are kept", results.empty() ? "" : results[0].result);
    }
    {
        Rig rig(fullConfig());
        rig.fake->setManualTrip(true);
        rig.service->post(sample());
        check(rig.fake->waitForLaunches(1, 3000), "launched");
        noteForeground(false);
        noteForeground(true);
        check(rig.wait(1, 200).empty() && rig.fake->collects() == 0, "back with no answer in the arguments waits and reads nothing");
        check(rig.logGets("no answer from the post screen, still waiting"), "and says so");
        rig.fake->comeBack();
        check(rig.wait(1, 150).empty() && rig.fake->collects() == 0, "an acquire that found nothing isn't looked at again");
        noteForeground(false);
        noteForeground(true);
        auto results = rig.wait(1);
        check(results.size() == 1 && results[0].result == "posted" && rig.fake->collects() == 1, "the next acquire with the answer there delivers once");
    }
}

// One post or open out at a time across the process, and a Service that goes while its post is out.
static void processWide()
{
    Rig first(fullConfig());
    Rig second(fullConfig());
    first.fake->setManualTrip(true);
    first.service->post(sample());
    check(first.fake->waitForPosts(1, 3000), "the first service's post is out");
    second.service->post(sample());
    auto results = second.wait(1);
    check(results.size() == 1 && results[0].reason == "busy" && second.fake->posts() == 0, "another service's post is busy", results.empty() ? "" : results[0].reason);
    second.service->open({ });
    results = second.wait(1);
    check(results.size() == 1 && results[0].reason == "busy" && second.fake->opens() == 0, "and so is its open");
    first.fake->comeBack();
    noteForeground(true);
    check(first.wait(1).size() == 1, "the first answers");
    check(one(second, sample()).result == "posted", "then the other service posts");

    auto third = std::make_unique<Rig>(fullConfig());
    third->fake->setManualTrip(true);
    third->service->post(sample());
    check(third->fake->waitForPosts(1, 3000), "a post out when its service goes");
    auto began = std::chrono::steady_clock::now();
    third->service = nullptr;
    auto took = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - began).count();
    check(took < 1000, "the service goes without waiting for the post screen", std::to_string(took) + " ms");
    check(third->logGets("stopped waiting for the post screen"), "and says the answer is dropped");
    second.now += 60000;
    check(one(second, sample()).result == "posted", "and the process takes the next post");
}

static void gap()
{
    Rig rig(fullConfig());
    check(one(rig, sample()).result == "posted", "the first post goes");
    auto result = one(rig, sample());
    check(result.result == "refused" && result.reason == "gap" && result.retryMs == 60000, "a second at once is a gap refusal with the whole wait", std::to_string(result.retryMs));
    rig.now += 59999;
    result = one(rig, sample());
    check(result.reason == "gap" && result.retryMs == 1, "1 ms short of 60 s is still a gap", std::to_string(result.retryMs));
    check(rig.fake->posts() == 1, "a gap refusal never reaches the backend");
    rig.now += 1;
    result = one(rig, sample());
    check(result.result == "posted", "at 60 s it goes", result.reason);
    // The gap counts from when the post ended, not when it was asked for.
    result = one(rig, sample());
    check(result.reason == "gap" && result.retryMs == 60000, "the second post started its own gap", std::to_string(result.retryMs));

    Limits shorter;
    shorter.gapMs = 5000;
    Rig quick(fullConfig(), Revival::Roseverse, shorter);
    check(one(quick, sample()).result == "posted", "a Limits gap: first");
    quick.now += 5000;
    check(one(quick, sample()).result == "posted", "a Limits gap of 5 s is over at 5 s");
}

// A page that posts in a loop gets refusals, but only Limits::maxWaiting of them wait for the
// engine; the rest are answered 0 and never queued or logged.
static void waitingBound()
{
    Post empty;
    empty.text = std::string(300, 'x');
    Rig rig(fullConfig());
    unsigned last = 0;
    size_t dropped = 0;
    for (int i = 0; i < 1000; ++i) {
        unsigned request = rig.service->post(empty);
        if (request)
            last = request;
        else
            ++dropped;
    }
    check(last == 32 && dropped == 968, "a burst of refusals stops queueing at 32", std::to_string(last) + " " + std::to_string(dropped));
    {
        std::lock_guard<std::mutex> hold(rig.logLock);
        check(rig.lines.size() <= 32, "and logs no more than that", std::to_string(rig.lines.size()));
    }
    check(rig.service->takeResults().size() == 32, "the 32 come back");
    check(rig.service->post(empty) == 33, "and calls are taken again once they have");
}

static void oneAtATime()
{
    Rig rig(fullConfig());
    rig.fake->hold(true);
    unsigned first = rig.service->post(sample());
    check(rig.fake->waitForPosts(1, 3000), "the first post reaches the screen");
    check(rig.service->active(), "the service is active while the screen is up");
    unsigned second = rig.service->post(sample());
    auto results = rig.wait(1);
    check(results.size() == 1 && results[0].request == second && results[0].reason == "busy", "a second while one is open is busy", results.empty() ? "" : results[0].reason);
    check(rig.fake->posts() == 1, "the busy post never reaches the backend");
    rig.fake->release();
    results = rig.wait(1);
    check(results.size() == 1 && results[0].request == first && results[0].result == "posted", "the first answers when the screen closes");
    // The thread is leaving or has left; either way the next post goes.
    rig.now += 60000;
    check(one(rig, sample()).result == "posted", "a post after it closes goes");
    check(rig.service->takeResults().empty(), "nothing is left waiting");
}

static void prepared()
{
    Rig rig(fullConfig());
    check(rig.service->revival() == Revival::None, "no revival before prepare()");
    rig.service->prepare();
    for (int i = 0; i < 1000 && rig.service->revival() == Revival::None; ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    check(rig.service->revival() == Revival::Roseverse, "prepare() finds the revival on the thread");
    check(rig.service->name() == "ConnectU Rose", "and the name goes with it");
    check(rig.fake->detections() == 1, "one detection", std::to_string(rig.fake->detections()));
    rig.service->prepare();
    check(rig.fake->detections() == 1, "prepare() asks again for nothing once the revival is known");
    check(one(rig, sample()).result == "posted" && rig.fake->detections() == 1, "a post doesn't look again");

    // A Config that's unusable never loads anything.
    Rig empty(Config { });
    empty.service->prepare();
    std::this_thread::sleep_for(std::chrono::milliseconds(30));
    check(empty.fake == nullptr || empty.fake->detections() == 0, "prepare() with an empty Config stays away from the library");

    // A post asked for while the revival check is still going waits for it.
    Rig racing(fullConfig(), Revival::Juxt);
    racing.service->prepare();
    check(one(racing, sample()).result == "posted" && racing.fake->lastCommunityId() == 4202, "a post straight after prepare() goes to the revival found");
    check(racing.fake->detections() == 1, "and the check ran once", std::to_string(racing.fake->detections()));

    Rig none(fullConfig(), Revival::None);
    none.service->prepare();
    for (int i = 0; i < 1000 && none.service->active(); ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    check(none.service->revival() == Revival::None, "prepare() finding nothing leaves None");
}

static void activity()
{
    Rig rig(fullConfig());
    std::atomic<int> calls { 0 };
    rig.service->setOnActive([&] { ++calls; });
    rig.service->prepare();
    check(calls == 1, "prepare() tells the taker there is work", std::to_string(calls));
    one(rig, sample());
    check(calls == 2, "a post does too", std::to_string(calls));
    one(rig, sample());
    check(calls == 3, "and a refused one, since its answer waits", std::to_string(calls));
    for (int i = 0; i < 1000 && rig.service->revival() == Revival::None; ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    rig.service->prepare();
    check(calls == 3, "prepare() with the revival known does nothing");
    Rig empty(Config { });
    empty.service->setOnActive([&] { ++calls; });
    empty.service->prepare();
    check(calls == 3, "prepare() with an empty Config does nothing");
}

static void revivals()
{
    struct Row { Revival revival; const char* name; uint32_t community; const char* label; };
    const Row rows[] = {
        { Revival::Roseverse, "roseverse", 4101, "ConnectU Rose" },
        { Revival::Juxt, "juxt", 4202, "ConnectU Juxt" },
        { Revival::Protaverse, "protaverse", 4303, "ConnectU Prota" },
    };
    for (auto& row : rows) {
        Rig rig(fullConfig(), row.revival);
        auto result = one(rig, sample());
        check(result.result == "posted", (std::string("post on ") + row.name).c_str());
        check(rig.fake->lastCommunityId() == row.community, (std::string("community for ") + row.name).c_str());
        check(std::string(revivalName(rig.service->revival())) == row.name && rig.service->name() == row.label, (std::string("name for ") + row.name).c_str());
    }
    check(std::string(revivalName(Revival::None)).empty(), "None has no name");
}

static void nullBackendChecks()
{
    Service service(fullConfig(), { }, nullBackend);
    service.post(sample());
    std::vector<Result> results;
    for (int i = 0; i < 1000 && results.empty(); ++i) {
        results = service.takeResults();
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    check(results.size() == 1 && results[0].result == "refused" && results[0].reason == "revival", "the null backend finds no revival", results.empty() ? "" : results[0].reason);
    Service withNone(fullConfig(), { }, [] { return std::unique_ptr<Backend>(); });
    withNone.post(sample());
    results.clear();
    for (int i = 0; i < 1000 && results.empty(); ++i) {
        results = withNone.takeResults();
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    check(results.size() == 1 && results[0].reason == "revival", "a factory that gives nothing falls back to the null backend");
}

static void environment()
{
    unsetenv("WEBKIT_COMMUNITY_TITLE_ID");
    unsetenv("WEBKIT_COMMUNITY_ACCESS_KEY");
    unsetenv("WEBKIT_COMMUNITY_ID_ROSEVERSE");
    unsetenv("WEBKIT_COMMUNITY_ID_JUXT");
    unsetenv("WEBKIT_COMMUNITY_ID_PROTAVERSE");
    unsetenv("WEBKIT_COMMUNITY_NAME_ROSEVERSE");
    Config none = configFromEnv();
    check(!none.titleId && !none.accessKey && !none.roseverse.communityId && !none.juxt.communityId && !none.protaverse.communityId && !none.usable(),
        "no environment gives an empty Config, no defaults");

    setenv("WEBKIT_COMMUNITY_TITLE_ID", "0005000010F7AB01", 1);
    setenv("WEBKIT_COMMUNITY_ACCESS_KEY", "1a2b3c4d", 1);
    setenv("WEBKIT_COMMUNITY_ID_ROSEVERSE", "77", 1);
    setenv("WEBKIT_COMMUNITY_NAME_ROSEVERSE", "Rose room", 1);
    Config config = configFromEnv();
    check(config.titleId == 0x0005000010F7AB01ULL && config.accessKey == 0x1a2b3c4du, "title id and key read as hex");
    check(config.roseverse.communityId == 77 && config.roseverse.name == "Rose room" && !config.juxt.communityId, "a community as decimal, only the one set");
    check(config.usable(), "that is usable");

    setenv("WEBKIT_COMMUNITY_ID_JUXT", "-5", 1);
    setenv("WEBKIT_COMMUNITY_ID_PROTAVERSE", "99999999999", 1);
    setenv("WEBKIT_COMMUNITY_ACCESS_KEY", "zz", 1);
    config = configFromEnv(config);
    check(!config.juxt.communityId && !config.protaverse.communityId, "a negative or too big id counts as not set");
    check(config.accessKey == 0x1a2b3c4du, "a key that doesn't parse leaves what the base had");

    Config base = fullConfig();
    unsetenv("WEBKIT_COMMUNITY_TITLE_ID");
    unsetenv("WEBKIT_COMMUNITY_ACCESS_KEY");
    unsetenv("WEBKIT_COMMUNITY_ID_JUXT");
    unsetenv("WEBKIT_COMMUNITY_ID_PROTAVERSE");
    setenv("WEBKIT_COMMUNITY_ID_ROSEVERSE", "5", 1);
    config = configFromEnv(base);
    check(config.roseverse.communityId == 5 && config.juxt.communityId == 4202 && config.titleId == base.titleId, "the environment overrides the app's value field by field");
    setenv("WEBKIT_COMMUNITY_ID_ROSEVERSE", "0x10", 1);
    config = configFromEnv(base);
    check(config.roseverse.communityId == 4101, "hex in a decimal field doesn't parse");
    unsetenv("WEBKIT_COMMUNITY_ID_ROSEVERSE");
    unsetenv("WEBKIT_COMMUNITY_NAME_ROSEVERSE");

    setenv("WEBKIT_COMMUNITY_BACKEND", "fake", 1);
    setenv("WEBKIT_COMMUNITY_FAKE_RESULT", "cancelled", 1);
    auto fake = systemBackend();
    check(std::string(fake->name()) == "fake" && fake->post(1, 2, 3, Post { }).outcome == Outcome::Launched && fake->returnWaiting()
            && fake->collect().result == 0xA1109680u,
        "WEBKIT_COMMUNITY_BACKEND=fake makes the trip and comes back with its result");
    setenv("WEBKIT_COMMUNITY_FAKE_RESULT", "failed", 1);
    check(systemBackend()->post(1, 2, 3, Post { }).outcome == Outcome::Failed, "WEBKIT_COMMUNITY_FAKE_RESULT=failed fails the launch");
    setenv("WEBKIT_COMMUNITY_BACKEND", "null", 1);
    check(std::string(systemBackend()->name()) == "null", "WEBKIT_COMMUNITY_BACKEND=null");
    unsetenv("WEBKIT_COMMUNITY_BACKEND");
    unsetenv("WEBKIT_COMMUNITY_FAKE_RESULT");
    check(std::string(systemBackend()->name()) == "null", "on the Mac the system backend is the null one");
}

static void logs()
{
    Rig rig(fullConfig());
    Post post = sample();
    post.text = "secret words here";
    post.topic = "secret topic";
    post.searchKey = "secret-key-77";
    one(rig, post);
    one(rig, post);
    post.text = std::string(300, 'z');
    one(rig, post);
    rig.service->prepare();
    check(rig.logHas("community: backend fake"), "the log names the backend");
    check(rig.logHas("community: fake backend: nothing here reaches a Miiverse"), "and says a fake one reaches nothing");
    check(rig.logHas("community: post posted revival=roseverse len=17"), "a post line has the result, the revival and the length");
    check(rig.logHas("community: refused gap"), "a refusal line");
    check(rig.logHas("community: refused text"), "the text refusal line");
    bool leaked = false;
    std::vector<std::string> lines;
    {
        std::lock_guard<std::mutex> hold(rig.logLock);
        lines = rig.lines;
    }
    for (auto& line : lines) {
        for (const char* secret : { "secret", "4101", "4202", "4303", "1234ABCD", "1234abcd", "AAAA0001", "ConnectU", "zzzz" }) {
            if (line.find(secret) != std::string::npos) {
                leaked = true;
                printf("  leaked %s in: %s\n", secret, line.c_str());
            }
        }
    }
    check(!leaked, "no log line carries the text, topic, key, an id or a name");
}

// A library that can't set the spoiler flag refuses a spoiler and posts nothing.
static void spoiler()
{
    Rig rig(fullConfig());
    rig.fake->setSpoilerFlag(false);
    Post post = sample();
    post.spoiler = true;
    auto result = one(rig, post);
    check(result.result == "refused" && result.reason == "spoiler", "a spoiler the library can't mark is refused", result.result + " " + result.reason);
    check(rig.fake->posts() == 0, "and nothing reaches the post screen");
    check(rig.logHas("post refused (spoiler)"), "the log says so");
    check(one(rig, sample()).result == "posted", "a spoiler refusal starts no gap, a plain post goes at once");
    rig.now += 60000;
    rig.fake->setSpoilerFlag(true);
    result = one(rig, post);
    check(result.result == "posted" && rig.fake->lastPost().spoiler, "with the flag it goes, marked", result.reason);
}

// A backend's setup runs again until it succeeds, then never again.
static void setupRetry()
{
    Setup setup;
    unsigned runs = 0;
    bool online = false;
    auto attempt = [&] { ++runs; return online; };
    check(!setup.ensure(attempt) && runs == 1, "a failed first setup is a failure");
    check(!setup.ensure(attempt) && runs == 2, "the next post tries it again");
    online = true;
    check(setup.ensure(attempt) && runs == 3, "and it succeeds once the console is back");
    check(setup.ensure(attempt) && runs == 3 && setup.tries() == 3, "a setup that succeeded doesn't run again");
}

// A JPEG's start, an APP0 segment and a frame header for width x height. sof is the frame marker.
static std::vector<uint8_t> jpeg(unsigned width, unsigned height, uint8_t sof = 0xc0)
{
    std::vector<uint8_t> out = { 0xff, 0xd8, 0xff, 0xe0, 0x00, 0x10, 'J', 'F', 'I', 'F', 0, 1, 1, 0, 0, 1, 0, 1, 0, 0 };
    std::vector<uint8_t> frame = { 0xff, sof, 0x00, 0x11, 8, static_cast<uint8_t>(height >> 8), static_cast<uint8_t>(height),
        static_cast<uint8_t>(width >> 8), static_cast<uint8_t>(width), 3, 1, 0x22, 0, 2, 0x11, 1, 3, 0x11, 1 };
    out.insert(out.end(), frame.begin(), frame.end());
    out.push_back(0xff);
    out.push_back(0xd9);
    return out;
}

// The same header padded out to `size` bytes, so a byte budget can be hit exactly.
static std::vector<uint8_t> sized(unsigned width, unsigned height, size_t size)
{
    auto out = jpeg(width, height);
    out.resize(size, 0);
    return out;
}

static std::string hexOf(const std::vector<uint8_t>& bytes)
{
    static const char digits[] = "0123456789abcdef";
    std::string out;
    for (uint8_t b : bytes) {
        out += digits[b >> 4];
        out += digits[b & 15];
    }
    return out;
}

static const uint32_t kAllUnproven = fieldBit(Field::AppData) | fieldBit(Field::ExternalUrl) | fieldBit(Field::ExternalImage)
    | fieldBit(Field::ExternalBinary) | fieldBit(Field::PostId);

// The field table, the JPEG reader, the extras' text and every refusal checkExtras makes.
static void extrasRules()
{
    check(fieldList(0).empty() && fieldList(fieldBit(Field::AppData) | fieldBit(Field::PostId)) == "appData,postId", "fieldList is in table order");
    check(findField("externalImage") && findField("externalImage")->cap == 524288 && !findField("image"), "findField knows the names and only those");
    check(fieldSpec(Field::CommunityId).proven && !fieldSpec(Field::AppData).proven && !fieldSpec(Field::PostId).proven, "only communityId is proven");
    check(fieldSpec(Field::AppData).cap == 1024 && fieldSpec(Field::ExternalUrl).cap == 255 && fieldSpec(Field::PostId).cap == 22, "the caps");
    check(!fieldSpec(Field::ExternalBinary).post && !fieldSpec(Field::ExternalBinary).open && !fieldSpec(Field::PostId).post, "no raw binary anywhere and no post id on a post");
    check(fieldSpec(Field::PostId).open && fieldSpec(Field::CommunityId).open && !fieldSpec(Field::AppData).open && !fieldSpec(Field::ExternalImage).open, "open takes communityId and postId only");

    unsigned w = 0, h = 0;
    auto shot = jpeg(800, 450);
    check(jpegSize(shot.data(), shot.size(), w, h) && w == 800 && h == 450, "a baseline JPEG's size");
    auto progressive = jpeg(640, 480, 0xc2);
    check(jpegSize(progressive.data(), progressive.size(), w, h) && w == 640 && h == 480, "a progressive JPEG's size");
    std::vector<uint8_t> png = { 0x89, 'P', 'N', 'G', 0, 0, 0, 0 };
    check(!jpegSize(png.data(), png.size(), w, h), "not a JPEG");
    auto cut = shot;
    cut.resize(24);
    check(!jpegSize(cut.data(), cut.size(), w, h), "a JPEG cut before its frame header");

    Extras extras;
    std::string field;
    check(parseExtras("", extras, field) && !extras.given, "empty text is no extras");
    check(parseExtras("communityId=43\nappData=00ff\nunproven=appData,postId", extras, field) && extras.communityId == 43 && extras.appData == std::vector<uint8_t>({ 0, 255 })
            && extras.given == (fieldBit(Field::CommunityId) | fieldBit(Field::AppData)) && extras.unproven == (fieldBit(Field::AppData) | fieldBit(Field::PostId)),
        "the text parses into extras");
    check(parseExtras("externalUrl=https://a.b/c=d\npostId=AB-c", extras, field) && extras.externalUrl == "https://a.b/c=d" && extras.postId == "AB-c", "a value may hold =");
    check(!parseExtras("image=00", extras, field) && field == "image", "an unknown name names itself");
    check(!parseExtras("appData=0", extras, field) && field == "appData", "odd hex");
    check(!parseExtras("appData=zz", extras, field) && field == "appData", "not hex");
    check(!parseExtras("communityId=0", extras, field) && field == "communityId", "community 0");
    check(!parseExtras("communityId=4294967296", extras, field) && field == "communityId", "community past 32 bits");
    check(!parseExtras("communityId=1\ncommunityId=2", extras, field) && field == "communityId", "a field given twice");
    check(!parseExtras("unproven=appData,image", extras, field) && field == "image", "an unknown unproven name");
    check(!parseExtras("appData", extras, field) && field == "appData", "a line with no =");
    check(parseExtras("externalImage=" + hexOf(shot) + "\nunproven=externalImage", extras, field) && extras.externalImage == shot
            && checkExtras(extras, Call::Post, field) == Refusal::None,
        "a JPEG goes through the text as hex and passes the checks");

    auto refusal = [&](const Extras& e, Call call, Refusal want, const char* wantField, const char* name) {
        std::string got;
        Refusal r = checkExtras(e, call, got);
        check(r == want && got == wantField, name, std::string(refusalName(r)) + " " + got);
    };
    auto given = [](Field f, uint32_t unproven = kAllUnproven) {
        Extras e;
        e.given = fieldBit(f);
        e.unproven = unproven;
        return e;
    };
    Extras e = given(Field::CommunityId, 0);
    e.communityId = 43;
    refusal(e, Call::Post, Refusal::None, "", "communityId needs no flag on a post");
    refusal(e, Call::Open, Refusal::None, "", "nor on an open");
    e.communityId = 0;
    refusal(e, Call::Post, Refusal::Field, "communityId", "communityId 0");
    e.communityId = 0xFFFFFFFEu;
    refusal(e, Call::Post, Refusal::None, "", "the highest community id");
    e.communityId = 0xFFFFFFFFu;
    refusal(e, Call::Post, Refusal::Field, "communityId", "community id 0xFFFFFFFF, which the library rejects");
    Extras top, over;
    check(!parseExtras("communityId=4294967295", over, field) && field == "communityId" && parseExtras("communityId=4294967294", top, field) && top.communityId == 0xFFFFFFFEu, "parsing stops at 0xFFFFFFFE");

    e = given(Field::AppData, 0);
    e.appData.assign(4, 1);
    refusal(e, Call::Post, Refusal::Unproven, "appData", "appData without its flag");
    e.unproven = kAllUnproven;
    refusal(e, Call::Post, Refusal::None, "", "appData with it");
    refusal(e, Call::Open, Refusal::Field, "appData", "appData on an open");
    e.appData.assign(1025, 1);
    refusal(e, Call::Post, Refusal::Field, "appData", "1025 bytes of appData");
    e.appData.clear();
    refusal(e, Call::Post, Refusal::Field, "appData", "empty appData");

    // The five fields the post screen takes beyond the first set: wire grammar and value limits.
    auto repeated = [](const std::string& unit, size_t count) {
        std::string out;
        for (size_t i = 0; i < count; ++i)
            out += unit;
        return out;
    };
    auto parses = [&](const std::string& text, const char* name) {
        Extras x;
        std::string f;
        check(parseExtras(text, x, f) && f.empty(), name);
        return x;
    };
    auto parseFails = [&](const std::string& text, const char* wantField, const char* name) {
        Extras x;
        std::string f;
        check(!parseExtras(text, x, f) && f == wantField, name, f);
    };
    const uint32_t newOnes = fieldBit(Field::Thumbnail) | fieldBit(Field::BodyMemo) | fieldBit(Field::Stamps) | fieldBit(Field::Feeling) | fieldBit(Field::SearchKeys);
    check(kFieldCount == 11 && fieldList(newOnes) == "thumbnail,bodyMemo,stamps,feeling,searchKeys", "the five fields are in the table in order");
    {
        Extras x = parses("thumbnail=ffd8ff\nunproven=thumbnail", "a thumbnail parses");
        check(x.thumbnail == std::vector<uint8_t>({ 0xff, 0xd8, 0xff }) && x.has(Field::Thumbnail), "thumbnail bytes are stored");
        refusal(x, Call::Post, Refusal::Field, "thumbnail", "a thumbnail alone is refused as a field");
        refusal(x, Call::Open, Refusal::Field, "thumbnail", "a thumbnail on an open");
        x.given |= fieldBit(Field::ExternalImage);
        x.unproven |= fieldBit(Field::ExternalImage);
        x.externalImage = jpeg(800, 450);
        refusal(x, Call::Post, Refusal::Field, "thumbnail", "a thumbnail that isn't a frame is refused");
        x.thumbnail = jpeg(171, 96);
        refusal(x, Call::Post, Refusal::None, "", "a thumbnail pair with its flags");
        x.unproven = fieldBit(Field::ExternalImage);
        refusal(x, Call::Post, Refusal::Unproven, "thumbnail", "a thumbnail without its flag");
        parseFails("thumbnail=" + repeated("00", kThumbnailCap + 1), "thumbnail", "a thumbnail past 131072 bytes");
        parses("thumbnail=" + repeated("00", kThumbnailCap), "a thumbnail of 131072 bytes");
        parseFails("thumbnail=ff\nthumbnail=ff", "thumbnail", "a thumbnail given twice");
        x = parses("thumbnail=\nunproven=thumbnail", "an empty thumbnail parses");
        refusal(x, Call::Post, Refusal::Field, "thumbnail", "and is refused as a field");
    }
    {
        Extras x = parses("bodyMemo=" + repeated("0a", 153600) + "\nunproven=bodyMemo", "a memo of 153600 bytes parses");
        check(x.bodyMemo.size() == 153600, "memo bytes are stored");
        refusal(x, Call::Post, Refusal::None, "", "a memo with its flag");
        refusal(x, Call::Open, Refusal::Field, "bodyMemo", "a memo on an open");
        parseFails("bodyMemo=" + repeated("0a", 153599), "bodyMemo", "a memo one byte short");
        parseFails("bodyMemo=" + repeated("0a", 153601), "bodyMemo", "a memo one byte long");
        parseFails("bodyMemo=zz", "bodyMemo", "a memo that isn't hex");
        std::string got;
        check(checkExtras(x, Call::Post, got, "", "hi") == Refusal::Field && got == "bodyMemo", "a memo with nonempty text is a field refusal", got);
        check(checkExtras(x, Call::Post, got, "", "") == Refusal::None, "a memo with empty text is fine", got);
        check(checkExtras(x, Call::Post, got, "k", "") == Refusal::None, "a scalar searchKey does not conflict with a memo", got);
        Extras bare = parses("bodyMemo=" + repeated("0a", 153600), "a memo without its flag parses");
        check(checkExtras(bare, Call::Post, got, "", "hi") == Refusal::Field && got == "bodyMemo", "the text conflict is refused before the proof gate", got);
        check(checkExtras(bare, Call::Post, got, "", "") == Refusal::Unproven && got == "bodyMemo", "an unflagged memo is unproven", got);
        std::vector<uint8_t> tga;
        check(buildMemoTga(x.bodyMemo.data(), x.bodyMemo.size(), tga) && tga.size() == 153618, "the stored memo wraps into the library's TGA");
    }
    {
        for (unsigned v = 0; v <= 5; ++v) {
            Extras x = parses("feeling=" + std::to_string(v) + "\nunproven=feeling", "feeling parses");
            check(x.feeling == v && x.has(Field::Feeling), "feeling value is stored");
            refusal(x, Call::Post, Refusal::None, "", "a feeling with its flag");
        }
        parseFails("feeling=6", "feeling", "feeling 6");
        parseFails("feeling=-1", "feeling", "feeling -1");
        parseFails("feeling=1.5", "feeling", "feeling 1.5");
        parseFails("feeling=", "feeling", "an empty feeling");
        Extras x = parses("feeling=0", "an explicit zero feeling parses");
        check(x.has(Field::Feeling) && x.feeling == 0, "an explicit zero is given");
        refusal(x, Call::Post, Refusal::Unproven, "feeling", "and still needs its flag");
    }
    {
        // "é" is c3a9 and U+1F600 is f09f9880.
        Extras x = parses("searchKeys=61,c3a9,f09f9880\nunproven=searchKeys", "keys parse");
        check(x.searchKeys == std::vector<std::string>({ "a", "\xc3\xa9", "\xf0\x9f\x98\x80" }), "keys are stored as UTF-8");
        refusal(x, Call::Post, Refusal::None, "", "three keys with their flag");
        refusal(x, Call::Open, Refusal::Field, "searchKeys", "keys on an open");
        x = parses("searchKeys=61,62,63,64,65\nunproven=searchKeys", "five keys parse");
        check(x.searchKeys.size() == 5 && x.searchKeys[4] == "e", "slot four is stored");
        parseFails("searchKeys=61,62,63,64,65,66", "searchKeys", "six keys");
        x = parses("searchKeys=61,,62\nunproven=searchKeys", "an empty key in the text parses");
        refusal(x, Call::Post, Refusal::Field, "searchKeys", "and is refused as a field");
        parseFails("searchKeys=zz", "searchKeys", "a key that isn't hex");
        parseFails("searchKeys=" + repeated("e282ac", 51), "searchKeys", "a key past the bytes 50 units take");
        x = parses("searchKeys=\nunproven=searchKeys", "an empty searchKeys value parses");
        refusal(x, Call::Post, Refusal::Field, "searchKeys", "and is refused as a field");
        x = parses("searchKeys=" + repeated("f09f9880", 25) + "\nunproven=searchKeys", "25 supplementary characters parse");
        refusal(x, Call::Post, Refusal::None, "", "25 supplementary characters are 50 units");
        x = parses("searchKeys=" + repeated("f09f9880", 26) + "\nunproven=searchKeys", "26 supplementary characters parse");
        refusal(x, Call::Post, Refusal::Field, "searchKeys", "26 are 52 units");
        x = parses("searchKeys=6100\nunproven=searchKeys", "a key with a NUL parses");
        refusal(x, Call::Post, Refusal::Field, "searchKeys", "and is refused as a field");
        x = parses("searchKeys=c0af\nunproven=searchKeys", "a key that isn't UTF-8 parses");
        refusal(x, Call::Post, Refusal::Field, "searchKeys", "and is refused as a field");
        x = parses("searchKeys=61\nunproven=searchKeys", "one key parses");
        std::string got;
        check(checkExtras(x, Call::Post, got, "k") == Refusal::Field && got == "searchKeys", "plural keys with a nonempty scalar searchKey are a field refusal", got);
        check(checkExtras(x, Call::Post, got, "") == Refusal::None, "plural keys with an empty scalar are fine", got);
        x = parses("searchKeys=61", "keys without their flag parse");
        check(checkExtras(x, Call::Post, got, "k") == Refusal::Field && got == "searchKeys", "the scalar conflict is refused before the proof gate", got);
    }
    {
        auto record = [&](unsigned side) { return std::to_string(side) + ":" + repeated("80", side * side * 4); };
        Extras x = parses("stamps=" + record(100) + "," + record(200) + "\nunproven=stamps", "a small and a large stamp parse");
        check(x.stamps.size() == 2 && x.stamps[0].side == 100 && x.stamps[0].rgba.size() == 40000 && x.stamps[1].side == 200 && x.stamps[1].rgba.size() == 160000
                && x.stamps[0].rgba[0] == 0x80, "stamps are stored with their side");
        refusal(x, Call::Post, Refusal::None, "", "stamps with their flag");
        refusal(x, Call::Open, Refusal::Field, "stamps", "stamps on an open");
        x = parses("stamps=" + record(200) + "," + record(100) + "," + record(100) + "\nunproven=stamps", "stamps at 240000 bytes parse");
        refusal(x, Call::Post, Refusal::None, "", "240000 raw bytes pass");
        parseFails("stamps=" + record(200) + "," + record(200), "stamps", "320000 raw bytes are past the budget");
        parseFails("stamps=" + record(200) + "," + record(100) + "," + record(100) + "," + record(100), "stamps", "a stamp that crosses 262144 bytes");
        parseFails("stamps=150:" + repeated("00", 150 * 150 * 4), "stamps", "a side that is neither 100 nor 200");
        parseFails("stamps=100:" + repeated("00", 39999), "stamps", "a stamp one byte short");
        parseFails("stamps=100:" + repeated("00", 40001), "stamps", "a stamp one byte long");
        parseFails("stamps=" + repeated("100:00,", 101), "stamps", "101 records");
        parseFails("stamps=" + repeated("1" + std::string(500, '0'), 1) + ":00", "stamps", "a side that isn't a number");
        parseFails("stamps=" + repeated("00", 600000), "stamps", "text past the budget is refused before any decode");
        parseFails("stamps=100", "stamps", "a record with no colon");
        parseFails("stamps=", "stamps", "an empty stamps value");
        Extras many;
        many.given = fieldBit(Field::Stamps);
        many.unproven = fieldBit(Field::Stamps);
        for (int i = 0; i < 101; ++i)
            many.stamps.push_back({ 100, std::vector<uint8_t>(40000, 1) });
        refusal(many, Call::Post, Refusal::Field, "stamps", "101 stamps given directly");
        many.stamps.clear();
        refusal(many, Call::Post, Refusal::Field, "stamps", "no stamps given directly");
        many.stamps.push_back({ 100, std::vector<uint8_t>(40001, 1) });
        refusal(many, Call::Post, Refusal::Field, "stamps", "a stamp of the wrong size given directly");
    }

    e = given(Field::ExternalBinary);
    e.externalBinary.assign(4, 2);
    e.unproven = kAllUnproven;
    refusal(e, Call::Post, Refusal::Field, "externalBinary", "externalBinary on a post, flag or not");
    refusal(e, Call::Open, Refusal::Field, "externalBinary", "externalBinary on an open");

    e = given(Field::ExternalImage);
    e.externalImage = jpeg(800, 450);
    refusal(e, Call::Post, Refusal::None, "", "an 800x450 JPEG");
    e.externalImage = jpeg(400, 240);
    refusal(e, Call::Post, Refusal::None, "", "a 400x240 JPEG");
    e.externalImage = jpeg(320, 240);
    refusal(e, Call::Post, Refusal::None, "", "a 320x240 JPEG");
    e.externalImage = jpeg(640, 480);
    refusal(e, Call::Post, Refusal::Field, "externalImage", "a 640x480 JPEG, no pair");
    e.externalImage = png;
    refusal(e, Call::Post, Refusal::Field, "externalImage", "a PNG signature with no header");
    e.externalImage = sized(800, 450, 524288);
    refusal(e, Call::Post, Refusal::None, "", "a JPEG of 524288 bytes");
    e.externalImage = sized(800, 450, 524289);
    refusal(e, Call::Post, Refusal::Field, "externalImage", "a JPEG of 524289 bytes");
    e.unproven = 0;
    e.externalImage = jpeg(800, 450);
    refusal(e, Call::Post, Refusal::Unproven, "externalImage", "an image without its flag");

    e = given(Field::ExternalUrl);
    e.externalUrl = std::string(255, 'u');
    refusal(e, Call::Post, Refusal::None, "", "a 255 byte URL");
    e.externalUrl = std::string(256, 'u');
    refusal(e, Call::Post, Refusal::Field, "externalUrl", "a 256 byte URL");
    e.externalUrl = "a b";
    refusal(e, Call::Post, Refusal::Field, "externalUrl", "a URL with a space");
    e.externalUrl = "caf\xc3\xa9";
    refusal(e, Call::Post, Refusal::Field, "externalUrl", "a URL past ASCII");

    e = given(Field::PostId);
    e.postId = "AYMHAAACAAADVHkzBGw3hw";
    refusal(e, Call::Open, Refusal::None, "", "a post id on an open");
    e.unproven = kAllUnproven;
    refusal(e, Call::Post, Refusal::Field, "postId", "a post id on a new post, flag or not");
    e.postId = std::string(22, 'a');
    refusal(e, Call::Open, Refusal::None, "", "a 22 character post id");
    e.postId = std::string(23, 'a');
    refusal(e, Call::Open, Refusal::Field, "postId", "a 23 character post id");
    e.postId = "AYMHAAACAAADVHkzBGw3hw";
    e.postId = "a/b";
    refusal(e, Call::Open, Refusal::Field, "postId", "a post id with a slash");
    e.postId = "ok";
    e.unproven = 0;
    refusal(e, Call::Open, Refusal::Unproven, "postId", "a post id without its flag");

    Extras bad;
    bad.badField = "image";
    refusal(bad, Call::Post, Refusal::Field, "image", "a name the text had that isn't a field");
    check(std::string(refusalName(Refusal::Field)) == "field" && std::string(refusalName(Refusal::Unproven)) == "unproven"
            && std::string(refusalName(Refusal::Unsupported)) == "unsupported", "the new refusals' names");
}

// How the olv backend knows the post screen's answer is there and reads its post id.
static void olvReturns()
{
    const char name[] = "olv_miiverse_anchor";
    uint8_t data[4] = { 1, 2, 3, 4 };
    check(sizeof(name) == 20, "the anchor's name is 20 bytes with its 0");
    check(olvReturnEnvelope(name, 20, data, 4), "the anchor with data is the answer");
    check(olvReturnEnvelope(name, 19, data, 4), "and with the 0 left out of its length");
    check(!olvReturnEnvelope(name, 20, nullptr, 0) && !olvReturnEnvelope(name, 20, data, 0), "the anchor with no data isn't");
    check(!olvReturnEnvelope("olv_miiverse_to_main_anchor", 28, data, 4), "the jump's anchor isn't");
    check(!olvReturnEnvelope("olv_miiverse_ancho", 18, data, 4) && !olvReturnEnvelope(nullptr, 20, data, 4), "a short or missing name isn't");
    check(!olvReturnEnvelope("olv_miiverse_anchorX", 20, data, 4), "a name with a byte where the 0 goes isn't");

    check(olvPostId("AYMHAAABAAAYUKk9MS0TYA") == "AYMHAAABAAAYUKk9MS0TYA", "a post id reads back");
    check(olvPostId(nullptr).empty() && olvPostId("").empty(), "none, or an empty one, is no post id");
    char zeroed[0x40] = { };
    check(olvPostId(zeroed).empty(), "a zeroed object has no post id");
    char full[0x40];
    memset(full, 'A', sizeof(full));
    check(olvPostId(full).empty(), "one with no 0 inside 32 bytes isn't read past them");
    full[31] = 0;
    check(olvPostId(full).size() == 31, "31 bytes and the 0 fit");
    check(olvPostId("has space").empty() && olvPostId("bad\x01").empty() && olvPostId("caf\xc3\xa9").empty(), "only printable ASCII counts");

    check(!strcmp(olvReturnName(0xA1109680u), "cancel or failure") && !strcmp(olvReturnName(0xE1106380u), "browser detour, or nothing came back")
            && !strcmp(olvReturnName(0xA111F480u), "the answer didn't decode") && !strcmp(olvReturnName(0), "success") && !strcmp(olvReturnName(5), "unknown"),
        "the log names the known results");

    Returned returned;
    check(!confirmsPost(returned, ""), "nothing read confirms nothing");
    returned.read = true;
    check(!confirmsPost(returned, ""), "0 alone confirms nothing");
    returned.postId = "AYMH";
    check(confirmsPost(returned, "") && !confirmsPost(returned, "AYMH"), "0 with a new post id confirms, the last one's id doesn't");
    returned.result = 0x01100080u;
    check(!confirmsPost(returned, ""), "only exactly 0 confirms, not every success code");
}

// The encoder, the quality rule and every refusal chipToJpeg makes.
static void chip(const char* out)
{
    auto rgba = TestPng::chipRgba();
    auto png = TestPng::write(800, 450, rgba);
    unsigned w = 0, h = 0;
    check(isPng(png.data(), png.size()) && pngSize(png.data(), png.size(), w, h) && w == 800 && h == 450, "the fixture is an 800x450 PNG", std::to_string(png.size()) + " bytes");

    auto start = std::chrono::steady_clock::now();
    Chip converted = chipToJpeg(png.data(), png.size(), TestPng::decode);
    auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
    auto info = TestPng::readJpeg(converted.jpeg);
    check(converted.status == ChipStatus::Converted && converted.quality == kChipQualityFirst, "the chip converts at the first quality",
        std::string(chipStatusNote(converted.status)) + " q=" + std::to_string(converted.quality) + " " + std::to_string(converted.jpeg.size()) + " bytes in "
            + std::to_string(ms) + " ms");
    check(info.soi && info.eoi && info.sof == 0xc0 && info.precision == 8 && info.scan, "SOI, a baseline 8-bit frame, a scan and EOI");
    check(info.width == 800 && info.height == 450 && info.components == 3, "800x450 with 3 components");
    check(info.sampling[0] == 0x22 && info.sampling[1] == 0x11 && info.sampling[2] == 0x11, "4:2:0: Y 2x2, Cb and Cr 1x1");
    check(info.quantTables == 2 && info.huffmanTables == 4, "two quantization tables and four Huffman tables");
    check(converted.jpeg.size() <= kChipTarget && converted.jpeg.size() <= fieldSpec(Field::ExternalImage).cap, "under the target and the field's cap");
    w = h = 0;
    check(jpegSize(converted.jpeg.data(), converted.jpeg.size(), w, h) && w == 800 && h == 450, "the engine's own JPEG check takes it");
    check(imageOk(converted.jpeg, fieldSpec(Field::ExternalImage).cap) && imageOk(png, fieldSpec(Field::ExternalImage).cap), "imageOk takes the JPEG and the PNG");
    check(chipToJpeg(png.data(), png.size(), TestPng::decode).jpeg == converted.jpeg, "the same PNG gives the same bytes");

    Pixels pixels;
    check(TestPng::decode(png.data(), png.size(), pixels), "the test decoder reads the fixture");
    std::vector<uint8_t> low, high;
    encodeJpeg(pixels, 25, low);
    encodeJpeg(pixels, 95, high);
    check(low.size() < converted.jpeg.size() && converted.jpeg.size() < high.size(), "a lower quality is smaller",
        std::to_string(low.size()) + " " + std::to_string(converted.jpeg.size()) + " " + std::to_string(high.size()));

    Chip stepped = chipToJpeg(png.data(), png.size(), TestPng::decode, converted.jpeg.size() - 1);
    check(stepped.status == ChipStatus::Converted && stepped.quality == kChipQualityFirst - kChipQualityStep && stepped.jpeg.size() < converted.jpeg.size(),
        "a target just under q85's size steps down to q75", std::to_string(stepped.quality));
    Chip over = chipToJpeg(png.data(), png.size(), TestPng::decode, 2048);
    check(over.status == ChipStatus::OverCap && over.jpeg.empty() && std::string(chipStatusNote(over.status)) == "over 200 KiB at the lowest quality",
        "over the target at q25 is refused", chipStatusNote(over.status));

    auto small = TestPng::write(400, 240, TestPng::chipRgba(400, 240));
    check(chipToJpeg(small.data(), small.size(), TestPng::decode).status == ChipStatus::WrongSize, "a 400x240 PNG is the wrong size");
    check(!imageOk(small, fieldSpec(Field::ExternalImage).cap), "and imageOk refuses it");
    auto corrupt = png;
    for (size_t i = 60; i < corrupt.size() - 20; i += 7)
        corrupt[i] ^= 0x5a;
    check(chipToJpeg(corrupt.data(), corrupt.size(), TestPng::decode).status == ChipStatus::BadPng, "a corrupt PNG with a good header can't be read");
    check(imageOk(corrupt, fieldSpec(Field::ExternalImage).cap), "though its header passes the first check");
    std::vector<uint8_t> big = png;
    big.resize(kPngCap + 1, 0);
    check(!imageOk(big, fieldSpec(Field::ExternalImage).cap), "a PNG past 2 MiB is refused");
    check(chipToJpeg(png.data(), png.size(), nullptr).status == ChipStatus::NoDecoder, "no decoder, no conversion");
    check(systemPngDecoder() == nullptr, "the Mac has no system decoder");

    Pixels odd;
    odd.width = 17;
    odd.height = 9;
    odd.argb.assign(17 * 9, 0xff336699u);
    std::vector<uint8_t> oddJpeg;
    auto oddInfo = (encodeJpeg(odd, 85, oddJpeg), TestPng::readJpeg(oddJpeg));
    check(oddInfo.width == 17 && oddInfo.height == 9 && oddInfo.eoi, "a size that isn't a multiple of 16 encodes");
    Pixels empty;
    check(!encodeJpeg(empty, 85, oddJpeg) && oddJpeg.empty(), "no pixels, no JPEG");

    if (out) {
        std::ofstream(std::string(out) + "/chip.png", std::ios::binary).write(reinterpret_cast<const char*>(png.data()), static_cast<std::streamsize>(png.size()));
        std::ofstream(std::string(out) + "/chip.jpg", std::ios::binary).write(reinterpret_cast<const char*>(converted.jpeg.data()), static_cast<std::streamsize>(converted.jpeg.size()));
    }
}

// A PNG externalImage through the service: converted on its thread before the fake sees it, and
// refused as "field" when it can't be.
static void chipService()
{
    auto png = TestPng::write(800, 450, TestPng::chipRgba());
    auto withImage = [](const std::vector<uint8_t>& image) {
        Post post = sample();
        post.extras.given = fieldBit(Field::ExternalImage);
        post.extras.unproven = fieldBit(Field::ExternalImage);
        post.extras.externalImage = image;
        return post;
    };
    {
        Rig rig(fullConfig(), Revival::Protaverse);
        rig.service->setPngDecoder(TestPng::decode);
        auto result = one(rig, withImage(png));
        auto sent = rig.fake->lastExtras().externalImage;
        auto info = TestPng::readJpeg(sent);
        check(result.result == "posted" && result.passed == fieldBit(Field::ExternalImage), "a PNG chip posts and the answer lists externalImage", result.result);
        check(info.sof == 0xc0 && info.width == 800 && info.height == 450 && sent.size() <= kChipTarget, "the fake was handed the baseline JPEG", std::to_string(sent.size()));
        check(rig.logHas("post: image converted png -> jpeg " + std::to_string(sent.size()) + " bytes q=85 in "), "the log has the size, quality and time");
    }
    {
        Rig rig(fullConfig(), Revival::Protaverse);
        rig.service->setPngDecoder(TestPng::decode);
        auto jpegChip = chipToJpeg(png.data(), png.size(), TestPng::decode).jpeg;
        auto result = one(rig, withImage(jpegChip));
        check(result.result == "posted" && rig.fake->lastExtras().externalImage == jpegChip && !rig.logHas("image converted"), "a JPEG goes as it is");
    }
    {
        Rig rig(fullConfig(), Revival::Protaverse);
        rig.service->setPngDecoder(TestPng::decode);
        auto corrupt = png;
        for (size_t i = 60; i < corrupt.size() - 20; i += 7)
            corrupt[i] ^= 0x5a;
        auto result = one(rig, withImage(corrupt));
        check(result.result == "refused" && result.reason == "field" && result.field == "externalImage" && !result.passed && rig.fake->posts() == 0,
            "a PNG that can't be read is refused as field before the screen", result.reason);
        check(rig.logHas("post: image not converted, not a PNG it can read"), "the log says why");
        check(one(rig, sample()).result == "posted", "and it starts no gap");
    }
    {
        Rig rig(fullConfig(), Revival::Protaverse);
        rig.service->setPngDecoder(nullptr);
        auto result = one(rig, withImage(png));
        check(result.result == "refused" && result.field == "externalImage" && rig.logHas("no PNG decoder"), "with no decoder a PNG is refused");
    }
    {
        Rig rig(fullConfig(), Revival::Protaverse);
        rig.service->setPngDecoder(TestPng::decode);
        auto result = one(rig, withImage(TestPng::write(320, 240, TestPng::chipRgba(320, 240))));
        check(result.result == "refused" && result.reason == "field" && result.field == "externalImage" && rig.logHas("refused field externalImage"),
            "a PNG of the wrong size is refused when it's taken");
    }
}

// Extras through the service and the fake: the page's community, open, the gap, busy, and a library
// that refuses a field.
// The thumbnail pairs checkExtras takes, with the byte-boundary vectors, and what the service does with
// them: pairs reach the backend, a PNG main takes the 171x96 one, and nothing falls back to one image.
static void thumbnailPairs()
{
    auto pair = [](const std::vector<uint8_t>& main, const std::vector<uint8_t>& thumb) {
        Extras e;
        e.given = fieldBit(Field::ExternalImage) | fieldBit(Field::Thumbnail);
        e.unproven = e.given;
        e.externalImage = main;
        e.thumbnail = thumb;
        return e;
    };
    auto verdict = [&](const Extras& e, Refusal want, const char* wantField, const char* name) {
        std::string got;
        Refusal r = checkExtras(e, Call::Post, got);
        check(r == want && got == wantField, name, std::string(refusalName(r)) + " " + got);
    };
    verdict(pair(jpeg(800, 450), jpeg(171, 96)), Refusal::None, "", "800x450 takes 171x96");
    verdict(pair(jpeg(400, 240), jpeg(171, 103)), Refusal::None, "", "400x240 takes 171x103");
    verdict(pair(jpeg(320, 240), jpeg(171, 128)), Refusal::None, "", "320x240 takes 171x128");
    verdict(pair(jpeg(800, 450), jpeg(171, 103)), Refusal::Field, "thumbnail", "800x450 refuses 171x103");
    verdict(pair(jpeg(400, 240), jpeg(171, 96)), Refusal::Field, "thumbnail", "400x240 refuses 171x96");
    verdict(pair(jpeg(320, 240), jpeg(171, 103)), Refusal::Field, "thumbnail", "320x240 refuses 171x103");
    verdict(pair(jpeg(800, 450), jpeg(172, 96)), Refusal::Field, "thumbnail", "a thumbnail one pixel wide is refused");
    verdict(pair(jpeg(800, 450), { 0xff, 0xd8 }), Refusal::Field, "thumbnail", "a truncated thumbnail header");
    verdict(pair(jpeg(800, 450), { 0x00, 0x01, 0x02 }), Refusal::Field, "thumbnail", "a thumbnail that isn't a JPEG");
    verdict(pair(jpeg(640, 480), jpeg(171, 96)), Refusal::Field, "externalImage", "a main with no pair is named as the main");
    verdict(pair(sized(800, 450, 393216), sized(171, 96, 131072)), Refusal::None, "", "393216 + 131072 passes");
    verdict(pair(sized(800, 450, 393217), sized(171, 96, 131072)), Refusal::Field, "thumbnail", "main one byte up fails the combined budget");
    verdict(pair(sized(800, 450, 393216), sized(171, 96, 131073)), Refusal::Field, "thumbnail", "thumbnail one byte up fails");
    verdict(pair(sized(800, 450, 524288), jpeg(171, 96)), Refusal::Field, "thumbnail", "a full-size main leaves no room");
    verdict(pair(sized(800, 450, 524288 - jpeg(171, 96).size()), jpeg(171, 96)), Refusal::None, "", "main and thumbnail exactly 524288");
    {
        Extras e = pair(jpeg(800, 450), {});
        verdict(e, Refusal::Field, "thumbnail", "an empty thumbnail is refused");
        e = pair(jpeg(800, 450), jpeg(171, 96));
        e.given = fieldBit(Field::Thumbnail);
        verdict(e, Refusal::Field, "thumbnail", "a thumbnail without externalImage is refused");
        e.externalImage.clear();
        e.unproven = 0;
        verdict(e, Refusal::Field, "thumbnail", "and the refusal comes before the proof check");
    }
    {
        // A PNG main only has the 171x96 check before it is converted.
        auto png = TestPng::write(800, 450, TestPng::chipRgba());
        verdict(pair(png, jpeg(171, 96)), Refusal::None, "", "a PNG main takes 171x96");
        verdict(pair(png, jpeg(171, 103)), Refusal::Field, "thumbnail", "a PNG main refuses 171x103");
        verdict(pair(png, sized(171, 96, 131073)), Refusal::Field, "thumbnail", "a PNG main refuses a thumbnail over 131072");
        check(thumbnailPairOk(sized(800, 450, 393216), sized(171, 96, 131072)), "the pair check after a conversion passes at the budget");
        check(!thumbnailPairOk(sized(800, 450, 393217), sized(171, 96, 131072)), "and fails one byte over");
    }

    auto png = TestPng::write(800, 450, TestPng::chipRgba());
    auto withPair = [](const std::vector<uint8_t>& main, const std::vector<uint8_t>& thumb) {
        Post post = sample();
        post.extras.given = fieldBit(Field::ExternalImage) | fieldBit(Field::Thumbnail);
        post.extras.unproven = post.extras.given;
        post.extras.externalImage = main;
        post.extras.thumbnail = thumb;
        return post;
    };
    {
        Rig rig(fullConfig(), Revival::Protaverse);
        auto result = one(rig, withPair(jpeg(400, 240), jpeg(171, 103)));
        check(result.result == "posted" && result.passed == (fieldBit(Field::ExternalImage) | fieldBit(Field::Thumbnail)), "thumbnail pairs reach backend", result.result);
        check(rig.fake->lastExtras().thumbnail == jpeg(171, 103) && rig.fake->lastExtras().externalImage == jpeg(400, 240), "both pictures arrive as given");
    }
    {
        Rig rig(fullConfig(), Revival::Protaverse);
        rig.service->setPngDecoder(TestPng::decode);
        auto result = one(rig, withPair(png, jpeg(171, 96)));
        auto info = TestPng::readJpeg(rig.fake->lastExtras().externalImage);
        check(result.result == "posted" && info.width == 800 && rig.fake->lastExtras().thumbnail == jpeg(171, 96), "a PNG main converts and keeps its thumbnail", result.result);
    }
    {
        Rig rig(fullConfig(), Revival::Protaverse);
        auto result = one(rig, withPair(jpeg(400, 240), jpeg(171, 96)));
        check(result.result == "refused" && result.reason == "field" && result.field == "thumbnail" && rig.fake->posts() == 0, "a mismatched pair never reaches the backend", result.field);
        Post alone = sample();
        alone.extras.given = fieldBit(Field::Thumbnail);
        alone.extras.unproven = alone.extras.given;
        alone.extras.thumbnail = jpeg(171, 96);
        result = one(rig, alone);
        check(result.result == "refused" && result.field == "thumbnail" && rig.fake->posts() == 0, "thumbnail requires main", result.field);
    }
}

static void extrasService()
{
    {
        Rig rig(fullConfig(), Revival::Protaverse);
        Post post = sample();
        post.extras.given = fieldBit(Field::CommunityId);
        post.extras.communityId = 43;
        auto result = one(rig, post);
        check(result.result == "posted" && rig.fake->lastCommunityId() == 43, "the page's communityId wins over the Config's", std::to_string(rig.fake->lastCommunityId()));
        check(result.passed == fieldBit(Field::CommunityId), "and the answer lists it as passed");
        check(rig.logHas("extras=communityId") && !rig.logHas("43"), "the log names the extra, never the id");
    }
    {
        Rig rig(fullConfig(), Revival::Protaverse);
        Post post = sample();
        post.extras.given = fieldBit(Field::AppData);
        post.extras.appData.assign(8, 1);
        auto result = one(rig, post);
        check(result.result == "refused" && result.reason == "unproven" && result.field == "appData" && rig.fake->posts() == 0, "the service refuses an unflagged extra", result.reason + " " + result.field);
        check(rig.logHas("refused unproven appData"), "and logs it by name");
        post.extras.unproven = kAllUnproven;
        result = one(rig, post);
        check(result.result == "posted" && rig.fake->lastExtras().appData.size() == 8, "flagged, it goes", result.reason);
    }
    {
        Rig rig(fullConfig(), Revival::Protaverse);
        rig.fake->setUnsupported(fieldBit(Field::ExternalUrl));
        Post post = sample();
        post.extras.given = fieldBit(Field::ExternalUrl);
        post.extras.unproven = kAllUnproven;
        post.extras.externalUrl = "https://a.b";
        auto result = one(rig, post);
        check(result.result == "refused" && result.reason == "unsupported" && result.field == "externalUrl" && result.unsupported == fieldBit(Field::ExternalUrl),
            "a field the library can't set is refused, not dropped", result.reason);
        check(rig.fake->posts() == 0, "and nothing reaches the post screen");
        check(one(rig, sample()).result == "posted", "it starts no gap");
    }
    {
        Rig rig(fullConfig(), Revival::Protaverse);
        rig.service->open({ });
        auto results = rig.wait(1);
        check(!results.empty() && results[0].result == "opened" && rig.fake->opens() == 1 && rig.fake->lastCommunityId() == 4303, "open goes to the Config's community", results.empty() ? "" : results[0].result);
        check(rig.logHas("open opened revival=protaverse"), "the log says open opened");
        check(one(rig, sample()).result == "posted", "an open starts no gap for a post");
        Extras extras;
        extras.given = fieldBit(Field::CommunityId);
        extras.communityId = 43;
        rig.service->open(extras);
        results = rig.wait(1);
        check(!results.empty() && results[0].result == "opened" && rig.fake->lastCommunityId() == 43, "open on the page's community, right after a post");
        extras.given = fieldBit(Field::AppData);
        extras.appData.assign(2, 0);
        extras.unproven = kAllUnproven;
        rig.service->open(extras);
        results = rig.wait(1);
        check(!results.empty() && results[0].reason == "field" && results[0].field == "appData" && rig.fake->opens() == 2, "open refuses appData", results.empty() ? "" : results[0].reason);
        extras = { };
        extras.given = fieldBit(Field::PostId);
        extras.postId = "AYMH";
        rig.service->open(extras);
        results = rig.wait(1);
        check(!results.empty() && results[0].reason == "unproven" && results[0].field == "postId", "open refuses an unflagged post id");
    }
    {
        Rig rig(fullConfig(), Revival::Protaverse);
        rig.fake->hold(true);
        rig.service->post(sample());
        rig.fake->waitForPosts(1, 3000);
        rig.service->open({ });
        auto busy = rig.wait(1);
        check(!busy.empty() && busy[0].result == "refused" && busy[0].reason == "busy", "open while a post is open is busy");
        rig.fake->release();
        rig.wait(1);
    }
    {
        Rig rig(fullConfig(), Revival::None);
        rig.service->open({ });
        auto results = rig.wait(1);
        check(!results.empty() && results[0].reason == "revival" && rig.fake->opens() == 0, "open with no revival is refused");
    }
}

// Which nn_olv path the olv backend takes and the line it logs for it.
static void olvSources()
{
    check(olvSource(true, true) == OlvSource::LaunchImport, "linked and listed is the launch import");
    check(olvSource(true, false) == OlvSource::ImportNotListed, "linked but not listed is acquired late");
    check(olvSource(false, true) == OlvSource::Late && olvSource(false, false) == OlvSource::Late, "not linked is late, listed or not");
    check(std::string(olvSourceLine(OlvSource::LaunchImport)) == "nn_olv: from the launch import", "the launch import's line");
    check(std::string(olvSourceLine(OlvSource::Late)) == "nn_olv: loaded late, the revival patch may not cover it", "the late line");
    std::string notListed = olvSourceLine(OlvSource::ImportNotListed);
    check(notListed.find("doesn't list") != std::string::npos && notListed.find("late") != std::string::npos, "the not-listed line says both", notListed);
}

// A stand-in for nn_olv.rpl's post setters with the library's rules: the body maximum starts at 100
// and takes 0 to 255, a body over it, an empty body, a topic or key over 50 units are rejected, never
// cut. Success is 0x01100080.
namespace olvfake {

constexpr uint32_t kOk = 0x01100080u;
constexpr uint32_t kRange = 0xC1106480u;
constexpr uint32_t kSize = 0xC1106580u;

struct Param {
    uint32_t bodyMax { 0 };
    std::u16string body, topic, searchKey;
    uint32_t flags { 0 };
    std::vector<std::string> calls;
    // Each stamp as it arrived: where the TGA was, its length and its first pixel byte.
    std::vector<const uint8_t*> stampAt;
    std::vector<uint32_t> stampSize;
    std::vector<uint8_t> stampFirst;
    // How many stamps answer a success before one fails when failStampAt is set.
    unsigned failStampAt { 0 };
    // The search keys by slot, the feeling and URL, and the pointers the byte setters keep.
    std::u16string keys[5];
    bool feelingSet { false };
    uint32_t feeling { 0 };
    std::string url;
    const uint8_t* appData { nullptr };
    uint32_t appDataSize { 0 };
    const uint8_t* image { nullptr };
    uint32_t imageSize { 0 };
    const uint8_t* thumbnail { nullptr };
    uint32_t thumbnailSize { 0 };
    const uint8_t* memo { nullptr };
    uint32_t memoSize { 0 };
    // What the kept pointers held when the launch read them.
    std::vector<uint8_t> appDataAtLaunch, imageAtLaunch, thumbnailAtLaunch, memoAtLaunch;
    unsigned launches { 0 };
};
OlvStep failAt { OlvStep::None };
uint32_t failCode { kRange };
uint32_t okCode { kOk };

std::u16string units(const uint16_t* text)
{
    std::u16string out;
    while (*text)
        out.push_back(static_cast<char16_t>(*text++));
    return out;
}

Param& at(void* param) { return *static_cast<Param*>(param); }

uint32_t answer(void* param, OlvStep step, uint32_t code)
{
    at(param).calls.push_back(olvStepName(step));
    if (failAt == step)
        return failCode;
    return code;
}

uint32_t setWork(void* p, uint8_t*, uint32_t size) { return answer(p, OlvStep::Work, size == 0x100000 ? okCode : kSize); }
uint32_t setCommunity(void* p, uint32_t) { return answer(p, OlvStep::CommunityId, okCode); }
uint32_t setBodyMax(void* p, uint32_t max)
{
    if (max > 255)
        return answer(p, OlvStep::BodyMax, kRange);
    at(p).bodyMax = max;
    return answer(p, OlvStep::BodyMax, okCode);
}
uint32_t setBody(void* p, const uint16_t* text)
{
    std::u16string got = units(text);
    size_t max = at(p).bodyMax ? at(p).bodyMax : 100;
    if (got.empty() || got.size() > max)
        return answer(p, OlvStep::Body, kSize);
    at(p).body = got;
    return answer(p, OlvStep::Body, okCode);
}
uint32_t setTopic(void* p, const uint16_t* text)
{
    std::u16string got = units(text);
    if (got.size() > 50)
        return answer(p, OlvStep::Topic, kSize);
    at(p).topic = got;
    return answer(p, OlvStep::Topic, 0);
}
uint32_t setSearchKey(void* p, const uint16_t* text, uint8_t slot)
{
    std::u16string got = units(text);
    if (slot > 4)
        return answer(p, OlvStep::SearchKey, kRange);
    if (got.size() > 50)
        return answer(p, OlvStep::SearchKey, kSize);
    at(p).searchKey = got;
    return answer(p, OlvStep::SearchKey, okCode);
}
uint32_t setFlags(void* p, uint32_t flags)
{
    at(p).flags = flags;
    return answer(p, OlvStep::Flags, okCode);
}

// The constructor clears what an earlier post set, as the library's does; failStampAt stays.
void construct(void* p)
{
    Param fresh;
    fresh.failStampAt = at(p).failStampAt;
    at(p) = fresh;
    at(p).calls.push_back("construct");
}
uint32_t setSearchKeySlot(void* p, const uint16_t* text, uint8_t slot)
{
    if (slot < 5)
        at(p).keys[slot] = units(text);
    return setSearchKey(p, text, slot);
}
uint32_t setFeeling(void* p, uint32_t feeling)
{
    at(p).feelingSet = true;
    at(p).feeling = feeling;
    return answer(p, OlvStep::Feeling, okCode);
}
uint32_t setUrl(void* p, const char* url)
{
    at(p).url = url;
    return answer(p, OlvStep::ExternalUrl, okCode);
}
uint32_t setAppData(void* p, const uint8_t* bytes, uint32_t size)
{
    at(p).appData = bytes;
    at(p).appDataSize = size;
    return answer(p, OlvStep::AppData, okCode);
}
// The one-image setter leaves a thumbnail an earlier pair set, like the library's.
uint32_t setImage(void* p, const uint8_t* bytes, uint32_t size)
{
    at(p).image = bytes;
    at(p).imageSize = size;
    return answer(p, OlvStep::Image, okCode);
}
uint32_t setImagePair(void* p, const uint8_t* bytes, uint32_t size, const uint8_t* thumb, uint32_t thumbSize)
{
    if (!bytes != !thumb)
        return answer(p, OlvStep::Image, 0xC1106600u);
    at(p).image = bytes;
    at(p).imageSize = size;
    at(p).thumbnail = thumb;
    at(p).thumbnailSize = thumbSize;
    return answer(p, OlvStep::Image, okCode);
}
uint32_t setMemo(void* p, const uint8_t* bytes, uint32_t size)
{
    at(p).memo = bytes;
    at(p).memoSize = size;
    return answer(p, OlvStep::Memo, okCode);
}
int32_t upload(const void* constParam)
{
    Param& param = at(const_cast<void*>(constParam));
    param.calls.push_back("UploadPostDataByPostApp");
    ++param.launches;
    auto read = [](const uint8_t* bytes, uint32_t size) { return bytes ? std::vector<uint8_t>(bytes, bytes + size) : std::vector<uint8_t>(); };
    param.appDataAtLaunch = read(param.appData, param.appDataSize);
    param.imageAtLaunch = read(param.image, param.imageSize);
    param.thumbnailAtLaunch = read(param.thumbnail, param.thumbnailSize);
    param.memoAtLaunch = read(param.memo, param.memoSize);
    return static_cast<int32_t>(okCode);
}

uint32_t addStamp(void* p, const uint8_t* tga, uint32_t size)
{
    Param& param = at(p);
    param.stampAt.push_back(tga);
    param.stampSize.push_back(size);
    param.stampFirst.push_back(size > 18 ? tga[18] : 0);
    if (param.failStampAt && param.stampAt.size() == param.failStampAt)
        return kSize;
    return answer(p, OlvStep::Stamp, okCode);
}

OlvSetters all()
{
    OlvSetters setters;
    setters.addStamp = addStamp;
    setters.setWork = setWork;
    setters.setCommunity = setCommunity;
    setters.setBodyMax = setBodyMax;
    setters.setBody = setBody;
    setters.setTopic = setTopic;
    setters.setSearchKey = setSearchKey;
    setters.setFlags = setFlags;
    return setters;
}

// Every export, with the launch.
OlvSetters every()
{
    OlvSetters setters = all();
    setters.construct = construct;
    setters.setSearchKey = setSearchKeySlot;
    setters.setFeeling = setFeeling;
    setters.setUrl = setUrl;
    setters.setAppData = setAppData;
    setters.setImage = setImage;
    setters.setImagePair = setImagePair;
    setters.setMemo = setMemo;
    setters.upload = upload;
    return setters;
}

std::vector<uint16_t> text(size_t count, uint16_t unit)
{
    std::vector<uint16_t> out(count, unit);
    out.push_back(0);
    return out;
}

} // namespace olvfake

static void olvSetters()
{
    using namespace olvfake;
    uint8_t work[1];
    auto body = text(150, 'b'), topic = text(50, 't'), key = text(50, 'k'), empty = text(0, 0);
    auto fields = [&] {
        OlvPostFields f;
        f.work = work;
        f.workBytes = 0x100000;
        f.communityId = 7;
        f.bodyMax = 200;
        f.body = &body;
        f.topic = &topic;
        f.searchKey = &key;
        return f;
    };
    {
        Param param;
        OlvFill fill = fillOlvPost(&param, all(), fields());
        check(fill.failed == OlvStep::None, "a 150 unit text, 50 unit topic and key fill", olvStepName(fill.failed));
        check(param.body == std::u16string(150, u'b') && param.topic == std::u16string(50, u't') && param.searchKey == std::u16string(50, u'k'),
            "the text, topic and key arrive intact");
        std::string order;
        for (auto& call : param.calls)
            order += (order.empty() ? "" : ",") + call;
        check(order == "SetWork,SetCommunityId,SetBodyTextMaxLength,SetBodyText,SetTopicTag,SetSearchKey", "the maximum goes in before the text", order);
    }
    {
        Param param;
        auto f = fields();
        f.body = &empty;
        f.topic = &empty;
        f.searchKey = &empty;
        OlvFill fill = fillOlvPost(&param, all(), f);
        check(fill.failed == OlvStep::None && param.calls.size() == 2, "an empty text, topic and key call no setter");
    }
    {
        Param param;
        auto longTopic = text(51, 't');
        auto f = fields();
        f.topic = &longTopic;
        OlvFill fill = fillOlvPost(&param, all(), f);
        check(fill.failed == OlvStep::Topic && fill.code == kSize && !fill.missing, "a 51 unit topic the library rejects stops the fill");
        check(olvStepRefusal(fill.failed) == Refusal::Topic && param.calls.back() == "SetTopicTag", "as a topic refusal, with nothing after it");
    }
    {
        Param param;
        auto f = fields();
        f.bodyMax = 256;
        OlvFill fill = fillOlvPost(&param, all(), f);
        check(fill.failed == OlvStep::BodyMax && fill.code == kRange && param.body.empty(), "a maximum past 255 stops the fill before the text");
    }
    {
        // Each setter that answers a failure stops the fill there, and the page reads its field.
        const struct { OlvStep step; Refusal refusal; } steps[] = {
            { OlvStep::Work, Refusal::Unsupported }, { OlvStep::CommunityId, Refusal::Community },
            { OlvStep::BodyMax, Refusal::Text }, { OlvStep::Body, Refusal::Text }, { OlvStep::Topic, Refusal::Topic },
            { OlvStep::SearchKey, Refusal::SearchKey }, { OlvStep::Flags, Refusal::Spoiler },
        };
        bool everyStep = true;
        for (auto& one : steps) {
            Param param;
            failAt = one.step;
            auto f = fields();
            f.spoiler = true;
            OlvFill fill = fillOlvPost(&param, all(), f);
            everyStep &= fill.failed == one.step && fill.code == failCode && olvStepRefusal(fill.failed) == one.refusal
                && param.calls.back() == olvStepName(one.step);
        }
        failAt = OlvStep::None;
        check(everyStep, "every failing setter stops the fill at itself with its field's refusal");
    }
    {
        // Plain 0 is a success too.
        Param param;
        okCode = 0;
        OlvFill fill = fillOlvPost(&param, all(), fields());
        okCode = kOk;
        check(fill.failed == OlvStep::None, "a setter that answers 0 succeeded");
    }
    {
        OlvSetters setters = all();
        setters.setBodyMax = nullptr;
        Param param;
        OlvFill fill = fillOlvPost(&param, setters, fields());
        check(fill.failed == OlvStep::BodyMax && fill.missing && param.body.empty(), "a 150 unit text without SetBodyTextMaxLength isn't sent");
        auto shortBody = text(100, 'b');
        auto f = fields();
        f.body = &shortBody;
        Param shortParam;
        fill = fillOlvPost(&shortParam, setters, f);
        check(fill.failed == OlvStep::None && shortParam.body.size() == 100, "a 100 unit text goes without it");
        setters = all();
        setters.setFlags = nullptr;
        f = fields();
        f.spoiler = true;
        Param spoilerParam;
        fill = fillOlvPost(&spoilerParam, setters, f);
        check(fill.failed == OlvStep::Flags && fill.missing && olvStepRefusal(fill.failed) == Refusal::Spoiler, "a spoiler without SetFlags is refused");
        setters = all();
        setters.setTopic = nullptr;
        Param topicParam;
        fill = fillOlvPost(&topicParam, setters, fields());
        check(fill.failed == OlvStep::Topic && fill.missing, "a topic without SetTopicTag isn't dropped");
    }

    // Stamps arrive one at a time, after SetWork, each in the same scratch.
    {
        std::vector<Extras::Stamp> stamps;
        stamps.push_back({ 100, std::vector<uint8_t>(40000, 0x11) });
        stamps.push_back({ 200, std::vector<uint8_t>(160000, 0x22) });
        stamps.push_back({ 100, std::vector<uint8_t>(40000, 0x33) });
        Param param;
        auto f = fields();
        f.stamps = &stamps;
        OlvFill fill = fillOlvPost(&param, all(), f);
        check(fill.failed == OlvStep::None && param.stampSize.size() == 3, "three stamps all reach AddStampData");
        check(param.stampSize[0] == 40018 && param.stampSize[1] == 160018 && param.stampSize[2] == 40018, "each stamp is its own canonical TGA");
        check(param.stampFirst[0] == 0x11 && param.stampFirst[1] == 0x22 && param.stampFirst[2] == 0x33, "the stamps arrive in order with their pixels");
        check(param.stampAt[0] == param.stampAt[1] && param.stampAt[1] == param.stampAt[2], "one scratch buffer carries every stamp");
        check(param.calls.front() == "SetWork" && param.calls[param.calls.size() - 4] == "SetSearchKey" && param.calls.back() == "AddStampData", "work precedes every stamp");
    }
    {
        std::vector<Extras::Stamp> stamps(100, Extras::Stamp { 100, std::vector<uint8_t>(40000, 0x44) });
        Param param;
        auto f = fields();
        f.stamps = &stamps;
        check(fillOlvPost(&param, all(), f).failed == OlvStep::None && param.stampSize.size() == 100, "100 stamps are added");
        stamps.push_back(stamps[0]);
        Param more;
        OlvFill fill = fillOlvPost(&more, all(), f);
        check(fill.failed == OlvStep::Stamp && more.stampSize.empty(), "101 stamps add none");
    }
    {
        std::vector<Extras::Stamp> stamps(5, Extras::Stamp { 100, std::vector<uint8_t>(40000, 0x55) });
        Param param;
        param.failStampAt = 3;
        auto f = fields();
        f.stamps = &stamps;
        OlvFill fill = fillOlvPost(&param, all(), f);
        check(fill.failed == OlvStep::Stamp && fill.code == kSize && !fill.missing && param.stampSize.size() == 3, "a failed addition stops the rest");
        check(olvStepRefusal(OlvStep::Stamp) == Refusal::Unsupported, "a stamp failure reads as unsupported");
        OlvSetters setters = all();
        setters.addStamp = nullptr;
        Param none;
        fill = fillOlvPost(&none, setters, f);
        check(fill.failed == OlvStep::Stamp && fill.missing, "stamps without AddStampData are not dropped");
        stamps[0].rgba.pop_back();
        Param bad;
        fill = fillOlvPost(&bad, all(), f);
        check(fill.failed == OlvStep::Stamp && bad.stampSize.empty(), "a stamp that won't wrap stops before any addition");
        failAt = OlvStep::Work;
        Param first;
        fill = fillOlvPost(&first, all(), f);
        failAt = OlvStep::None;
        check(fill.failed == OlvStep::Work && first.stampSize.empty(), "no stamp is added when SetWork failed");
    }
}

// The whole sequence the backend runs: constructor, every setter, then the launch, with each extra.
static void olvSequence()
{
    using namespace olvfake;
    uint8_t work[1];
    uint8_t stampScratch[kStampTgaMax];
    auto body = text(20, 'b'), topic = text(5, 't'), key = text(4, 'k'), empty = text(0, 0);
    std::vector<std::vector<uint16_t>> keys;
    for (uint16_t i = 0; i < 5; ++i)
        keys.push_back(text(i + 1, static_cast<uint16_t>('0' + i)));
    std::vector<uint8_t> appData = { 1, 2, 3, 4, 5 };
    std::vector<uint8_t> picture = jpeg(400, 240), thumb = jpeg(171, 103);
    ScreenshotAttachments pair, single;
    check(buildScreenshotAttachments(picture.data(), picture.size(), thumb.data(), thumb.size(), pair) == AttachmentStatus::Ok
            && buildScreenshotAttachments(picture.data(), picture.size(), nullptr, 0, single) == AttachmentStatus::Ok,
        "the sequence's pictures check");
    std::vector<uint8_t> memoTga;
    check(buildMemoTga(std::vector<uint8_t>(kMemoWidth * kMemoHeight * 4, 0x66).data(), kMemoWidth * kMemoHeight * 4, memoTga), "the sequence's memo wraps");
    std::vector<Extras::Stamp> stamps;
    stamps.push_back({ 100, std::vector<uint8_t>(40000, 0x11) });
    stamps.push_back({ 200, std::vector<uint8_t>(160000, 0x22) });
    auto fields = [&] {
        OlvPostFields f;
        f.work = work;
        f.workBytes = 0x100000;
        f.communityId = 7;
        f.bodyMax = 200;
        f.body = &body;
        f.topic = &topic;
        f.searchKey = &empty;
        f.searchKeys = &keys;
        f.spoiler = true;
        f.feelingGiven = true;
        f.feeling = 3;
        f.url = "https://example.com/a";
        f.appData = appData.data();
        f.appDataBytes = static_cast<uint32_t>(appData.size());
        f.image = &pair;
        f.memo = memoTga.data();
        f.memoBytes = static_cast<uint32_t>(memoTga.size());
        f.stamps = &stamps;
        f.stampScratch = stampScratch;
        return f;
    };
    auto order = [](const Param& param) {
        std::string out;
        for (auto& call : param.calls)
            out += (out.empty() ? "" : ",") + call;
        return out;
    };

    {
        // The timing lines: a begin before each call and an end after it with its code.
        Param param;
        std::vector<std::string> steps;
        OlvPostFields f = fields();
        f.trace = [&](const char* step, bool begin, uint32_t code) {
            steps.push_back(std::string(begin ? "+" : "-") + step + (begin ? "" : "=" + std::to_string(code)));
        };
        launchOlvPost(&param, every(), f);
        std::string upload = "-UploadPostDataByPostApp=" + std::to_string(kOk);
        check(steps.size() == 2 * param.calls.size() && steps.front() == "+Construct" && steps[1] == "-Construct=0" && steps[2] == "+SetWork"
                && steps[steps.size() - 2] == "+UploadPostDataByPostApp" && steps.back() == upload,
            "every call is traced, the constructor first and the switch request last with its answer", std::to_string(steps.size()));
    }
    {
        Param param;
        OlvLaunch launch = launchOlvPost(&param, every(), fields());
        check(launch.fill.failed == OlvStep::None && launch.launched && launch.code == kOk && param.launches == 1, "every extra fills and launches once");
        check(order(param) == "construct,SetWork,SetCommunityId,SetBodyTextMaxLength,SetBodyText,SetTopicTag,SetSearchKey,SetSearchKey,SetSearchKey,"
                              "SetSearchKey,SetSearchKey,SetFlags,SetFeeling,SetExternalUrl,SetAppData,SetExternalImageData,SetBodyMemo,AddStampData,"
                              "AddStampData,UploadPostDataByPostApp",
            "the setters run in the post's order", order(param));
        bool slots = true;
        for (unsigned i = 0; i < 5; ++i)
            slots &= param.keys[i] == std::u16string(i + 1, static_cast<char16_t>(u'0' + i));
        check(slots, "the search keys go into slots 0 to 4 in order");
        check(param.feelingSet && param.feeling == 3 && param.url == "https://example.com/a" && param.flags == 1, "the feeling, URL and spoiler arrive");
        check(param.appData == appData.data() && param.image == picture.data() && param.thumbnail == thumb.data() && param.memo == memoTga.data(),
            "the byte setters get the caller's buffers, not copies");
        check(param.appDataAtLaunch == appData && param.imageAtLaunch == picture && param.thumbnailAtLaunch == thumb && param.memoAtLaunch == memoTga,
            "the kept pointers still hold their bytes at the launch");
        check(param.stampAt.size() == 2 && param.stampAt[0] == stampScratch && param.stampAt[1] == stampScratch && param.stampSize[1] == kStampTgaMax,
            "the stamps go through the given scratch, the largest filling it");
    }
    {
        // A thumbnail picks the pair setter; without one the one-image setter.
        Param param;
        auto f = fields();
        f.image = &single;
        launchOlvPost(&param, every(), f);
        check(param.image == picture.data() && !param.thumbnail && param.launches == 1, "a picture alone goes through the one-image setter");
        // A pair on the same memory first: the constructor clears its thumbnail, which the one-image
        // setter would leave.
        Param reused;
        launchOlvPost(&reused, every(), fields());
        launchOlvPost(&reused, every(), f);
        check(!reused.thumbnail && reused.thumbnailAtLaunch.empty() && reused.launches == 1, "every post constructs its parameter afresh");
    }
    {
        // An explicit feeling 0 is set; none given sets nothing.
        Param zero;
        auto f = fields();
        f.feeling = 0;
        launchOlvPost(&zero, every(), f);
        check(zero.feelingSet && zero.feeling == 0, "an explicit feeling 0 is set");
        Param none;
        f.feelingGiven = false;
        launchOlvPost(&none, every(), f);
        check(!none.feelingSet && order(none).find("SetFeeling") == std::string::npos, "no feeling calls no SetFeeling");
    }
    {
        // 0, 0x01100080 and any answer with bit 31 clear are successes; bit 31 set is a failure.
        const uint32_t successes[] = { 0, kOk, 0x7FFFFFFFu, 0x00000001u };
        bool all = true;
        for (uint32_t code : successes) {
            Param param;
            okCode = code;
            OlvLaunch launch = launchOlvPost(&param, every(), fields());
            all &= launch.launched && param.launches == 1;
        }
        okCode = kOk;
        check(all, "0, 0x01100080 and other answers with bit 31 clear all launch");
    }
    {
        // Each setter that answers a failure stops the sequence at itself: no later setter, no launch.
        const struct { OlvStep step; uint32_t fields; } steps[] = {
            { OlvStep::Work, 0 }, { OlvStep::CommunityId, 0 }, { OlvStep::BodyMax, 0 }, { OlvStep::Body, 0 }, { OlvStep::Topic, 0 },
            { OlvStep::SearchKey, fieldBit(Field::SearchKeys) }, { OlvStep::Flags, 0 }, { OlvStep::Feeling, fieldBit(Field::Feeling) },
            { OlvStep::ExternalUrl, fieldBit(Field::ExternalUrl) }, { OlvStep::AppData, fieldBit(Field::AppData) },
            { OlvStep::Image, fieldBit(Field::ExternalImage) | fieldBit(Field::Thumbnail) }, { OlvStep::Memo, fieldBit(Field::BodyMemo) },
            { OlvStep::Stamp, fieldBit(Field::Stamps) },
        };
        const uint32_t failing[] = { 0x80000000u, 0xC1106580u, 0xFFFFFFFFu };
        std::string wrong;
        for (uint32_t code : failing) {
            failCode = code;
            for (auto& one : steps) {
                Param param;
                failAt = one.step;
                OlvLaunch launch = launchOlvPost(&param, every(), fields());
                if (launch.launched || param.launches || launch.fill.failed != one.step || launch.fill.code != code || launch.fill.missing
                    || launch.fill.fields != one.fields || param.calls.back() != olvStepName(one.step))
                    wrong += std::string(olvStepName(one.step)) + " ";
            }
        }
        failAt = OlvStep::None;
        failCode = kRange;
        check(wrong.empty(), "a failure at every setter launches nothing and calls nothing after it", wrong);
    }
    {
        // A missing export at every optional setter: nothing launches, and the extras are named.
        struct Missing {
            const char* name;
            void (*drop)(OlvSetters&);
            OlvStep step;
            uint32_t fields;
        };
        const Missing missing[] = {
            { "feeling", [](OlvSetters& s) { s.setFeeling = nullptr; }, OlvStep::Feeling, fieldBit(Field::Feeling) },
            { "url", [](OlvSetters& s) { s.setUrl = nullptr; }, OlvStep::ExternalUrl, fieldBit(Field::ExternalUrl) },
            { "app data", [](OlvSetters& s) { s.setAppData = nullptr; }, OlvStep::AppData, fieldBit(Field::AppData) },
            { "pair", [](OlvSetters& s) { s.setImagePair = nullptr; }, OlvStep::Image, fieldBit(Field::Thumbnail) },
            { "memo", [](OlvSetters& s) { s.setMemo = nullptr; }, OlvStep::Memo, fieldBit(Field::BodyMemo) },
            { "stamp", [](OlvSetters& s) { s.addStamp = nullptr; }, OlvStep::Stamp, fieldBit(Field::Stamps) },
            { "search key", [](OlvSetters& s) { s.setSearchKey = nullptr; }, OlvStep::SearchKey, fieldBit(Field::SearchKeys) },
        };
        std::string wrong;
        for (auto& one : missing) {
            OlvSetters setters = every();
            one.drop(setters);
            Param param;
            OlvLaunch launch = launchOlvPost(&param, setters, fields());
            if (launch.launched || param.launches || launch.fill.failed != one.step || !launch.fill.missing || launch.fill.fields != one.fields)
                wrong += std::string(one.name) + " ";
        }
        check(wrong.empty(), "a missing export at every extra launches nothing and names its field", wrong);
        // The one-image setter isn't needed for a pair, and a pair is never sent as one picture.
        OlvSetters setters = every();
        setters.setImage = nullptr;
        Param param;
        check(launchOlvPost(&param, setters, fields()).launched, "a pair goes without the one-image setter");
        check(fieldList(fieldBit(Field::ExternalImage) | fieldBit(Field::Thumbnail)).rfind("externalImage,", 0) == 0,
            "a failing pair reads as externalImage first");
    }
    {
        // Plural keys take over the scalar; past five sets none; the scalar alone keeps its refusal.
        auto f = fields();
        f.searchKey = &key;
        Param both;
        launchOlvPost(&both, every(), f);
        check(both.keys[0] == u"0" && both.launches == 1, "searchKeys take over a scalar key");
        auto six = keys;
        six.push_back(text(1, 'x'));
        f.searchKeys = &six;
        Param over;
        OlvLaunch launch = launchOlvPost(&over, every(), f);
        check(!launch.launched && launch.fill.failed == OlvStep::SearchKey && launch.fill.fields == fieldBit(Field::SearchKeys)
                && order(over).find("SetSearchKey") == std::string::npos,
            "six search keys set none and launch nothing");
        OlvSetters setters = every();
        setters.setSearchKey = nullptr;
        f.searchKeys = nullptr;
        Param scalar;
        launch = launchOlvPost(&scalar, setters, f);
        check(!launch.launched && launch.fill.fields == 0 && olvStepRefusal(launch.fill.failed) == Refusal::SearchKey,
            "a scalar key without its setter keeps the searchKey refusal");
    }
    {
        // The preflight names every extra whose setter isn't exported.
        Extras extras;
        extras.given = fieldBit(Field::AppData) | fieldBit(Field::ExternalUrl) | fieldBit(Field::ExternalImage) | fieldBit(Field::Thumbnail)
            | fieldBit(Field::BodyMemo) | fieldBit(Field::Stamps) | fieldBit(Field::Feeling) | fieldBit(Field::SearchKeys);
        check(olvMissingFields(every(), extras) == 0, "every export there leaves nothing missing");
        check(olvMissingFields(OlvSetters { }, extras) == (extras.given & ~fieldBit(Field::ExternalImage)),
            "with none, every extra but the picture is named, the thumbnail standing for the pair");
        OlvSetters setters = every();
        setters.setImage = nullptr;
        check(olvMissingFields(setters, extras) == 0, "a pair doesn't need the one-image setter");
        extras.given &= ~fieldBit(Field::Thumbnail);
        check(olvMissingFields(setters, extras) == fieldBit(Field::ExternalImage), "a picture alone needs it");
        Extras plain;
        check(olvMissingFields(OlvSetters { }, plain) == 0, "a post with no extras needs none of them");
    }
}

static std::map<std::string, std::string> g_env;
static const char* fakeEnv(const char* name)
{
    auto it = g_env.find(name);
    return it == g_env.end() ? nullptr : it->second.c_str();
}

// env.txt can replace each revival's id: precedence, validation and the log note.
static void homebrewOverrides()
{
    constexpr uint64_t title = 0x00050000AAAA0001ULL;
    g_env.clear();
    std::string note;
    Config config = Present::homebrewCommunityConfig(title, 0x1234ABCDu, &note, fakeEnv);
    check(config.protaverse.communityId == 16 && config.juxt.communityId == 800 && config.roseverse.communityId == 139, "no switch leaves the table");
    check(note == "protaverse 16 table, juxt 800 table, roseverse 139 table", "and the note says table for each", note);

    g_env["WEBKIT_COMMUNITY_ID_JUXT"] = "4202";
    g_env["WEBKIT_COMMUNITY_ID_ROSEVERSE"] = "77";
    g_env["WEBKIT_COMMUNITY_ID_PROTAVERSE"] = "43";
    config = Present::homebrewCommunityConfig(title, 0x1234ABCDu, &note, fakeEnv);
    check(config.protaverse.communityId == 43 && config.juxt.communityId == 4202 && config.roseverse.communityId == 77, "each switch replaces its revival's id");
    check(config.juxt.name == "Homebrew" && config.roseverse.name == "Homebrew", "each row has the name");
    check(note == "protaverse 43 env.txt, juxt 4202 env.txt, roseverse 77 env.txt", "the note says env.txt", note);

    g_env["WEBKIT_COMMUNITY_ID_JUXT"] = "4294967294";
    g_env["WEBKIT_COMMUNITY_ID_ROSEVERSE"] = "4294967295";
    config = Present::homebrewCommunityConfig(title, 0x1234ABCDu, &note, fakeEnv);
    check(config.juxt.communityId == 4294967294u && config.roseverse.communityId == 139, "0xFFFFFFFE is the top of the range");
    check(note.find("WEBKIT_COMMUNITY_ID_ROSEVERSE not a valid id, kept the table's") != std::string::npos && note.find("4294967295") == std::string::npos, "an id over it is ignored, and the note never has the value", note);

    for (const char* bad : { "0", "-1", "+5", " 7", "7 ", "0x10", "abc", "", "99999999999999999999" }) {
        g_env.clear();
        g_env["WEBKIT_COMMUNITY_ID_PROTAVERSE"] = bad;
        config = Present::homebrewCommunityConfig(title, 0x1234ABCDu, &note, fakeEnv);
        check(config.protaverse.communityId == 16, "an invalid value keeps the table's id", bad);
    }
    g_env.clear();
    g_env["WEBKIT_COMMUNITY_ID_PROTAVERSE"] = "0";
    Rig zero(Present::homebrewCommunityConfig(title, 0x1234ABCDu, nullptr, fakeEnv), Revival::Protaverse);
    setenv("WEBKIT_COMMUNITY_ID_PROTAVERSE", "0", 1);
    zero.service->open({ });
    auto results = zero.wait(1);
    unsetenv("WEBKIT_COMMUNITY_ID_PROTAVERSE");
    check(!results.empty() && results[0].result == "opened" && zero.fake->lastCommunityId() == 16, "the engine's own read ignores 0 as well");

    g_env.clear();
    g_env["WEBKIT_COMMUNITY_ID_JUXT"] = "4202";
    Rig juxt(Present::homebrewCommunityConfig(title, 0x1234ABCDu, nullptr, fakeEnv), Revival::Juxt);
    juxt.service->open({ });
    results = juxt.wait(1);
    check(!results.empty() && results[0].result == "opened" && juxt.fake->lastCommunityId() == 4202, "open() on Juxt goes to the id env.txt gave");
    g_env.clear();
}

// The per-app rows: an app's own id on a revival when it has a row, else the generic one.
static void homebrewAppRows()
{
    constexpr uint64_t title = 0x00050000AAAA0001ULL;
    g_env.clear();
    std::string note;
    Config config = Present::homebrewCommunityConfig(title, 0x1234ABCDu, &note, fakeEnv, "twitchtv");
    check(config.protaverse.communityId == 146 && config.juxt.communityId == 800 && config.roseverse.communityId == 139, "twitchtv gets 146 on Protaverse and the generic ids elsewhere");
    check(config.protaverse.name == "TwitchU" && config.juxt.name == "Homebrew" && config.roseverse.name == "Homebrew", "the per-app row carries its own name, the others stay Homebrew");
    check(note == "protaverse 146 app table, juxt 800 table, roseverse 139 table", "the note says app table for the app's row", note);
    for (const char* app : { "connect", "reddit", "litefinu", "nothing", "" }) {
        config = Present::homebrewCommunityConfig(title, 0x1234ABCDu, &note, fakeEnv, app);
        check(config.protaverse.communityId == 16 && note == "protaverse 16 table, juxt 800 table, roseverse 139 table", "an app with no row, or no key, gets the generic row", app);
        check(config.protaverse.name == "Homebrew", "an app with no row, or no key, is named Homebrew", app);
    }
    config = Present::homebrewCommunityConfig(title, 0x1234ABCDu, nullptr, fakeEnv, nullptr);
    check(config.protaverse.communityId == 16, "a null key is the generic row");
    config = Present::homebrewCommunityConfig(title, 0x1234ABCDu, nullptr, fakeEnv);
    check(config.protaverse.communityId == 16, "no key argument is the generic row");

    g_env["WEBKIT_COMMUNITY_ID_PROTAVERSE"] = "43";
    config = Present::homebrewCommunityConfig(title, 0x1234ABCDu, &note, fakeEnv, "twitchtv");
    check(config.protaverse.communityId == 43 && note.find("protaverse 43 env.txt") == 0, "the env override beats the app row", note);
    check(config.protaverse.name == "TwitchU", "the env override keeps the app row's name");
    g_env["WEBKIT_COMMUNITY_ID_PROTAVERSE"] = "0";
    config = Present::homebrewCommunityConfig(title, 0x1234ABCDu, &note, fakeEnv, "twitchtv");
    check(config.protaverse.communityId == 146 && note.find("protaverse 146 app table") == 0, "an invalid env value keeps the app row", note);
    g_env.clear();

    check(!Present::homebrewAppCommunity("twitchtv", Revival::Juxt) && !Present::homebrewAppCommunity("twitchtv", Revival::None), "the app has no row on another revival");
    auto* row = Present::homebrewAppCommunity("twitchtv", Revival::Protaverse);
    check(row && row->communityId == 146 && !row->openVerified && !row->postVerified, "twitchtv's row is 146, not yet verified");
    const Present::HomebrewAppCommunity zeroRows[] = { { "x", Revival::Protaverse, 0, "A", false, false }, { "x", Revival::Protaverse, 9, "B", false, false } };
    check(!Present::homebrewAppCommunityIn(zeroRows, 1, "x", Revival::Protaverse), "a zero-id app row falls through to the generic row");
    check(Present::homebrewAppCommunityIn(zeroRows, 2, "x", Revival::Protaverse) == &zeroRows[1], "a later row with an id is still found");
    check(Present::kHomebrewAppCommunityCount == 1, "one app row for now");
}

// The homebrew table: each revival once, web paths kept as text, and an open with no arguments
// going to 16 on Protaverse, 800 on Juxt, 139 on Roseverse and refused as community for a row with no id.
static void homebrew()
{
    using Present::homebrewCommunity;
    check(Present::kHomebrewCommunityCount == 3 && !homebrewCommunity(Revival::None), "one row per revival, none for no revival");
    auto* prota = homebrewCommunity(Revival::Protaverse);
    check(prota && prota->communityId == 16 && std::string(prota->webPath) == "communities/16" && prota->openVerified && !prota->postVerified, "Protaverse is 16, the general community, verified for open");
    auto* juxt = homebrewCommunity(Revival::Juxt);
    check(juxt && juxt->communityId == 800 && std::string(juxt->webPath) == "titles/1572001959412633600/" && !juxt->openVerified && juxt->postVerified, "Juxt is 800, verified for post, its web path as text");
    auto* rose = homebrewCommunity(Revival::Roseverse);
    check(rose && rose->communityId == 139 && std::string(rose->webPath) == "titles/6021275601512021567/6021275601512021569" && !rose->openVerified && rose->postVerified, "Roseverse is 139, verified for post, its web path as text");

    Config config = Present::homebrewCommunityConfig(0x00050000AAAA0001ULL, 0x1234ABCDu);
    check(config.usable() && config.protaverse.communityId == 16 && config.protaverse.name == "Homebrew", "the Config is usable with Protaverse's 16");
    check(config.juxt.communityId == 800 && config.juxt.name == "Homebrew" && config.roseverse.communityId == 139 && config.roseverse.name == "Homebrew", "Juxt gets 800 and Roseverse 139, each with the name");
    check(!Present::homebrewCommunityConfig(0, 0x1234ABCDu).usable() && !Present::homebrewCommunityConfig(0x00050000AAAA0001ULL, 0).usable(),
        "no title id or no access key leaves it unusable");

    homebrewOverrides();
    homebrewAppRows();
    {
        Rig rig(config, Revival::Protaverse);
        rig.service->open({ });
        auto results = rig.wait(1);
        check(!results.empty() && results[0].result == "opened" && rig.fake->lastCommunityId() == 16, "open() on Protaverse opens 16");
        check(rig.service->name() == "Homebrew", "and the page's name is Homebrew");
    }
    {
        Rig rig(config, Revival::Juxt);
        rig.service->open({ });
        auto results = rig.wait(1);
        check(!results.empty() && results[0].result == "opened" && rig.fake->lastCommunityId() == 800, "open() on Juxt opens 800");
        check(rig.service->name() == "Homebrew", "and the page's name is Homebrew");
    }
    {
        Rig rig(config, Revival::Roseverse);
        rig.service->open({ });
        auto results = rig.wait(1);
        check(!results.empty() && results[0].result == "opened" && rig.fake->lastCommunityId() == 139, "open() on Roseverse opens 139");
        check(rig.service->name() == "Homebrew", "and the page's name is Homebrew");
    }
    for (Revival revival : { Revival::Juxt, Revival::Roseverse }) {
        Config bare = config;
        bare.juxt = { };
        bare.roseverse = { };
        Rig rig(bare, revival);
        rig.service->open({ });
        auto results = rig.wait(1);
        check(!results.empty() && results[0].result == "refused" && results[0].reason == "community" && rig.fake->opens() == 0,
            "open() on a revival with no known id is refused as community", revivalName(revival));
        check(rig.service->name().empty(), "with no name", revivalName(revival));
    }
    {
        Rig rig(config, Revival::None);
        rig.service->open({ });
        auto results = rig.wait(1);
        check(!results.empty() && results[0].reason == "revival" && rig.fake->opens() == 0, "no revival, or Nintendo's or mixed hosts, is refused as revival, never Protaverse's 16");
    }
}

// The app's exit stops a post before its next library call: a launch the exit came before calls
// nothing, one that comes between setters calls no later setter and never launches.
static void olvExitCancel()
{
    using namespace olvfake;
    uint8_t work[1];
    auto body = text(20, 'b'), topic = text(5, 't'), key = text(4, 'k');
    auto fields = [&] {
        OlvPostFields f;
        f.work = work;
        f.workBytes = 0x100000;
        f.communityId = 7;
        f.bodyMax = 200;
        f.body = &body;
        f.topic = &topic;
        f.searchKey = &key;
        return f;
    };
    {
        // Initialize answered after the exit began.
        Param param;
        OlvPostFields f = fields();
        f.canceled = [] { return true; };
        OlvLaunch launch = launchOlvPost(&param, every(), f);
        check(launch.canceled && !launch.launched && param.calls.empty() && !param.launches, "a launch the exit came before calls nothing, not even the constructor",
            std::to_string(param.calls.size()));
    }
    auto after = [](Param& param, const char* call) {
        return [&param, call] {
            for (auto& name : param.calls) {
                if (name == call)
                    return true;
            }
            return false;
        };
    };
    {
        Param param;
        OlvPostFields f = fields();
        f.canceled = after(param, "SetCommunityId");
        OlvLaunch launch = launchOlvPost(&param, every(), f);
        std::string order;
        for (auto& name : param.calls)
            order += name + " ";
        check(launch.canceled && launch.fill.canceled && launch.fill.failed == OlvStep::None && !launch.launched && !param.launches
                && order == "construct SetWork SetCommunityId ",
            "an exit between setters calls no later setter and never launches", order);
    }
    {
        Param param;
        OlvPostFields f = fields();
        f.canceled = after(param, "SetSearchKey");
        OlvLaunch launch = launchOlvPost(&param, every(), f);
        check(launch.canceled && !launch.fill.canceled && !launch.launched && !param.launches && param.calls.back() == "SetSearchKey",
            "an exit after the last setter still stops the launch", param.calls.back());
    }
    {
        Param param;
        unsigned asked = 0;
        OlvPostFields f = fields();
        f.canceled = [&] { ++asked; return false; };
        OlvLaunch launch = launchOlvPost(&param, every(), f);
        check(launch.launched && !launch.canceled && param.launches == 1 && asked == param.calls.size(),
            "with no exit the post launches, asked once before each call", std::to_string(asked) + " of " + std::to_string(param.calls.size()));
    }
}

// What a Service on a held fake answers when the app exits, and how its end waits for the thread.
// Its log lines go to a sink the thread holds too, since a thread the Service left running outlives it.
struct Sink {
    std::mutex lock;
    std::vector<std::string> lines;
    bool has(const std::string& text)
    {
        std::lock_guard<std::mutex> hold(lock);
        for (auto& line : lines) {
            if (line.find(text) != std::string::npos)
                return true;
        }
        return false;
    }
    bool waitFor(const std::string& text, unsigned timeoutMs)
    {
        auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
        while (!has(text) && std::chrono::steady_clock::now() < deadline)
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        return has(text);
    }
};

static std::unique_ptr<Service> heldService(FakeBackend*& fake, const std::shared_ptr<Sink>& sink, std::atomic<uint64_t>& now)
{
    auto service = std::make_unique<Service>(fullConfig(), Limits { }, [&fake] {
        auto backend = std::make_unique<FakeBackend>();
        backend->setRevival(Revival::Roseverse);
        backend->hold(true);
        fake = backend.get();
        return backend;
    }, [&now] { return now.load(); });
    service->setLog([sink](const std::string& line) {
        std::lock_guard<std::mutex> hold(sink->lock);
        sink->lines.push_back(line);
    });
    return service;
}

static std::vector<Result> waitResults(Service& service, size_t count, unsigned timeoutMs = 3000)
{
    std::vector<Result> all;
    auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    while (all.size() < count && std::chrono::steady_clock::now() < deadline) {
        for (auto& result : service.takeResults())
            all.push_back(std::move(result));
        if (all.size() < count)
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    return all;
}

static void exitCancel()
{
    std::atomic<uint64_t> now { 1000000 };
    {
        // The held fake stands for a slow first Initialize, and the exit comes while it's out.
        auto sink = std::make_shared<Sink>();
        FakeBackend* fake = nullptr;
        auto service = heldService(fake, sink, now);
        service->post(sample());
        check(fake->waitForPosts(1, 3000), "the post is in the library's setup");
        noteExiting();
        check(exiting(), "the exit is noted");
        fake->release();
        auto results = waitResults(*service, 1);
        check(results.size() == 1 && results[0].result == "cancelled" && results[0].reason.empty() && results[0].outcome.empty(),
            "a post the exit came during answers cancelled with no reason", results.empty() ? "" : results[0].result + "/" + results[0].reason);
        check(fake->collects() == 0 && !fake->returnWaiting(), "and it made no trip to the post screen");
        check(sink->has("community: post canceled, the app is exiting"), "the log says the post was canceled for the exit");
        noteExiting(false);
        fake->hold(false);
        service->post(sample());
        results = waitResults(*service, 1);
        check(results.size() == 1 && results[0].result == "posted", "a canceled post doesn't count toward the gap",
            results.empty() ? "" : results[0].result + "/" + results[0].reason);
    }
    {
        // The exit before the thread reaches the backend: nothing is handed to it.
        auto sink = std::make_shared<Sink>();
        FakeBackend* fake = nullptr;
        auto service = heldService(fake, sink, now);
        fake->hold(false);
        noteExiting();
        service->post(sample());
        auto results = waitResults(*service, 1);
        check(results.size() == 1 && results[0].result == "cancelled" && fake->posts() == 0, "a post taken after the exit never reaches the backend",
            results.empty() ? "" : results[0].result);
        noteExiting(false);
    }
    {
        // A post that reached the post screen stops waiting for its answer at the exit.
        auto sink = std::make_shared<Sink>();
        FakeBackend* fake = nullptr;
        auto service = heldService(fake, sink, now);
        fake->hold(false);
        fake->setManualTrip(true);
        service->post(sample());
        check(sink->waitFor("waiting for it to come back", 3000), "the post is out in the post screen");
        noteExiting();
        auto results = waitResults(*service, 1);
        check(results.size() == 1 && results[0].result == "failed" && results[0].reason == "screen" && sink->has("stopped waiting for the post screen"),
            "the exit ends the wait for the post screen's answer", results.empty() ? "" : results[0].result);
        noteExiting(false);
    }
    {
        // The Service goes while the app runs and its thread is in the library: it waits for the
        // thread, past kStopMs, before anything is freed.
        auto sink = std::make_shared<Sink>();
        FakeBackend* fake = nullptr;
        auto service = heldService(fake, sink, now);
        service->post(sample());
        check(fake->waitForPosts(1, 3000), "the post is in the library's setup");
        std::atomic<bool> gone { false };
        std::thread teardown([&] {
            service.reset();
            gone = true;
        });
        check(sink->waitFor("view going: waiting for the community thread", 3000), "the end says it waits for the thread");
        std::this_thread::sleep_for(std::chrono::milliseconds(Service::kStopMs + 300));
        check(!gone.load(), "and still waits after kStopMs");
        fake->release();
        teardown.join();
        check(gone.load() && sink->has("view going: the community thread ended") && !sink->has("left to finish"), "the thread is joined, not left");
        // The fake went with the Service, so the log is what's left to read.
        check(sink->has("post canceled, the page's view is going") && !sink->has("waiting for it to come back"), "and it stopped with no post screen");
    }
    {
        // The Service goes while the app is exiting and its thread is in the library: the wait is
        // bounded and the thread is left with what it uses, and stops at its next library call.
        auto sink = std::make_shared<Sink>();
        FakeBackend* fake = nullptr;
        auto service = heldService(fake, sink, now);
        service->post(sample());
        check(fake->waitForPosts(1, 3000), "the post is in the library's setup");
        noteExiting();
        auto start = std::chrono::steady_clock::now();
        service.reset();
        auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
        check(ms >= Service::kStopMs && ms < Service::kStopMs + 500, "at the exit the end waits kStopMs for a thread still in the library, no longer", std::to_string(ms) + " ms");
        check(sink->has("exit: community thread still running after 1000 ms, left to finish on its own"), "and says it left the thread");
        fake->release();
        check(sink->waitFor("post canceled, the app is exiting", 3000), "the thread left running stops at its next library call");
        check(sink->waitFor("post cancelled revival=roseverse", 3000) && fake->collects() == 0, "and finishes with no post screen");
        check(drainWorkers(3000), "and its thread ends");
        noteExiting(false);
    }
    {
        // An idle thread is joined at once.
        auto sink = std::make_shared<Sink>();
        FakeBackend* fake = nullptr;
        auto service = heldService(fake, sink, now);
        fake->hold(false);
        service->post(sample());
        auto results = waitResults(*service, 1);
        auto start = std::chrono::steady_clock::now();
        service.reset();
        auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
        check(results.size() == 1 && ms < 200 && !sink->has("left to finish"), "a thread that's done is joined at once", std::to_string(ms) + " ms");
    }
}

// The foreground generation: a release before the switch request stops the call, even with the
// acquire straight after it, and one after the switch request is the post screen's own.
static void foregroundGuard()
{
    std::atomic<uint64_t> now { 1000000 };
    {
        auto sink = std::make_shared<Sink>();
        FakeBackend* fake = nullptr;
        auto service = heldService(fake, sink, now);
        service->post(sample());
        check(fake->waitForPosts(1, 3000), "the post is in the library's setup");
        noteForeground(false);
        noteForeground(true);
        fake->release();
        auto results = waitResults(*service, 1);
        check(results.size() == 1 && results[0].result == "cancelled" && results[0].reason.empty(),
            "HOME and back during the setup cancels the post", results.empty() ? "" : results[0].result);
        check(!fake->waitForLaunches(1, 50) && fake->collects() == 0, "and it never reached the switch request");
        check(sink->has("post canceled, the app left the foreground before the screen"), "the log says why");
        service->post(sample());
        results = waitResults(*service, 1);
        check(results.size() == 1 && results[0].result == "posted", "the next post goes, the canceled one didn't count toward the gap",
            results.empty() ? "" : results[0].result + "/" + results[0].reason);
    }
    {
        // Asked for while the app is in the background: nothing reaches the backend.
        auto sink = std::make_shared<Sink>();
        FakeBackend* fake = nullptr;
        auto service = heldService(fake, sink, now);
        fake->hold(false);
        noteForeground(false);
        check(!inForeground(), "the release is noted");
        service->post(sample());
        service->open(Extras { });
        auto results = waitResults(*service, 2);
        check(results.size() == 2 && results[0].result == "cancelled" && results[1].result == "cancelled" && fake->posts() == 0 && fake->opens() == 0,
            "a post or open asked for in the background answers cancelled at once", std::to_string(results.size()));
        noteForeground(true);
    }
    {
        // A release that comes once the switch request went is the post screen's: the wait goes on.
        auto sink = std::make_shared<Sink>();
        FakeBackend* fake = nullptr;
        auto service = heldService(fake, sink, now);
        fake->hold(false);
        fake->setManualTrip(true);
        service->post(sample());
        check(sink->waitFor("waiting for it to come back", 3000), "the post is out in the post screen");
        noteForeground(false);
        fake->comeBack();
        noteForeground(true);
        auto results = waitResults(*service, 1);
        check(results.size() == 1 && results[0].result == "posted", "the post screen's own release doesn't cancel the post",
            results.empty() ? "" : results[0].result);
    }
}

// Backend::prepare at the page's install: once, on the thread, and a post waits for it.
static void prepareAhead()
{
    {
        Rig rig(fullConfig());
        rig.fake->holdPrepare(true);
        rig.service->prepare();
        check(rig.fake->waitForPrepares(1, 3000), "prepare() sets the library up on the thread");
        rig.service->post(sample());
        check(rig.wait(1, 150).empty() && rig.fake->posts() == 0, "a tap while the setup runs waits for it");
        rig.fake->releasePrepare();
        auto results = rig.wait(1);
        check(results.size() == 1 && results[0].result == "posted" && rig.fake->prepares() == 1, "and goes once it's ready, with one setup");
        check(rig.logGets("setup ahead of the first post ready"), "the log says the setup was ready");
        rig.service->prepare();
        std::this_thread::sleep_for(std::chrono::milliseconds(30));
        check(rig.fake->prepares() == 1, "a ready setup isn't run again");
    }
    {
        Rig rig(fullConfig());
        rig.fake->setPrepared(false);
        rig.service->prepare();
        check(rig.fake->waitForPrepares(1, 3000), "a setup that fails");
        for (int i = 0; i < 500 && rig.service->active(); ++i)
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        rig.service->prepare();
        check(rig.fake->waitForPrepares(2, 3000), "is tried again at the next page");
    }
    {
        Rig rig(fullConfig(), Revival::None);
        rig.service->prepare();
        for (int i = 0; i < 500 && rig.service->active(); ++i)
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        check(rig.fake->prepares() == 0, "no revival, no setup");
    }
    {
        // The exit while the setup runs: it stops, and the thread ends.
        Rig rig(fullConfig());
        rig.fake->holdPrepare(true);
        rig.service->prepare();
        check(rig.fake->waitForPrepares(1, 3000), "the setup is running");
        auto start = std::chrono::steady_clock::now();
        check(drainWorkers(3000), "the exit's drain finds the thread ended");
        auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
        check(ms < 500 && rig.logGets("setup ahead of the first post not ready"), "the setup stopped at the exit", std::to_string(ms) + " ms");
        noteExiting(false);
    }
    {
        // A drain bounded while a thread is in the library, then the thread stops.
        auto sink = std::make_shared<Sink>();
        FakeBackend* fake = nullptr;
        std::atomic<uint64_t> now { 1000000 };
        auto service = heldService(fake, sink, now);
        service->post(sample());
        check(fake->waitForPosts(1, 3000), "the post is in the library's setup");
        auto start = std::chrono::steady_clock::now();
        bool drained = drainWorkers(200);
        auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
        check(!drained && ms >= 200 && ms < 600 && exiting(), "the drain gives up after its wait and leaves the exit noted", std::to_string(ms) + " ms");
        fake->release();
        check(drainWorkers(3000) && sink->has("post canceled, the app is exiting"), "the thread stops at its next library call");
        service.reset();
        noteExiting(false);
    }
}

// The setup the process shares: one run at a time, the rest wait for its answer.
static void setupShared()
{
    Setup setup;
    std::atomic<unsigned> runs { 0 };
    std::atomic<bool> go { false };
    auto slow = [&] {
        ++runs;
        while (!go.load())
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        return true;
    };
    bool first = false, second = false, gaveUp = true;
    std::thread a([&] { first = setup.ensure(slow); });
    while (!runs.load())
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    std::thread b([&] { second = setup.ensure(slow); });
    std::atomic<bool> stop { false };
    std::thread c([&] { gaveUp = setup.ensure(slow, [&] { return stop.load(); }); });
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    stop = true;
    c.join();
    check(!gaveUp && runs.load() == 1, "a caller that's canceled while another runs the setup leaves with false");
    go = true;
    a.join();
    b.join();
    check(first && second && runs.load() == 1 && setup.tries() == 1 && setup.ready(), "two callers at once run the setup once and both see it ready");
}

// pending(): true from the call until the screen has the foreground, the answer, or 20 s.
static void pendingState()
{
    {
        Rig rig(fullConfig());
        check(!rig.service->pending(), "pending: false before any call");
        rig.fake->hold(true);
        rig.service->post(sample());
        check(rig.service->pending(), "pending: true as soon as the post is taken");
        check(rig.fake->waitForPosts(1, 3000) && rig.service->pending(), "pending: true while the library's setup is slow");
        rig.fake->release();
        auto results = rig.wait(1);
        check(results.size() == 1 && results[0].result == "posted" && !rig.service->pending(), "pending: false once the post is answered");
    }
    {
        Rig rig(fullConfig());
        rig.fake->setManualTrip(true);
        rig.service->post(sample());
        check(rig.fake->waitForLaunches(1, 3000), "pending: the switch to the post screen is sent");
        check(rig.service->pending(), "pending: true until the app lets go of the foreground");
        noteForeground(false);
        check(!rig.service->pending(), "pending: false once the post screen has the foreground");
        rig.fake->comeBack();
        noteForeground(true);
        auto results = rig.wait(1);
        check(results.size() == 1 && !rig.service->pending(), "pending: still false after the screen answers");
    }
    {
        Rig rig(fullConfig());
        rig.fake->setReply({ Outcome::Refused, refusalName(Refusal::Spoiler) });
        check(one(rig, sample()).result == "refused" && !rig.service->pending(), "pending: false after a refusal from the library");
        rig.fake->setReply({ Outcome::Failed, "init" });
        check(one(rig, sample()).result == "failed" && !rig.service->pending(), "pending: false after a failure");
    }
    {
        Rig rig(fullConfig());
        rig.fake->hold(true);
        rig.service->post(sample());
        rig.fake->waitForPosts(1, 3000);
        noteExiting(true);
        rig.fake->release();
        auto results = rig.wait(1);
        noteExiting(false);
        check(results.size() == 1 && results[0].result == "cancelled" && !rig.service->pending(), "pending: false after the exit cancels the post");
    }
    {
        Rig rig(fullConfig());
        rig.fake->hold(true);
        rig.service->post(sample());
        rig.fake->waitForPosts(1, 3000);
        rig.now += 19999;
        check(rig.service->pending(), "pending: true just under 20 s");
        rig.now += 1;
        check(!rig.service->pending(), "pending: false at 20 s while the call is still out");
        check(rig.service->active(), "pending: the call itself goes on");
        rig.service->post(sample());
        auto busy = rig.wait(1);
        check(busy.size() == 1 && busy[0].reason == "busy" && !rig.service->pending(), "pending: a busy refusal doesn't raise it");
        rig.fake->release();
        check(rig.wait(1).size() == 1 && !rig.service->pending(), "pending: false after the late answer");
        check(one(rig, sample()).reason == "gap" && !rig.service->pending(), "pending: a gap refusal doesn't raise it");
    }
    {
        Rig rig(fullConfig());
        rig.service->open(Extras { });
        auto results = rig.wait(1);
        check(results.size() == 1 && results[0].result == "opened" && !rig.service->pending(), "pending: false after open answers");
    }
    {
        Rig rig(fullConfig());
        noteForeground(false);
        rig.service->post(sample());
        check(!rig.service->pending(), "pending: never true for a call made in the background");
        noteForeground(true);
        rig.wait(1);
    }
}

int main(int argc, char** argv)
{
    encoding();
    refusals();
    outcomes();
    returns();
    waitingBound();
    processWide();
    gap();
    spoiler();
    setupRetry();
    oneAtATime();
    prepared();
    activity();
    revivals();
    nullBackendChecks();
    environment();
    logs();
    olvSources();
    olvSetters();
    olvSequence();
    olvExitCancel();
    exitCancel();
    foregroundGuard();
    prepareAhead();
    setupShared();
    olvReturns();
    extrasRules();
    extrasService();
    chip(argc > 1 ? argv[1] : nullptr);
    chipService();
    thumbnailPairs();
    homebrew();
    pendingState();
    printf("%s\n", failures ? "FAILED" : "all passed");
    return failures ? 1 : 0;
}
