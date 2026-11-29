// ParkGate on the Mac: reader threads that wait on the gate make no passes while it's closed, start
// again at open(), and leave for good at quit(). make park-gate-test runs it.

#include "ParkGate.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <thread>

using namespace Present;

static int failures = 0;

#define CHECK(condition)                                                          \
    do {                                                                          \
        if (!(condition)) {                                                       \
            std::printf("%s:%d: failed: %s\n", __FILE__, __LINE__, #condition);   \
            ++failures;                                                           \
        }                                                                         \
    } while (0)

static void sleepMs(int ms)
{
    std::this_thread::sleep_for(std::chrono::milliseconds(ms));
}

// A reader's loop: a pass, then the 1 ms sleep every reader ends its pass with.
struct Loop {
    explicit Loop(ParkGate& gate)
        : gate(gate)
        , thread([this] {
            while (this->gate.wait()) {
                ++passes;
                sleepMs(1);
            }
            left = true;
        })
    {
    }
    ~Loop()
    {
        gate.quit();
        thread.join();
    }

    ParkGate& gate;
    std::atomic<unsigned> passes { 0 };
    std::atomic<bool> left { false };
    std::thread thread;
};

int main()
{
    {
        // Open, it runs.
        ParkGate gate;
        Loop loop(gate);
        sleepMs(30);
        CHECK(loop.passes > 5);
    }
    {
        // Closed, the loop makes no passes at all, however long it's closed. Without the wait on
        // the gate it goes on at the sleep's pace and the count below climbs.
        ParkGate gate;
        Loop loop(gate);
        sleepMs(20);
        gate.close();
        sleepMs(10);
        unsigned atClose = loop.passes;
        sleepMs(100);
        CHECK(loop.passes == atClose);
        auto away = gate.open();
        CHECK(away.was);
        CHECK(away.ms >= 100);
        CHECK(away.passes == 0);
        sleepMs(30);
        CHECK(loop.passes > atClose + 5);
    }
    {
        // A second close and a second open say nothing.
        ParkGate gate;
        gate.close();
        gate.close();
        CHECK(gate.open().was);
        CHECK(!gate.open().was);
    }
    {
        // quit() frees a loop that's parked, and wait() answers false from then on.
        ParkGate gate;
        Loop loop(gate);
        gate.close();
        sleepMs(30);
        CHECK(!loop.left);
        gate.quit();
        sleepMs(30);
        CHECK(loop.left);
        CHECK(!gate.wait());
    }
    {
        // Parking off keeps the old polling and counts the passes made while closed.
        ParkGate gate(false);
        Loop loop(gate);
        sleepMs(10);
        gate.close();
        sleepMs(100);
        auto away = gate.open();
        CHECK(away.was);
        CHECK(away.passes > 20);
        CHECK(!gate.parking());
    }
    {
        // Several threads share one gate, the way the Wii Remote's three threads do.
        ParkGate gate;
        Loop a(gate);
        Loop b(gate);
        Loop c(gate);
        sleepMs(10);
        gate.close();
        sleepMs(10);
        unsigned total = a.passes + b.passes + c.passes;
        sleepMs(60);
        CHECK(a.passes + b.passes + c.passes == total);
        gate.open();
        sleepMs(30);
        CHECK(a.passes > 0 && b.passes > 0 && c.passes > 0);
        CHECK(a.passes + b.passes + c.passes > total + 15);
    }
    {
        // reset() starts a gate over: closed, parking back on, nothing counted.
        ParkGate gate(false);
        gate.reset(false, true);
        CHECK(gate.parking());
        Loop loop(gate);
        sleepMs(30);
        CHECK(loop.passes == 0);
        CHECK(gate.open().was);
        sleepMs(20);
        CHECK(loop.passes > 0);
    }
    {
        CHECK(parkWanted(nullptr));
        CHECK(parkWanted(""));
        CHECK(parkWanted("1"));
        CHECK(!parkWanted("0"));
        CHECK(!parkWanted("off"));
    }
    if (failures)
        std::printf("park-gate-test: %d failed\n", failures);
    else
        std::printf("park-gate-test: ok\n");
    return failures ? 1 : 0;
}
