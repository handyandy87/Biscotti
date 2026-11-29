// Mac checks for CoreLoad.h, the CPU meter's arithmetic, on a fake time base.
//   core-load-test

#include "CoreLoad.h"

#include <cstdio>

using Media::CoreShare;
using Media::IdleCount;

namespace {

int failures = 0;

void check(bool ok, const char* what)
{
    printf("%s %s\n", ok ? "  ok  " : "  FAIL", what);
    if (!ok)
        ++failures;
}

// A time base that the counting loop reads, stepping by the loop's length unless the test holds
// the core for a while.
struct FakeClock {
    uint64_t now { 1000 };

    void loop(IdleCount& idle, uint32_t steps, uint64_t step)
    {
        for (uint32_t index = 0; index < steps; ++index) {
            now += step;
            idle.step(now);
        }
    }
};

IdleCount calibrated(FakeClock& clock, uint64_t step, uint32_t floor = 62)
{
    IdleCount idle(floor);
    clock.loop(idle, IdleCount::kCalibrationSteps + 1, step);
    return idle;
}

void percents()
{
    check(CoreShare::busyPercent(0, 1000) == 100, "no idle is 100% busy");
    check(CoreShare::busyPercent(1000, 1000) == 0, "all idle is 0% busy");
    check(CoreShare::busyPercent(250, 1000) == 75, "a quarter idle is 75% busy");
    check(CoreShare::busyPercent(1005, 1000) == 0, "idle past the interval is 0% busy");
    check(CoreShare::busyPercent(0, 0) < 0, "an empty interval has no percent");
    check(CoreShare::busyPercent(333, 1000) == 67, "percent rounds to the nearest");
    check(CoreShare::busyPercent(0, 0xffffffffull) == 100, "the longest interval doesn't overflow");
}

void calibration()
{
    FakeClock clock;
    IdleCount idle(62);
    clock.loop(idle, IdleCount::kCalibrationSteps - 1, 2);
    check(!idle.calibrated(), "not calibrated before its steps");
    check(idle.idle() == 0, "nothing counted while calibrating");
    clock.loop(idle, 2, 2);
    check(idle.calibrated(), "calibrated after its steps");
    check(idle.shortestStep() == 2, "the shortest step is the loop's");
    check(idle.threshold() == 62, "a short loop gets the floor");

    FakeClock slow;
    IdleCount slowIdle = calibrated(slow, 10);
    check(slowIdle.threshold() == 10 * IdleCount::kStepsPerGap, "a slow loop gets 16 of its steps");

    // A preemption in the middle of calibrating doesn't raise the shortest step.
    FakeClock held;
    IdleCount heldIdle(62);
    held.loop(heldIdle, 100, 3);
    held.now += 50000;
    heldIdle.step(held.now);
    held.loop(heldIdle, IdleCount::kCalibrationSteps, 3);
    check(heldIdle.shortestStep() == 3, "a long gap while calibrating isn't the shortest step");

    // Two reads in the same tick don't make the shortest step 0.
    FakeClock same;
    IdleCount sameIdle(4);
    same.loop(sameIdle, 10, 0);
    same.loop(sameIdle, IdleCount::kCalibrationSteps, 1);
    check(sameIdle.shortestStep() == 1 && sameIdle.threshold() == 16, "a read in the same tick is left out");
}

void idleToBusy()
{
    FakeClock clock;
    IdleCount idle = calibrated(clock, 2);
    CoreShare share;
    check(share.look(idle.idle(), clock.now) < 0, "the first look has nothing to say");

    // All idle: the loop runs the whole interval.
    clock.loop(idle, 50000, 2);
    check(share.look(idle.idle(), clock.now) == 0, "a core the loop has the whole time is 0% busy");

    // Half the interval another thread holds the core, in 1 ms pieces, the other half idle.
    for (int piece = 0; piece < 50; ++piece) {
        clock.now += 62000;
        idle.step(clock.now);
        clock.loop(idle, 31000, 2);
    }
    check(share.look(idle.idle(), clock.now) == 50, "half held, half idle is 50% busy");

    // Interrupts that each take 5 us, every 100 us, are busy too.
    for (int piece = 0; piece < 1000; ++piece) {
        clock.loop(idle, 2945, 2);
        clock.now += 310;
        idle.step(clock.now);
    }
    int busy = share.look(idle.idle(), clock.now);
    check(busy == 5, "short interrupts past the threshold count as busy");

    // Gaps under the threshold, cache misses and the like, stay idle.
    for (int piece = 0; piece < 1000; ++piece) {
        clock.loop(idle, 100, 2);
        clock.now += 40;
        idle.step(clock.now);
    }
    check(share.look(idle.idle(), clock.now) == 0, "gaps under the threshold stay idle");

    // A core the loop never gets.
    clock.now += 620000000;
    idle.step(clock.now);
    check(share.look(idle.idle(), clock.now) == 100, "a core held the whole interval is 100% busy");
}

void wrapped()
{
    FakeClock clock;
    clock.now = 0xfffff000ull;
    IdleCount idle = calibrated(clock, 2);
    CoreShare share;
    share.look(idle.idle(), clock.now);
    // Two looks 3e9 ticks apart, all idle in 60-tick steps, under the threshold: the idle count
    // passes 2^32 between the second and the third.
    clock.loop(idle, 50000000, 60);
    check(share.look(idle.idle(), clock.now) == 0, "an idle interval near 2^32 ticks is 0% busy");
    uint32_t before = idle.idle();
    clock.loop(idle, 50000000, 60);
    check(idle.idle() < before, "the idle count wraps at 2^32");
    check(share.look(idle.idle(), clock.now) == 0, "a wrapped idle count still gives the interval's share");

    // An interval of 2^32 ticks or more may have wrapped more than once, so it has no percent.
    clock.now += 1ull << 32;
    idle.step(clock.now);
    check(share.look(idle.idle(), clock.now) < 0, "an interval of 2^32 ticks has no percent");
    clock.loop(idle, 1000, 2);
    check(share.look(idle.idle(), clock.now) == 0, "the look after one too long gives a share again");

    // The same time twice, or a time base that went back, has no percent.
    check(share.look(idle.idle(), clock.now) < 0, "a zero interval has no percent");
    check(share.look(idle.idle(), clock.now - 10) < 0, "a time that went back has no percent");
}

} // namespace

int main()
{
    percents();
    calibration();
    idleToBusy();
    wrapped();
    printf("%s\n", failures ? "FAILED" : "all passed");
    return failures ? 1 : 0;
}
