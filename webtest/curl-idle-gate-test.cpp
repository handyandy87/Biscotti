// Checks what the curl thread sleeps on while it has nothing to do: it makes no passes while idle, a
// wake between the ticket and the sleep isn't lost, and a stop frees it. Also that its line says how
// many WebSocket streams are open, and that a stream thread of its own, polling its sockets, serves
// data that arrives while the gate sleeps.
//
//   curl-idle-gate-test
//
// Exits 1 on any failure.

#include "CurlIdleGateWiiU.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <deque>
#include <string>
#include <thread>

using namespace WebCore;

namespace {

unsigned failures = 0;

void check(bool ok, const char* what)
{
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", what);
        ++failures;
    }
}

void sleepMs(int ms)
{
    std::this_thread::sleep_for(std::chrono::milliseconds(ms));
}

// The scheduler's loop, with a queue of tasks where the requests are. A pass with nothing to run
// sleeps on the gate, or with the gate off polls for 10 ms the way the thread did.
struct Worker {
    explicit Worker(bool useGate)
        : useGate(useGate)
        , thread([this] { run(); })
    {
    }

    ~Worker()
    {
        stop();
        thread.join();
    }

    void queue()
    {
        {
            std::lock_guard<std::mutex> locker(lock);
            ++queued;
        }
        gate.wake();
    }

    void stop()
    {
        {
            std::lock_guard<std::mutex> locker(lock);
            running = false;
        }
        gate.wake();
    }

    void run()
    {
        while (true) {
            unsigned ticket = gate.ticket();
            {
                std::lock_guard<std::mutex> locker(lock);
                if (!running)
                    break;
                done += queued;
                queued = 0;
                ++passes;
            }
            bool idle;
            {
                std::lock_guard<std::mutex> locker(lock);
                idle = !queued;
            }
            if (useGate && idle)
                gate.sleepSince(ticket);
            else {
                gate.busyPoll();
                sleepMs(10);
            }
        }
    }

    bool useGate;
    CurlIdleGate gate;
    std::mutex lock;
    bool running { true };
    unsigned queued { 0 };
    std::atomic<unsigned> done { 0 };
    std::atomic<unsigned> passes { 0 };
    std::thread thread;
};

} // namespace

int main()
{
    {
        // Idle, the thread makes no passes after its first, however long it's idle.
        Worker worker(true);
        sleepMs(30);
        unsigned before = worker.passes;
        sleepMs(200);
        check(worker.passes == before && before <= 2, "an idle thread makes no passes");
    }
    {
        // Without the gate it polls, which is the 100 passes a second this replaces.
        Worker worker(false);
        sleepMs(30);
        unsigned before = worker.passes;
        sleepMs(200);
        check(worker.passes >= before + 10, "polling makes a pass every 10 ms");
    }
    {
        // Work queued while it sleeps starts at once, not at the next poll.
        Worker worker(true);
        sleepMs(30);
        auto start = std::chrono::steady_clock::now();
        worker.queue();
        while (worker.done < 1 && std::chrono::steady_clock::now() - start < std::chrono::seconds(2))
            sleepMs(1);
        auto took = std::chrono::steady_clock::now() - start;
        check(worker.done == 1, "queued work is run");
        check(took < std::chrono::milliseconds(8), "and starts without waiting for a poll");
        sleepMs(30);
        unsigned before = worker.passes;
        sleepMs(100);
        check(worker.passes == before, "then it sleeps again");
    }
    {
        // A wake between the ticket and the sleep isn't lost.
        CurlIdleGate gate;
        unsigned ticket = gate.ticket();
        gate.wake();
        std::atomic<bool> returned { false };
        std::thread sleeper([&] {
            gate.sleepSince(ticket);
            returned = true;
        });
        sleepMs(30);
        check(returned, "a wake after the ticket makes the sleep return at once");
        sleeper.join();
    }
    {
        // Many wakes from other threads, each answered: none is lost.
        Worker worker(true);
        std::thread other([&] {
            for (int i = 0; i < 500; ++i) {
                worker.queue();
                if (i % 7 == 0)
                    std::this_thread::yield();
            }
        });
        other.join();
        auto start = std::chrono::steady_clock::now();
        while (worker.done < 500 && std::chrono::steady_clock::now() - start < std::chrono::seconds(2))
            sleepMs(1);
        check(worker.done == 500, "every queued task runs");
    }
    {
        // A stop frees a sleeping thread, and the destructor's join comes back.
        auto start = std::chrono::steady_clock::now();
        {
            Worker worker(true);
            sleepMs(30);
        }
        check(std::chrono::steady_clock::now() - start < std::chrono::milliseconds(500), "a stop frees a sleeping thread");
    }
    {
        // The line: nothing for ten seconds, and nothing when nothing was counted.
        CurlIdleGate gate;
        check(gate.takeLine().empty(), "no line at the start");
        gate.busyPoll();
        check(gate.takeLine().empty(), "no line inside the window");
    }
    {
        // The line counts the open streams, and a gate that has counted nothing says nothing.
        CurlIdleGate gate(0);
        check(gate.takeLine(2).empty(), "no line at the start, whatever the stream count");
        gate.busyPoll();
        std::string line = gate.takeLine(3);
        check(line.find("1 polls while busy, 3 streams open\n") != std::string::npos, "the line says 3 streams open");
        check(gate.takeLine(3).empty(), "and starts over");
        CurlIdleGate quiet(0);
        quiet.takeLine();
        quiet.busyPoll();
        check(quiet.takeLine().find(", 0 streams open\n") != std::string::npos, "no count given says 0 streams open");
    }
    {
        // Data for a stream arrives while the HTTP thread sleeps on the gate. The stream thread
        // polls its sockets on its own, so it's served within a poll, and the gate's thread
        // makes no pass for it.
        Worker http(true);
        std::atomic<bool> running { true };
        std::atomic<bool> arrived { false };
        std::atomic<bool> served { false };
        std::thread stream([&] {
            while (running) {
                if (arrived.exchange(false))
                    served = true;
                sleepMs(20);
            }
        });
        sleepMs(60);
        unsigned before = http.passes;
        auto start = std::chrono::steady_clock::now();
        arrived = true;
        while (!served && std::chrono::steady_clock::now() - start < std::chrono::seconds(2))
            sleepMs(1);
        auto took = std::chrono::steady_clock::now() - start;
        running = false;
        stream.join();
        check(served, "data for a stream is served while the gate sleeps");
        check(took < std::chrono::milliseconds(60), "within a poll or two of the stream thread");
        check(http.passes == before, "and the sleeping thread stays asleep");
    }
    if (failures) {
        std::fprintf(stderr, "%u failed\n", failures);
        return 1;
    }
    std::printf("curl-idle-gate-test: ok\n");
    return 0;
}
