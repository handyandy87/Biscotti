// HeartbeatBoard on the Mac with a fake clock: the switches, slots coming and going, each core's
// line, a core whose beat is late and a thread that stopped (said once by the first core, again
// after kRepeatMs, and once when it's back), a counted thread, the background, a full board, and a time stored after
// the watch read its clock. Threads add, loop and mark while three watchers run, under the address
// and undefined behavior sanitizers.
// make heartbeat-test runs it.

#include "HeartbeatBoard.h"

#include <atomic>
#include <cstdio>
#include <string>
#include <thread>
#include <vector>

using namespace Present;
using namespace HeartbeatTuning;

static int failures = 0;

#define CHECK(condition)                                                          \
    do {                                                                          \
        if (!(condition)) {                                                       \
            std::printf("%s:%d: failed: %s\n", __FILE__, __LINE__, #condition);   \
            ++failures;                                                           \
        }                                                                         \
    } while (0)

static bool has(const std::string& text, const char* part) { return text.find(part) != std::string::npos; }

static std::vector<std::string> watch(HeartbeatBoard& board, int core, uint32_t now, int* fresh = nullptr)
{
    std::vector<std::string> lines;
    int count = board.watch(core, now, [&](const char* line) { lines.push_back(line); });
    if (fresh)
        *fresh = count;
    return lines;
}

static std::string line(HeartbeatBoard& board, int core, uint32_t now)
{
    char text[400];
    board.line(core, now, text, sizeof text);
    return text;
}

static void beatAll(HeartbeatBoard& board, uint32_t now)
{
    for (int core = 0; core < kCores; ++core)
        board.beat(core, now);
}

static void switches()
{
    HeartbeatConfig config;
    CHECK(config.enabled && config.everyMs == kEveryMs && config.lateMs == kLateMs);
    CHECK(config.set("HEARTBEAT", "0") && !config.enabled);
    CHECK(config.set("HEARTBEAT", "1") && config.enabled);
    CHECK(!config.set("HEARTBEAT", "yes") && config.enabled);
    CHECK(config.set("HEARTBEAT_MS", "500") && config.everyMs == 500);
    CHECK(!config.set("HEARTBEAT_MS", "50") && config.everyMs == 500);
    CHECK(!config.set("HEARTBEAT_MS", "") && !config.set("HEARTBEAT_MS", "12x"));
    CHECK(config.set("HEARTBEAT_LATE_MS", "2000") && config.lateMs == 2000);
    CHECK(!config.set("HEARTBEAT_LATE_MS", "100"));
    CHECK(!config.set("HEARTBEAT_OTHER", "1"));
    CHECK(config.mainStallMs == kMainStallMs && config.engineStallMs == kEngineStallMs);
    CHECK(config.set("HEARTBEAT_MAIN_STALL_MS", "5000") && config.mainStallMs == 5000);
    CHECK(config.set("HEARTBEAT_ENGINE_STALL_MS", "20000") && config.engineStallMs == 20000);
    CHECK(!config.set("HEARTBEAT_ENGINE_STALL_MS", "100") && config.engineStallMs == 20000);
}

static void lines()
{
    HeartbeatBoard board;
    int input = 0, mainThread = 0, info = 0;
    CHECK(board.add("Wiimote input", &input, 2000, 1, 1000) == 0);
    CHECK(board.add("wiimotetest main", &mainThread, 2000, 1, 1000) == 1);
    CHECK(board.add("Wiimote info", &info, 3000, 2, 1000) == 2);
    CHECK(board.find(&info) == 2 && board.find(&failures) == -1);
    beatAll(board, 1000);
    for (int pass = 0; pass < 3; ++pass)
        board.loop(0, 1, 1005 + pass);
    board.at(0, 1, "KPADReadEx", 1010);
    board.at(1, 1, "draw", 1004);
    std::string one = line(board, 1, 1012);
    CHECK(has(one, "heartbeat core 1, beat 1: Wiimote input 3 passes, in KPADReadEx 2 ms; wiimotetest main 0 passes, in draw 8 ms"));
    CHECK(!has(one, "Wiimote info"));
    CHECK(has(line(board, 0, 1012), "heartbeat core 0, beat 1: none of the app's threads seen here"));
    // A thread that moved core shows on the new one.
    board.loop(2, 0, 1020);
    CHECK(has(line(board, 0, 1021), "Wiimote info 1 passes, in loop 1 ms"));
    CHECK(!has(line(board, 2, 1021), "Wiimote info"));
    // A mark put back after a call.
    const char* was;
    uint32_t since;
    board.current(0, was, since);
    board.at(0, 1, "WPADProbe", 1030);
    CHECK(has(line(board, 1, 1031), "in WPADProbe 1 ms"));
    board.putBack(0, was, since);
    CHECK(has(line(board, 1, 1031), "in KPADReadEx 21 ms"));
    // Nothing to say while everything runs.
    CHECK(watch(board, 2, 1031).empty());
    board.remove(1);
    CHECK(board.find(&mainThread) == -1 && !has(line(board, 1, 1031), "wiimotetest main"));
    CHECK(board.add("tone", &mainThread, 2500, 2, 1031) == 1);
    // A long line stops at the buffer's end.
    char small[40];
    board.line(1, 1031, small, sizeof small);
    CHECK(std::string(small).size() == sizeof small - 1);
}

static void stoppedThread()
{
    HeartbeatBoard board;
    int input = 0;
    board.add("Wiimote input", &input, 2000, 1, 0);
    uint32_t now = 0;
    for (; now <= 1000; now += 5) {
        board.loop(0, 1, now);
        if (!(now % 1000))
            beatAll(board, now);
    }
    board.at(0, 1, "WPADControlMotor", 1000);
    // Core 1 still beats, the thread doesn't loop.
    beatAll(board, 2000);
    CHECK(watch(board, 0, 2000).empty());
    beatAll(board, 3001);
    int fresh = 0;
    std::vector<std::string> said = watch(board, 0, 3001, &fresh);
    CHECK(fresh == 1 && said.size() == 1);
    CHECK(!said.empty() && has(said[0], "watchdog from core 0: Wiimote input on core 1 stopped 2001 ms ago after 201 passes, in WPADControlMotor for 2001 ms"));
    // The other cores leave it to the first.
    CHECK(watch(board, 2, 3001).empty());
    CHECK(watch(board, 0, 4000).empty());
    beatAll(board, 3001 + kRepeatMs);
    said = watch(board, 2, 3001 + kRepeatMs, &fresh);
    CHECK(said.size() == 1 && fresh == 0 && has(said[0], "watchdog from core 2: Wiimote input on core 1 stopped"));
    board.loop(0, 1, 3001 + kRepeatMs + 10);
    said = watch(board, 0, 3001 + kRepeatMs + 11);
    CHECK(said.size() == 1 && has(said[0], "watchdog from core 0: Wiimote input runs again, 202 passes"));
    CHECK(watch(board, 0, 3001 + kRepeatMs + 12).empty());
}

// A counted slot: the thread only adds to its count, and the watch keeps the time it moved.
static void countedThread()
{
    HeartbeatBoard board;
    int engine = 0;
    int slot = board.add("Engine", &engine, 10000, 1, 0, true);
    std::atomic<uint32_t>* count = board.count(slot);
    HeartbeatBoard other;
    CHECK(count && !other.count(other.add("plain", &failures, 1000, 0, 0)));
    if (!count)
        return;
    for (uint32_t now = 1000; now <= 5000; now += 1000) {
        count->store(count->load() + 30);
        beatAll(board, now);
        CHECK(watch(board, 0, now).empty());
    }
    // 150 passes by 5 s, then none: stuck 10 s after the watch last saw the count move.
    for (uint32_t now = 6000; now <= 15000; now += 1000) {
        beatAll(board, now);
        CHECK(watch(board, 0, now).empty());
    }
    beatAll(board, 15001);
    int fresh = 0;
    std::vector<std::string> said = watch(board, 0, 15001, &fresh);
    CHECK(fresh == 1 && said.size() == 1);
    CHECK(!said.empty() && said[0] == "watchdog from core 0: Engine on core 1 stopped 10001 ms ago after 150 passes");
    count->store(count->load() + 1);
    beatAll(board, 16000);
    said = watch(board, 2, 16000);
    CHECK(said.size() == 1 && has(said[0], "watchdog from core 2: Engine runs again, 151 passes"));
    board.remove(slot);
    CHECK(!board.count(slot));
}

static void lateCore()
{
    HeartbeatBoard board;
    int input = 0, pump = 0;
    // Longer than the core's limit, so the core's line comes first.
    board.add("Wiimote input", &input, 5000, 1, 0);
    board.add("Wiimote speaker", &pump, 1000, 0, 0);
    beatAll(board, 0);
    board.at(0, 1, "KPADReadEx", 500);
    // Cores 0 and 2 go on, core 1 stops at 0.
    for (uint32_t now = 1000; now <= 3000; now += 1000) {
        board.beat(0, now);
        board.beat(2, now);
        board.loop(1, 0, now);
    }
    CHECK(watch(board, 2, 3000).empty());
    board.beat(0, 3001);
    board.beat(2, 3001);
    board.loop(1, 0, 3001);
    int fresh = 0;
    std::vector<std::string> said = watch(board, 2, 3001, &fresh);
    // The core's line names its thread, and the thread gets no line of its own.
    CHECK(fresh == 1 && said.size() == 1);
    CHECK(!said.empty() && has(said[0], "watchdog from core 2: core 1's heartbeat is 3001 ms late, after beat 1, its threads: Wiimote input in KPADReadEx for 2501 ms after 0 passes"));
    CHECK(watch(board, 0, 3001).empty());
    board.beat(1, 3500);
    board.loop(0, 1, 3500);
    said = watch(board, 0, 3501);
    CHECK(said.size() == 1 && has(said[0], "watchdog from core 0: core 1 beats again"));
    // A core whose thread stopped on purpose isn't late.
    board.quiet(1);
    board.beat(0, 9000);
    board.beat(2, 9000);
    board.loop(0, 0, 9000);
    board.loop(1, 0, 9000);
    CHECK(watch(board, 2, 9000).empty());
}

static void background()
{
    HeartbeatBoard board;
    int input = 0;
    board.add("Wiimote input", &input, 2000, 1, 0);
    beatAll(board, 0);
    board.setForeground(false, 100);
    CHECK(!board.foreground());
    board.beat(2, 60000);
    CHECK(watch(board, 2, 60000).empty());
    // Back from HOME, every clock starts over.
    board.setForeground(true, 60000);
    board.beat(2, 61000);
    CHECK(watch(board, 2, 61000).empty());
    board.beat(2, 63001);
    std::vector<std::string> said = watch(board, 2, 63001);
    CHECK(said.size() == 2);
}

static void edges()
{
    HeartbeatBoard board;
    int owners[kSlots + 1];
    for (int index = 0; index < kSlots; ++index)
        CHECK(board.add("thread", &owners[index], 1000, 0, 0) == index);
    CHECK(board.add("one too many", &owners[kSlots], 1000, 0, 0) == -1);
    // Out of range does nothing.
    board.loop(-1, 0, 0);
    board.at(kSlots, 0, "x", 0);
    board.remove(-1);
    board.beat(3, 0);
    // A loop stored after the watch read its clock is no age at all.
    beatAll(board, 5000);
    for (int index = 0; index < kSlots; ++index)
        board.loop(index, 0, 5000);
    CHECK(watch(board, 1, 4990).empty());
    // The clock wraps.
    HeartbeatBoard wrapping;
    int input = 0;
    wrapping.add("Wiimote input", &input, 2000, 1, 0xfffffc18);
    wrapping.loop(0, 1, 0xfffffc18);
    beatAll(wrapping, 0xfffffc18);
    beatAll(wrapping, 500);
    CHECK(watch(wrapping, 0, 500).empty());
    beatAll(wrapping, 1100);
    CHECK(watch(wrapping, 0, 1100).size() == 1);
}

// Threads add, loop, mark and leave while each core's watcher runs, for the sanitizers.
static void together()
{
    HeartbeatBoard board;
    std::atomic<bool> done { false };
    std::atomic<uint32_t> clock { 0 };
    std::vector<std::thread> threads;
    for (int core = 0; core < kCores; ++core) {
        threads.emplace_back([&, core] {
            char text[400];
            while (!done.load()) {
                uint32_t now = clock.load();
                board.beat(core, now);
                board.line(core, now, text, sizeof text);
                board.watch(core, now, [](const char*) { });
                std::this_thread::yield();
            }
        });
    }
    for (int worker = 0; worker < 6; ++worker) {
        threads.emplace_back([&, worker] {
            int owner = 0;
            for (int round = 0; round < 200; ++round) {
                int slot = board.add("worker", &owner, 50, worker % kCores, clock.load());
                for (int pass = 0; pass < 20; ++pass) {
                    board.loop(slot, worker % kCores, clock.fetch_add(1));
                    board.at(slot, worker % kCores, "call", clock.load());
                }
                board.remove(slot);
            }
        });
    }
    for (size_t index = kCores; index < threads.size(); ++index)
        threads[index].join();
    done.store(true);
    for (int core = 0; core < kCores; ++core)
        threads[static_cast<size_t>(core)].join();
    for (int index = 0; index < kSlots; ++index)
        CHECK(board.add("left", &failures, 10, 0, 0) == index);
}

int main()
{
    switches();
    lines();
    stoppedThread();
    countedThread();
    lateCore();
    background();
    edges();
    together();
    if (failures) {
        std::printf("heartbeat-test: %d failed\n", failures);
        return 1;
    }
    std::printf("heartbeat-test: passed\n");
    return 0;
}
