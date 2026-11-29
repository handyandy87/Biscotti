// Mac checks for LoadBudget, the 8 loads WebResourceLoadScheduler runs at once across every host.
// A small scheduler below routes loads the way the engine's does: HTTP loads through the budget with
// a per-host limit, sync XHR straight out, and the non-HTTP host outside the count. scheduleLoad
// starts loads as they arrive the way the engine's does, and serve() stands in for its timer.
//   load-budget-test

#include "LoadBudget.h"

#include <cstdio>
#include <map>
#include <string>
#include <vector>

using Biscotti::LoadBudget;

namespace {

int failures = 0;

void check(bool ok, const char* what)
{
    printf("%s %s\n", ok ? "  ok  " : "  FAIL", what);
    if (!ok)
        ++failures;
}

enum Priority { VeryLow, Low, Medium, High, VeryHigh };

struct Load {
    std::string host;
    int priority { Medium };
    bool http { true };
};

// The engine's routing around the budget, with loads as numbers.
struct Scheduler {
    LoadBudget<int> budget;
    unsigned perHost { 8 };
    std::map<int, Load> loads;
    std::map<std::string, unsigned> hostRunning;
    std::vector<int> started;
    std::vector<int> outside;

    bool canStart(int id)
    {
        auto& load = loads[id];
        unsigned running = hostRunning[load.host];
        if (load.priority == VeryLow && running)
            return false;
        return running < perHost;
    }

    void schedule(int id, Load load)
    {
        loads[id] = load;
        if (!load.http) {
            outside.push_back(id);
            return;
        }
        budget.wait(id, load.priority);
    }

    bool hostHasRequests(const std::string& host)
    {
        if (hostRunning[host])
            return true;
        for (auto& [id, load] : loads) {
            if (load.host == host && budget.isWaiting(id))
                return true;
        }
        return false;
    }

    // What WebResourceLoadScheduler::scheduleLoad does with a new load: a higher priority than Low
    // serves every load at its priority or above, a host's first Low load starts on its own, and
    // the rest wait for the timer.
    void scheduleLoad(int id, Load load)
    {
        bool hadRequests = load.http && hostHasRequests(load.host);
        schedule(id, load);
        if (!load.http)
            return;
        if (load.priority > Low)
            serve(load.priority);
        else if (load.priority == Low && !hadRequests)
            budget.serveOne(id, [&](int other) { return canStart(other); }, [&](int other) {
                ++hostRunning[loads[other].host];
                started.push_back(other);
            });
    }

    // What WebResourceLoadScheduler::loadResourceSynchronously does: straight to the network.
    void loadSynchronously(int id) { outside.push_back(id); }

    unsigned serve(int minimumPriority = VeryLow)
    {
        return budget.serve(minimumPriority, [&](int id) { return canStart(id); }, [&](int id) {
            ++hostRunning[loads[id].host];
            started.push_back(id);
        });
    }

