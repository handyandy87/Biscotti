// ForegroundEvents on the Mac, with a stand-in for ProcUI that runs its release and acquire
// callbacks on a thread of its own while the engine thread takes, then ForegroundTarget's set and
// clear around callbacks. make foreground-test runs it.

#include "Foreground.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <string>
#include <thread>
#include <vector>

using namespace Present;

static int failures = 0;

#define CHECK(condition)                                                          \
    do {                                                                          \
        if (!(condition)) {                                                       \
            std::printf("%s:%d: failed: %s\n", __FILE__, __LINE__, #condition);   \
            ++failures;                                                           \
        }                                                                         \
    } while (0)

// What the engine thread has taken so far, as r for a release and a for an acquire.
static std::string drain(ForegroundEvents& events)
{
    std::string taken;
    while (auto next = events.take())
        taken += *next ? 'a' : 'r';
    return taken;
}

int main()
{
    {
        ForegroundEvents events;
        CHECK(!events.take());
    }
    {
        // HOME comes up and goes away: hidden, then visible.
        ForegroundEvents events;
        events.released();
        CHECK(drain(events) == "r");
        events.acquired();
        CHECK(drain(events) == "a");
        CHECK(drain(events).empty());
    }
    {
        // Both before the engine thread looked: it still sees them in order.
        ForegroundEvents events;
        events.released();
        events.acquired();
        events.released();
        events.acquired();
        CHECK(drain(events) == "rara");
    }
    {
        // An acquire at the start says nothing: the page starts in the foreground.
        ForegroundEvents events;
        events.acquired();
        CHECK(drain(events).empty());
        events.released();
        events.released();
        CHECK(drain(events) == "r");
        events.released();
        CHECK(drain(events).empty());
    }
    {
        // ProcUI's thread calls while the engine thread takes: every change comes through in order.
        ForegroundEvents events;
        constexpr int kRounds = 20000;
        std::thread procui([&events] {
            for (int i = 0; i < kRounds; ++i) {
                events.released();
                events.acquired();
            }
        });
        std::string taken;
        unsigned releases = 0;
        bool done = false;
        while (!done) {
            while (auto next = events.take()) {
                taken += *next ? 'a' : 'r';
                if (!*next)
                    ++releases;
            }
            if (releases >= kRounds)
                done = true;
            else
                std::this_thread::yield();
        }
        procui.join();
        taken += drain(events);
        bool alternates = !taken.empty() && taken[0] == 'r';
        for (size_t i = 1; i < taken.size(); ++i)
            alternates = alternates && taken[i] != taken[i - 1];
        CHECK(alternates);
        CHECK(taken.size() == 2 * kRounds);
    }
    {
        // An acquire that failed is tried again once a second until it works, and a release in
        // between drops the retry.
        AcquireRetry retry(1000);
        CHECK(!retry.waiting());
        CHECK(!retry.due(5000));
        retry.failed(5000);
        CHECK(retry.waiting());
        CHECK(!retry.due(5000));
        CHECK(!retry.due(5999));
        CHECK(retry.due(6000));
        CHECK(!retry.due(6500));
        CHECK(retry.due(7000));
        CHECK(retry.tries() == 2);
        CHECK(retry.waiting());
        retry.reset();
        CHECK(!retry.waiting());
        CHECK(!retry.due(9000));
        CHECK(retry.tries() == 0);
        retry.failed(10000);
        retry.reset();
        CHECK(!retry.due(20000));

        // The release resets from its callback thread while the frames ask, with no lock between.
        std::atomic<bool> stop { false };
        std::atomic<unsigned> asked { 0 };
        std::thread asker([&] {
            for (uint64_t now = 0; !stop; now += 1000) {
                retry.due(now);
                ++asked;
            }
        });
        while (!asked)
            std::this_thread::yield();
        for (int i = 0; i < 200000; ++i) {
            retry.failed(static_cast<uint64_t>(i));
            retry.reset();
            if (i % 1000 == 0)
                std::this_thread::yield();
        }
        stop = true;
        asker.join();
    }
    {
        // Registered once, and a cleared object isn't reached: the second screen's set doesn't
        // register again, and the first one's clear after it leaves the second's in place.
        struct Thing {
            int calls = 0;
        };
        ForegroundTarget<Thing> target;
        auto touch = [](Thing& thing) { ++thing.calls; };
        CHECK(!target.run(touch));
        auto* first = new Thing;
        CHECK(target.set(first));
        CHECK(target.run(touch));
        CHECK(first->calls == 1);
        target.clear(first);
        delete first;
        CHECK(!target.run(touch));
        Thing second;
        CHECK(!target.set(&second));
        Thing stale;
        target.clear(&stale);
        CHECK(target.run(touch));
        CHECK(second.calls == 1);
        target.clear(&second);
        CHECK(!target.run(touch));
    }
    {
        // A clear while a callback runs waits for it to finish.
        struct Thing {
            int calls = 0;
        };
        ForegroundTarget<Thing> target;
        Thing thing;
        target.set(&thing);
        std::atomic<bool> inside { false };
        std::atomic<bool> letGo { false };
        std::atomic<bool> cleared { false };
        std::thread procui([&] {
            target.run([&](Thing& reached) {
                inside = true;
                while (!letGo)
                    std::this_thread::yield();
                ++reached.calls;
            });
        });
        while (!inside)
            std::this_thread::yield();
        std::thread owner([&] {
            target.clear(&thing);
            cleared = true;
        });
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        CHECK(!cleared);
        letGo = true;
        procui.join();
        owner.join();
        CHECK(cleared);
        CHECK(thing.calls == 1);
        CHECK(!target.run([](Thing& reached) { ++reached.calls; }));
    }

    if (failures) {
        std::printf("%d failed\n", failures);
        return 1;
    }
    std::printf("all passed\n");
    return 0;
}
