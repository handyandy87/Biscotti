// LoopPacing.h: input wakes the loop at once, a due timer wakes it, a still page sleeps long, and
// the mode line shows once per flip.

#include "LoopPacing.h"

#include <cstdio>
#include <string>
#include <vector>

namespace {

int failures = 0;

void expect(bool ok, const char* what)
{
    if (!ok) {
        fprintf(stderr, "loop-pacing-test: FAIL %s\n", what);
        ++failures;
    }
}

void expectText(const std::string& got, const std::string& want, const char* what)
{
    if (got != want) {
        fprintf(stderr, "loop-pacing-test: FAIL %s: got \"%s\", want \"%s\"\n", what, got.c_str(), want.c_str());
        ++failures;
    }
}

using Present::LoopPass;
using Present::LoopPlan;

void plans()
{
    LoopPass still;
    LoopPlan plan = Present::planPass(still, Present::kQuietPasses);
    expect(!plan.paint, "a still page after the quiet passes skips the paint");
    expect(plan.sleepMs == Present::kIdleSleepMs, "and sleeps 100 ms");

    plan = Present::planPass(still, Present::kQuietPasses - 1);
    expect(plan.paint && plan.sleepMs == 33, "before the quiet passes are up it paints at the floor");

    LoopPass input = still;
    input.input = true;
    plan = Present::planPass(input, 99);
    expect(plan.paint && plan.sleepMs == 33, "input paints at the floor at once");

    LoopPass page = still;
    page.pageWantsFrame = true;
    plan = Present::planPass(page, 99);
    expect(plan.paint && plan.sleepMs == 33, "a page that wants a frame paints");

    LoopPass app = still;
    app.appBusy = true;
    expect(Present::planPass(app, 99).paint, "a busy app paints");

    LoopPass gesture = still;
    gesture.input = true;
    gesture.floorMs = 16;
    plan = Present::planPass(gesture, 99);
    expect(plan.paint && plan.sleepMs == 16, "the floor is kept while a finger moves the page");
}

void timers()
{
    LoopPass pass;
    pass.timerMs = 0;
    expect(Present::planPass(pass, 99).paint, "a timer due now wakes");
    pass.timerMs = 33;
    expect(Present::planPass(pass, 99).paint, "a timer due within the floor wakes");
    pass.timerMs = 60;
    LoopPlan plan = Present::planPass(pass, 99);
    expect(!plan.paint && plan.sleepMs == 60, "a timer 60 ms off shortens the sleep to 60");
    pass.timerMs = 5000;
    plan = Present::planPass(pass, 99);
    expect(!plan.paint && plan.sleepMs == Present::kIdleSleepMs, "a timer 5 s off leaves the sleep at 100");
    pass.timerMs = -1;
    expect(Present::planPass(pass, 99).sleepMs == Present::kIdleSleepMs, "no timer known leaves the sleep at 100");
}

void sleeps()
{
    expect(Present::sleepLeft(33, 5.0) == 28, "33 ms floor after 5 ms of work");
    expect(Present::sleepLeft(100, 40.0) == 60, "100 ms after 40 ms");
    expect(Present::sleepLeft(33, 32.5) == 1, "never less than 1");
    expect(Present::sleepLeft(33, 90.0) == 1, "a long pass still yields 1");

    int slept = 0, slices = 0;
    Present::sleepUntilInput(100, [] { return false; }, [&](int ms) { slept += ms; ++slices; });
    expect(slept == 100 && slices == 13, "100 ms sleeps in 8 ms slices that add up");

    slept = slices = 0;
    Present::sleepUntilInput(100, [&] { return slices == 2; }, [&](int ms) { slept += ms; ++slices; });
    expect(slept == 16, "input ends the sleep within one slice");

    slept = 0;
    Present::sleepUntilInput(100, [] { return true; }, [&](int ms) { slept += ms; });
    expect(slept == 0, "input already waiting means no sleep");
}

void pacer()
{
    LoopPass still;
    Present::LoopPacer off(false);
    for (int i = 0; i < 10; ++i) {
        LoopPlan plan = off.next(still, i * 33.0);
        expect(plan.paint && plan.sleepMs == 33, "off paints every pass");
        expect(off.takeLine().empty(), "off logs nothing");
    }

    Present::LoopPacer on(true);
    std::vector<bool> painted;
    std::string flipLine;
    for (int i = 0; i < 6; ++i) {
        painted.push_back(on.next(still, i * 33.0).paint);
        std::string line = on.takeLine();
        if (!line.empty())
            flipLine = line;
    }
    expect(painted[0] && painted[1] && painted[2], "the first quiet passes still paint");
    expect(!painted[3] && !painted[4] && !painted[5], "then it skips");
    expectText(flipLine, "loop: idle: no paint, sleeping up to 100 ms", "the idle line");

    LoopPass input = still;
    input.input = true;
    LoopPlan plan = on.next(input, 3000.0);
    expect(plan.paint && plan.sleepMs == 33, "input in idle paints on the same pass");
    expectText(on.takeLine(), "loop: awake after 3 idle passes, input", "the awake line");

    expect(on.next(still, 3033.0).paint, "after input the quiet count starts again");
    expect(on.takeLine().empty(), "no line without a flip");
}

void flipsAreCounted()
{
    LoopPass still, input;
    input.input = true;
    Present::LoopPacer pacer(true);
    double now = 0;
    int lines = 0;
    std::string last;
    for (int round = 0; round < 6; ++round) {
        for (int i = 0; i < 4; ++i) {
            pacer.next(still, now += 100);
            std::string line = pacer.takeLine();
            if (!line.empty()) {
                ++lines;
                last = line;
            }
        }
        pacer.next(input, now += 100);
        std::string line = pacer.takeLine();
        if (!line.empty()) {
            ++lines;
            last = line;
        }
    }
    expect(lines >= 2 && lines <= 3, "flips inside 2 s share a line");
    expect(last.find("flips since the last line") != std::string::npos, "a skipped flip is counted in the next line");
}

} // namespace

int main()
{
    plans();
    timers();
    sleeps();
    pacer();
    flipsAreCounted();
    if (failures) {
        fprintf(stderr, "loop-pacing-test: %d failures\n", failures);
        return 1;
    }
    printf("loop-pacing-test: ok\n");
    return 0;
}
