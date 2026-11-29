// lockWithin against a lock another thread holds: a free lock is taken at once, a held one gives up
// at the bound and leaves it alone, and one let go inside the bound is taken. Then waitWithin, as a
// join uses it, against a thread that never ends and one that ends in time. Then the acquire's
// lockWithinOrReport on a fake clock, and how often its line goes out, and slotsFree over slots
// whose threads have ended or still run. Then waitHolding and exitStep, and the exit's order with an
// engine thread that overstays its window and a network thread it stops.

#include "BoundedWait.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace {

int failures = 0;

void expect(bool ok, const char* what)
{
    if (!ok) {
        fprintf(stderr, "bounded-wait-test: FAIL %s\n", what);
        ++failures;
    }
}

uint64_t nowMs()
{
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

void sleepOneMs() { std::this_thread::sleep_for(std::chrono::milliseconds(1)); }

} // namespace

int main()
{
    std::mutex lock;
    uint64_t start = nowMs();
    expect(Present::lockWithin(lock, 100, nowMs, sleepOneMs), "a free lock is taken");
    expect(nowMs() - start < 50, "a free lock is taken at once");
    lock.unlock();

    // Held by a draw that never lets go while the release asks.
    std::atomic<bool> held { false };
    std::atomic<bool> letGo { false };
    std::thread drawer([&] {
        std::lock_guard<std::mutex> holding(lock);
        held = true;
        while (!letGo)
            sleepOneMs();
    });
    while (!held)
        sleepOneMs();
    start = nowMs();
    bool took = Present::lockWithin(lock, 100, nowMs, sleepOneMs);
    uint64_t waited = nowMs() - start;
    expect(!took, "a held lock gives up");
    expect(waited >= 100 && waited < 1000, "it gives up at the bound");
    letGo = true;
    drawer.join();

    // Let go 20 ms in: taken inside the bound.
    held = false;
    letGo = false;
    std::thread brief([&] {
        std::lock_guard<std::mutex> holding(lock);
        held = true;
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    });
    while (!held)
        sleepOneMs();
    took = Present::lockWithin(lock, 1000, nowMs, sleepOneMs);
    expect(took, "a lock let go inside the bound is taken");
    if (took)
        lock.unlock();
    brief.join();

    // A thread that doesn't end: the wait gives up at the bound. One that ends 20 ms in is waited for.
    std::atomic<bool> ended { false };
    start = nowMs();
    expect(!Present::waitWithin([&] { return ended.load(); }, 100, nowMs, sleepOneMs), "a thread that never ends gives up");
    waited = nowMs() - start;
    expect(waited >= 100 && waited < 1000, "the join gives up at the bound");
    std::thread ending([&] {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        ended = true;
    });
    expect(Present::waitWithin([&] { return ended.load(); }, 1000, nowMs, sleepOneMs), "a thread that ends in time is waited for");
    ending.join();

    // The acquire against a lock a wedged frame holds, on a clock each sleep moves 1 ms: it gives up
    // at 1000 ms, the line goes out the first time, is held back inside the minute and goes out
    // again after it with the count.
    std::mutex wedged;
    held = false;
    letGo = false;
    std::thread frame([&] {
        std::lock_guard<std::mutex> holding(wedged);
        held = true;
        while (!letGo)
            sleepOneMs();
    });
    while (!held)
        sleepOneMs();
    uint64_t fakeMs = 0;
    auto fakeNow = [&] { return fakeMs; };
    auto fakeSleep = [&] { ++fakeMs; };
    Present::LineLimit limit(60000);
    unsigned lines = 0, lastMs = 0, lastHeld = 0;
    auto report = [&](unsigned ms, unsigned heldBack) {
        ++lines;
        lastMs = ms;
        lastHeld = heldBack;
    };
    expect(!Present::lockWithinOrReport(wedged, 1000, fakeNow, fakeSleep, limit, report), "the acquire gives up on a wedged frame");
    expect(fakeMs == 1000, "it gives up at 1000 ms");
    expect(lines == 1 && lastMs == 1000 && lastHeld == 0, "the first give-up says so");
    fakeMs += 5000;
    expect(!Present::lockWithinOrReport(wedged, 1000, fakeNow, fakeSleep, limit, report), "the second acquire gives up too");
    expect(lines == 1, "a give-up inside the minute is held back");
    fakeMs += 60000;
    expect(!Present::lockWithinOrReport(wedged, 1000, fakeNow, fakeSleep, limit, report), "the third acquire gives up too");
    expect(lines == 2 && lastHeld == 1, "past the minute the line goes out with what was held back");
    letGo = true;
    frame.join();
    uint64_t before = fakeMs;
    expect(Present::lockWithinOrReport(wedged, 1000, fakeNow, fakeSleep, limit, report), "a free lock is taken");
    expect(fakeMs == before && lines == 2, "at once and without a line");
    wedged.unlock();

    struct Slot {
        bool live;
        bool running;
        int joins;
    };
    Slot slots[3] = { { false, false, 0 }, { true, false, 0 }, { true, true, 0 } };
    auto slotEnded = [](const Slot& slot) { return !slot.running; };
    auto join = [](Slot& slot) { ++slot.joins; };
    expect(!Present::slotsFree(slots, slotEnded, join), "a slot whose thread still runs isn't free");
    expect(!slots[0].live && slots[0].joins == 0, "a free slot is left alone");
    expect(!slots[1].live && slots[1].joins == 1, "an ended thread is joined once and its slot freed");
    expect(slots[2].live && slots[2].joins == 0, "a running thread is neither joined nor dropped");
    expect(!Present::slotsFree(slots, slotEnded, join), "it stays taken while the thread runs");
    slots[2].running = false;
    expect(Present::slotsFree(slots, slotEnded, join), "once it ends every slot is free");
    expect(!slots[2].live && slots[2].joins == 1 && slots[1].joins == 1, "and each thread was joined once");

    // waitHolding on the fake clock: a line at the window and one a second after it, done when the
    // thread ends inside the hold, and a give-up at the hold when it never does.
    fakeMs = 0;
    std::vector<unsigned> lineAt;
    auto waiting = [&](unsigned ms) { lineAt.push_back(ms); };
    expect(Present::waitHolding([&] { return fakeMs >= 7300; }, 5000, 30000, fakeNow, fakeSleep, waiting), "a thread past the window is waited for");
    expect(lineAt == std::vector<unsigned>({ 5000, 6000, 7000 }), "a line at the window and one a second after");
    fakeMs = 0;
    lineAt.clear();
    expect(Present::waitHolding([&] { return fakeMs >= 40; }, 5000, 30000, fakeNow, fakeSleep, waiting), "a thread inside the window");
    expect(lineAt.empty(), "has no line");
    fakeMs = 0;
    lineAt.clear();
    expect(!Present::waitHolding([] { return false; }, 5000, 30000, fakeNow, fakeSleep, waiting), "a thread that never ends gives up");
    expect(fakeMs == 30000 && lineAt.size() == 25 && lineAt.back() == 29000, "at the hold, with a line a second until then");

    std::vector<std::string> stepLines;
    fakeMs = 0;
    Present::exitStep([&](const std::string& line) { stepLines.push_back(line); }, fakeNow, "stopping the emote pictures",
        "emote pictures stopped", [&] { fakeMs += 18000; });
    expect(stepLines == std::vector<std::string>({ "stopping the emote pictures...", "emote pictures stopped in 18000 ms" }),
        "a step says when it starts and how long it took");

    // The exit's order on real threads. The engine thread overstays its window in a slow step, then
    // stops the network thread, whose cleanup sends on its sockets through a table the process's end
    // takes down. The old order gives up at the window and ends the process under them, and the
    // cleanup finds the table gone; the hold waits for both, and the table goes after them.
    struct SocketTable {
        int sends = 0;
    };
    auto exitRun = [&](bool hold, int& sentWithoutTable) {
        std::atomic<SocketTable*> table { new SocketTable };
        std::atomic<bool> netStop { false };
        std::atomic<bool> engineEnded { false };
        sentWithoutTable = 0;
        std::thread network([&] {
            while (!netStop)
                sleepOneMs();
            // curl_multi_cleanup's goodbye on an open connection.
            if (SocketTable* now = table.load())
                ++now->sends;
            else
                ++sentWithoutTable;
        });
        std::thread engine([&] {
            std::this_thread::sleep_for(std::chrono::milliseconds(150));
            netStop = true;
            network.join();
            engineEnded = true;
        });
        bool joined = hold ? Present::waitHolding([&] { return engineEnded.load(); }, 50, 5000, nowMs, sleepOneMs, [](unsigned) { })
                           : Present::waitWithin([&] { return engineEnded.load(); }, 50, nowMs, sleepOneMs);
        delete table.exchange(nullptr);
        engine.join();
        return joined;
    };
    int sentWithoutTable = 0;
    expect(!exitRun(false, sentWithoutTable), "the old order gives up at the window");
    expect(sentWithoutTable == 1, "and the network thread's cleanup finds the socket table gone");
    expect(exitRun(true, sentWithoutTable), "the hold waits past the window");
    expect(sentWithoutTable == 0, "and the cleanup sends with the table still there");

    if (failures)
        return 1;
    printf("bounded-wait-test: ok\n");
    return 0;
}
