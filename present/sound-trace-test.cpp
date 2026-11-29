// Mac checks for SoundTrace.h: the clip check sees a write at either end and nothing in between, the
// peak, the holds the alarm keeps, one writer and one reader on them at once (sound-trace-tsan runs
// it under ThreadSanitizer), and the walk up a made-up stack.

#include "SoundTrace.h"

#include <atomic>
#include <cstdio>
#include <map>
#include <thread>

using namespace Present::SoundTrace;

static int failures = 0;

#define CHECK(condition)                                                    \
    do {                                                                    \
        if (!(condition)) {                                                 \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #condition); \
            ++failures;                                                     \
        }                                                                   \
    } while (0)

int main()
{
    int16_t samples[1000];
    for (int index = 0; index < 1000; ++index)
        samples[index] = static_cast<int16_t>(index * 37 - 18000);
    uint32_t loaded = check(samples, 1000);
    samples[500] = 0;
    CHECK(check(samples, 1000) == loaded);
    samples[3] = 1;
    CHECK(check(samples, 1000) != loaded);
    samples[3] = static_cast<int16_t>(3 * 37 - 18000);
    CHECK(check(samples, 1000) == loaded);
    samples[990] = 7;
    CHECK(check(samples, 1000) != loaded);
    // A clip shorter than the two ends together is checked once through.
    CHECK(check(samples, 10) != check(samples, 9));
    CHECK(peak(samples, 1000) == 999 * 37 - 18000);

    Holds holds;
    CHECK(!holds.tick(1000, 8000));
    CHECK(!holds.tick(2000, 8000));
    CHECK(holds.tick(14000, 8000));
    holds.pending().where = 0x02001234;
    holds.keep(holds.pending());
    auto taken = holds.take();
    CHECK(taken.size() == 1 && taken[0].micros == 12000 && taken[0].at == 14000 && taken[0].where == 0x02001234);
    CHECK(holds.take().empty());
    // Past the ring the newest are dropped and counted, until the reader takes the ring.
    uint32_t now = 14000;
    for (int hold = 0; hold < 20; ++hold) {
        now += 9000 + hold;
        CHECK(holds.tick(now, 8000));
        holds.keep(holds.pending());
    }
    taken = holds.take();
    CHECK(taken.size() == Holds::kKept && taken.front().micros == 9000 && taken.back().micros == 9015);
    CHECK(holds.dropped() == 4);
    CHECK(holds.tick(now + 9100, 8000));
    holds.keep(holds.pending());
    taken = holds.take();
    CHECK(taken.size() == 1 && taken[0].micros == 9100);
    // Across the 32-bit wrap.
    CHECK(!holds.tick(0xffffff00u, 0xffffffffu));
    CHECK(holds.tick(0x00002000u, 8000));
    CHECK(holds.pending().micros == 0x2100);

    // A stack: 0x1000 -> 0x1040 -> 0x1100 -> 0x1100 (stops, not above), return addresses after each.
    std::map<uint32_t, uint32_t> memory { { 0x1000, 0x1040 }, { 0x1044, 0x02000100 }, { 0x1040, 0x1100 }, { 0x1104, 0x02000200 },
        { 0x1100, 0x1100 } };
    auto read = [&](uint32_t address, uint32_t& word) {
        auto found = memory.find(address);
        if (found == memory.end())
            return false;
        word = found->second;
        return true;
    };
    uint32_t callers[4] { };
    CHECK(walk(0x1000, read, callers, 4) == 2 && callers[0] == 0x02000100 && callers[1] == 0x02000200);
    CHECK(walk(0x1004, read, callers, 4) == 0);
    CHECK(walk(0x1000, read, callers, 1) == 1);

    // One writer and one reader at once: every hold taken is whole and in order, and every one
    // written is taken or counted as dropped.
    Holds shared;
    constexpr uint32_t kWrites = 200000;
    std::atomic<bool> writing { true };
    std::thread writer([&] {
        for (uint32_t index = 1; index <= kWrites; ++index) {
            Hold hold { index, index * 2, index * 3, index * 5, { index, index, index, index } };
            shared.keep(hold);
        }
        writing = false;
    });
    uint32_t seen = 0;
    uint32_t last = 0;
    bool whole = true;
    bool ordered = true;
    auto drain = [&] {
        for (const Hold& hold : shared.take()) {
            whole = whole && hold.at == hold.micros * 2 && hold.where == hold.micros * 3 && hold.lr == hold.micros * 5
                && hold.callers[3] == hold.micros;
            ordered = ordered && hold.micros > last;
            last = hold.micros;
            ++seen;
        }
    };
    while (writing)
        drain();
    writer.join();
    drain();
    CHECK(whole);
    CHECK(ordered);
    CHECK(seen + shared.dropped() == kWrites);

    if (failures) {
        fprintf(stderr, "sound-trace-test: %d failed\n", failures);
        return 1;
    }
    printf("sound-trace-test: all passed\n");
    return 0;
}