    // finishNetworkLoad and a failed or canceled load all end in the scheduler's remove.
    void remove(int id)
    {
        if (budget.release(id))
            --hostRunning[loads[id].host];
        serve();
    }
};

bool startedAre(const Scheduler& scheduler, std::vector<int> expected)
{
    return scheduler.started == expected;
}

void arrivalOrder()
{
    Scheduler s;
    for (int id = 1; id <= 12; ++id)
        s.schedule(id, { id % 3 == 0 ? "c.example" : id % 2 ? "a.example" : "b.example" });
    check(s.serve() == 8, "8 of 12 loads start");
    check(startedAre(s, { 1, 2, 3, 4, 5, 6, 7, 8 }), "the first 8 to arrive start, whatever their host");
    check(s.budget.running() == 8 && s.budget.waiting() == 4, "8 running, 4 waiting");
    check(s.serve() == 0, "nothing more starts while all 8 slots are taken");
}

void slotHandoff()
{
    Scheduler s;
    for (int id = 1; id <= 8; ++id)
        s.schedule(id, { "a.example" });
    s.serve();
    s.schedule(9, { "b.example" });
    s.schedule(10, { "a.example" });
    s.schedule(11, { "c.example" });
    s.started.clear();
    s.remove(3);
    check(startedAre(s, { 9 }), "a load that ends hands its slot to the oldest waiting one, on another host");
    s.remove(1);
    check(startedAre(s, { 9, 10 }), "the next ending hands it to the next oldest");
    check(s.budget.running() == 8, "still 8 running");
}

void priorities()
{
    Scheduler s;
    for (int id = 1; id <= 8; ++id)
        s.schedule(id, { "a.example" });
    s.serve();
    s.schedule(9, { "b.example", Low });
    s.schedule(10, { "c.example", VeryHigh });
    s.schedule(11, { "b.example", Low });
    s.started.clear();
    s.remove(2);
    check(startedAre(s, { 10 }), "a higher priority goes ahead of an older lower one");
    s.remove(4);
    check(startedAre(s, { 10, 9 }), "then the oldest of the rest");

    Scheduler m;
    m.schedule(1, { "a.example", Low });
    m.schedule(2, { "b.example", High });
    check(m.serve(Medium) == 1 && startedAre(m, { 2 }), "loads under the minimum priority stay in line");
    check(m.budget.isWaiting(1), "and keep their place");
}

void hostLimit()
{
    Scheduler s;
    s.perHost = 2;
    for (int id = 1; id <= 4; ++id)
        s.schedule(id, { "a.example" });
    s.schedule(5, { "b.example" });
    s.schedule(6, { "a.example", VeryLow });
    s.schedule(7, { "c.example", VeryLow });
    s.serve();
    check(startedAre(s, { 1, 2, 5, 7 }), "a host at its own limit holds its loads and the rest go past");
    check(!s.budget.isRunning(6), "a lowest-priority load waits while its host has anything running");
    s.started.clear();
    s.remove(1);
    check(startedAre(s, { 3 }), "the held host's oldest load goes first once it has room");
}

void outsideTheCount()
{
    Scheduler s;
    for (int id = 1; id <= 9; ++id)
        s.schedule(id, { "a.example" });
    s.serve();
    s.loadSynchronously(20);
    s.schedule(21, { "", Medium, false });
    check(s.budget.running() == 8, "sync XHR and non-HTTP loads don't take a slot");
    check(s.outside.size() == 2 && s.outside[0] == 20 && s.outside[1] == 21, "and don't wait for one");
    check(s.budget.waiting() == 1, "the ninth HTTP load still waits");
}

void endingFreesSlot()
{
    Scheduler s;
    for (int id = 1; id <= 11; ++id)
        s.schedule(id, { "a.example" });
    s.serve();
    s.started.clear();
    s.remove(5);
    check(startedAre(s, { 9 }), "a load that finishes frees its slot");
    s.remove(6);
    check(startedAre(s, { 9, 10 }), "a load that fails frees its slot the same way");
    check(!s.budget.release(11) && !s.budget.isWaiting(11), "a waiting load that's canceled leaves the line");
    check(s.budget.running() == 8 && s.budget.waiting() == 0, "and frees no slot, since it held none");
    check(!s.budget.release(99), "a load the budget never saw is ignored");
}

void startEndsLoad()
{
    // A load can end inside its own start, a cache hit or a blocked URL, and one start can queue more.
    LoadBudget<int> budget(2);
    for (int id = 1; id <= 4; ++id)
        budget.wait(id, Medium);
    std::vector<int> started;
    budget.serve(VeryLow, [](int) { return true; }, [&](int id) {
        started.push_back(id);
        if (id == 1)
            budget.release(id);
        if (id == 2)
            budget.wait(5, VeryHigh);
    });
    check(started == std::vector<int>({ 1, 2, 5 }), "a load that ends in its start frees its slot at once");
    check(budget.running() == 2 && budget.waiting() == 2, "and serve fills it");
}

void limitAtRuntime()
{
    Scheduler s;
    for (int id = 1; id <= 12; ++id)
        s.schedule(id, { "a.example" });
    s.perHost = 100;
    s.serve();
    s.budget.setLimit(4);
    s.started.clear();
    s.remove(1);
    s.remove(2);
    s.remove(3);
    check(s.started.empty() && s.budget.running() == 5, "a lower limit starts nothing until enough loads end");
    s.remove(4);
    s.remove(5);
    check(startedAre(s, { 9 }) && s.budget.running() == 4, "then keeps to the new limit");
    s.budget.setLimit(6);
    s.serve();
    check(startedAre(s, { 9, 10, 11 }) && s.budget.running() == 6, "a higher one takes effect on the next serve");
    s.budget.setLimit(0);
    s.serve();
    check(s.budget.running() == 7 && !s.budget.waiting(), "0 lets every load run");
}

void newHostFirstLoad()
{
    // A page's images from two hosts, then a script. Each host's first image starts as it arrives,
    // and the rest wait for the timer, so the script gets a slot at once.
    Scheduler s;
    for (int id = 1; id <= 6; ++id)
        s.scheduleLoad(id, { "a.example", Low });
    for (int id = 11; id <= 16; ++id)
        s.scheduleLoad(id, { "b.example", Low });
    check(startedAre(s, { 1, 11 }), "a new host's first image starts only itself, not every host's waiting images");
    s.scheduleLoad(20, { "c.example", Medium });
    check(startedAre(s, { 1, 11, 20 }), "a script after them starts as it arrives");
    check(s.budget.running() == 3 && s.budget.waiting() == 10, "3 running, 10 images waiting for the timer");
    s.serve();
    check(startedAre(s, { 1, 11, 20, 2, 3, 4, 5, 6 }), "the timer starts the waiting images in arrival order up to 8");

    // A host's first image waits when the budget is full, or when a load with a higher priority
    // could start, and leaves the others where they are.
    Scheduler full;
    for (int id = 1; id <= 8; ++id)
        full.scheduleLoad(id, { "a.example", Medium });
    full.scheduleLoad(9, { "b.example", Low });
    check(full.budget.isWaiting(9) && full.budget.running() == 8, "with all 8 slots taken it waits");
    full.scheduleLoad(10, { "c.example", High });
    full.started.clear();
    full.budget.release(1);
    --full.hostRunning["a.example"];
    full.scheduleLoad(11, { "d.example", Low });
    check(full.started.empty() && full.budget.isWaiting(11), "with a higher priority load able to start it waits");
    full.serve();
    check(startedAre(full, { 10 }), "and the timer starts the higher one first");
}

void environmentCounts()
{
    using Biscotti::environmentCount;
    check(environmentCount(nullptr, 8) == 8, "no value keeps the default");
    check(environmentCount("", 8) == 8 && environmentCount("  ", 8) == 8, "an empty value keeps the default");
    check(environmentCount("abc", 8) == 8 && environmentCount("4x", 8) == 8, "a misspelled value keeps the default, not 0");
    check(environmentCount("-1", 8) == 8, "a negative value keeps the default");
    check(environmentCount("0", 8) == 0 && environmentCount("12", 8) == 12, "0 and other counts are taken");
    check(environmentCount(" 6\r\n", 8) == 6, "spaces and a line end around it are fine");
}

void peak()
{
    Scheduler s;
    for (int id = 1; id <= 10; ++id)
        s.schedule(id, { "a.example" });
    s.serve();
    for (int id = 1; id <= 8; ++id)
        s.remove(id);
    check(s.budget.takePeak() == 8, "the peak is the most running at once");
    check(s.budget.takePeak() == 2, "and starts again from what's running now");
}

}

int main()
{
    arrivalOrder();
    slotHandoff();
    priorities();
    hostLimit();
    outsideTheCount();
    endingFreesSlot();
    startEndsLoad();
    limitAtRuntime();
    newHostFirstLoad();
    environmentCounts();
    peak();
    printf("%s\n", failures ? "FAILED" : "all passed");
    return failures ? 1 : 0;
}
