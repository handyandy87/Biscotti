// Mac checks for EndOfRun.h: what a test app's last loop does each pass once its run is over, and
// when the watch on it speaks up and asks for the menu. Times are seconds, made up.
//   end-of-run-test

#include "EndOfRun.h"

#include <cstdio>
#include <string>

using namespace Media;

namespace {

int failures = 0;

void check(bool ok, const char* what)
{
    printf("%s %s\n", ok ? "  ok  " : "  FAIL", what);
    if (!ok)
        ++failures;
}

using Step = EndOfRun::Step;

// Black for half a second, then nothing drawn however long it waits.
void drawsThenWaits()
{
    printf("drawing\n");
    EndOfRun end(100);
    check(end.next(100, false, false) == Step::Draw, "the first pass draws");
    check(end.next(100.4, false, false) == Step::Draw, "and so does one inside half a second");
    double now = 100.5;
    bool waits = true;
    for (; now < 400; now += 0.016)
        waits = waits && end.next(now, false, false) == Step::Wait;
    check(waits, "after that every pass waits, five minutes of them");
    check(!end.asked(), "and nothing asks for the menu");
}

// B asks for the menu at once, and only once.
void bLeaves()
{
    printf("B\n");
    EndOfRun end(0);
    check(end.next(1, false, true) == Step::AskForMenu, "B asks for the menu");
    check(std::string(end.reason()) == "B pressed", "and says why");
    check(end.next(1.016, false, true) == Step::Wait, "a second B doesn't ask again");
}

// HOME the system answers holds the loop in ProcUI, so the next pass comes late and the HOME is
// forgotten. HOME it doesn't answer asks for the menu after kReleaseWait.
void home()
{
    printf("HOME\n");
    EndOfRun answered(0);
    answered.next(5, true, false);
    // Held in ProcUI through a release and an acquire.
    check(answered.next(9, false, false) == Step::Wait, "a pass after a release and an acquire waits");
    bool waits = true;
    for (double now = 9.016; now < 20; now += 0.016)
        waits = waits && answered.next(now, false, false) == Step::Wait;
    check(waits && !answered.asked(), "and never asks for the menu for the HOME before it");

    EndOfRun unanswered(0);
    double now = 5;
    unanswered.next(now, true, false);
    Step step = Step::Wait;
    for (now += 0.016; now < 5 + EndOfRun::kReleaseWait - 0.02; now += 0.016)
        step = unanswered.next(now, false, false);
    check(step == Step::Wait, "no answer yet inside the release wait");
    for (; step != Step::AskForMenu && now < 10; now += 0.016)
        step = unanswered.next(now, false, false);
    check(step == Step::AskForMenu && now < 5 + EndOfRun::kReleaseWait + 0.05, "HOME with no release asks for the menu");
    check(std::string(unanswered.reason()) == "HOME pressed and no release from the system", "and says why");
    check(unanswered.next(now + 3, true, false) == Step::Wait, "once");
}

// Counts from all three cores and a loop that comes round: nothing to say.
void quiet()
{
    printf("watch, all moving\n");
    EndLook look(0);
    uint32_t counts[EndLook::kCores] = { };
    bool said = false;
    for (double now = 0.1; now < 60; now += 0.1) {
        for (auto& count : counts)
            ++count;
        auto result = look.look(now, now - 0.016, "sleep", counts);
        said = said || !result.line.empty() || result.askForMenu;
    }
    check(!said, "a minute without a line");
}

// Core 1 stops counting while the others go on and the loop stops with it.
void coreStops()
{
    printf("watch, core 1 stops\n");
    EndLook look(0);
    uint32_t counts[EndLook::kCores] = { };
    double now = 0;
    for (; now < 1; now += 0.1) {
        for (auto& count : counts)
            ++count;
        look.look(now, now, "sleep", counts);
    }
    double stopped = now;
    std::string first;
    double firstAt = 0;
    int lines = 0;
    bool asked = false;
    double askedAt = 0;
    for (; now < stopped + 25; now += 0.1) {
        ++counts[0];
        ++counts[2];
        auto result = look.look(now, stopped - 0.1, "draw", counts);
        if (!result.line.empty()) {
            if (!lines) {
                first = result.line;
                firstAt = now;
            }
            ++lines;
        }
        if (result.askForMenu) {
            check(!asked, "asks for the menu only once");
            asked = true;
            askedAt = now;
        }
    }
    printf("        %s\n", first.c_str());
    check(firstAt - stopped >= EndLook::kQuiet - 0.15 && firstAt - stopped < EndLook::kQuiet + 0.15, "a line two seconds in");
    check(first.find("about to draw") != std::string::npos, "naming what the loop was about to do");
    check(first.find("quiet for 0.0, 2.") != std::string::npos && first.find("and 0.0 s") != std::string::npos,
        "and that core 1 is the quiet one");
    check(lines == 3, "then one every ten seconds");
    check(asked && askedAt - stopped >= EndLook::kAskAfter - 0.15 && askedAt - stopped < EndLook::kAskAfter + 0.15,
        "the menu asked for five seconds in");

    // Back again.
    std::string back;
    for (int pass = 0; pass < 3; ++pass) {
        now += 0.1;
        for (auto& count : counts)
            ++count;
        auto result = look.look(now, now, "sleep", counts);
        if (!result.line.empty())
            back = result.line;
    }
    check(back.find("moving again") != std::string::npos, "and a line when everything moves again");
}

// HOME at the end of a run: the loop sits in ProcUI for the whole stay, released, and comes round
// again after the acquire. Cores count or not, as the system lets them. Then the loop stops for
// good after the acquire, and the watch asks at the usual time.
void homeStay(double stay, bool coresCount)
{
    printf("watch, HOME for %.0f s, cores %s\n", stay, coresCount ? "counting" : "stopped");
    EndLook look(0);
    uint32_t counts[EndLook::kCores] = { };
    double now = 0;
    for (; now < 1; now += 0.1) {
        for (auto& count : counts)
            ++count;
        look.look(now, now, "sleep", counts, false, 0);
    }
    double releasedAt = now;
    bool asked = false;
    bool stuckLine = false;
    int releasedLines = 0;
    for (; now < releasedAt + stay; now += 0.1) {
        if (coresCount)
            for (auto& count : counts)
                ++count;
        auto result = look.look(now, releasedAt - 0.016, "call ProcUI", counts, true, 0);
        asked = asked || result.askForMenu;
        stuckLine = stuckLine || result.line.find("last came round") != std::string::npos;
        releasedLines += result.line.find("released") != std::string::npos;
    }
    check(!asked, "the stay never asks for the menu");
    check(!stuckLine, "or reads as stuck");
    check(releasedLines == 1, "one line for the release");

    // The acquire. The loop takes a pass or two to come round, then stops for good.
    auto back = look.look(now, releasedAt - 0.016, "call ProcUI", counts, false, 1);
    check(back.line.find("acquired") != std::string::npos && !back.askForMenu, "a line for the acquire, and no ask");
    now += 0.1;
    double stopped = now;
    double firstAt = -1;
    double askedAt = -1;
    for (; now < stopped + 10; now += 0.1) {
        for (auto& count : counts)
            ++count;
        auto result = look.look(now, stopped, "draw", counts, false, 1);
        if (firstAt < 0 && result.line.find("last came round") != std::string::npos)
            firstAt = now;
        if (result.askForMenu)
            askedAt = now;
    }
    check(firstAt - stopped >= EndLook::kQuiet - 0.15 && firstAt - stopped < EndLook::kQuiet + 0.15,
        "a stall after the acquire gets its line two seconds in");
    check(askedAt - stopped >= EndLook::kAskAfter - 0.15 && askedAt - stopped < EndLook::kAskAfter + 0.15,
        "and asks for the menu five seconds in");
}

// The loop never comes round after the acquire: its clock starts at the acquire, not the release.
void stuckRightAfterAcquire()
{
    printf("watch, stuck from the acquire\n");
    EndLook look(0);
    uint32_t counts[EndLook::kCores] = { };
    double now = 0;
    for (; now < 1; now += 0.1) {
        for (auto& count : counts)
            ++count;
        look.look(now, now, "sleep", counts, false, 0);
    }
    double releasedAt = now;
    for (; now < releasedAt + 30; now += 0.1)
        look.look(now, releasedAt, "call ProcUI", counts, true, 0);
    double acquiredAt = now;
    double askedAt = -1;
    for (; now < acquiredAt + 10; now += 0.1) {
        for (auto& count : counts)
            ++count;
        if (look.look(now, releasedAt, "call ProcUI", counts, false, 1).askForMenu)
            askedAt = now;
    }
    check(askedAt - acquiredAt >= EndLook::kAskAfter - 0.15 && askedAt - acquiredAt < EndLook::kAskAfter + 0.15,
        "asks five seconds after the acquire");
}

// A release and an acquire both between two looks: only the acquire count moved.
void quickHome()
{
    printf("watch, HOME between two looks\n");
    EndLook look(0);
    uint32_t counts[EndLook::kCores] = { };
    for (auto& count : counts)
        ++count;
    look.look(0.1, 0.1, "sleep", counts, false, 0);
    // The loop's last pass was before the release, 4.9 s ago, and the watch just missed the stay.
    auto result = look.look(5.0, 0.1, "call ProcUI", counts, false, 1);
    check(!result.askForMenu, "no ask on the look that sees the acquire");
    bool asked = false;
    for (double now = 5.1; now < 9.9; now += 0.1) {
        for (auto& count : counts)
            ++count;
        asked = asked || look.look(now, 0.1, "call ProcUI", counts, false, 1).askForMenu;
    }
    check(!asked, "or for five seconds after it");
}

// A core whose thread didn't start never reads as quiet.
void coreLeftOut()
{
    printf("watch, core 2 left out\n");
    EndLook look(0);
    look.leaveOut(2);
    uint32_t counts[EndLook::kCores] = { };
    bool said = false;
    for (double now = 0.1; now < 60; now += 0.1) {
        ++counts[0];
        ++counts[1];
        auto result = look.look(now, now - 0.016, "sleep", counts);
        said = said || !result.line.empty() || result.askForMenu;
    }
    check(!said, "a minute without a line");
}

} // namespace

int main()
{
    drawsThenWaits();
    bLeaves();
    home();
    quiet();
    coreStops();
    for (double stay : { 3.0, 10.0, 60.0 }) {
        homeStay(stay, true);
        homeStay(stay, false);
    }
    stuckRightAfterAcquire();
    quickHome();
    coreLeftOut();
    printf(failures ? "%d FAILED\n" : "all passed\n", failures);
    return failures ? 1 : 0;
}
