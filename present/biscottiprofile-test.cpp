// Biscotti::ProfileSession against a fake backend: off with no profile.txt and no calls reaching
// the profiler, the settings and their clamps, the frame and time limits, finish once, and the
// lines it logs.

#include "BiscottiProfile.h"

#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

namespace {

int failures = 0;

void expect(bool ok, const char* what)
{
    if (!ok) {
        fprintf(stderr, "biscottiprofile-test: FAIL %s\n", what);
        ++failures;
    }
}

struct Fake {
    bool fileThere { false };
    std::vector<std::string> file;
    bool memory { true };
    std::vector<std::string> calls;
    std::vector<std::string> log;
    std::string readPath;
    std::string writePath;
    unsigned startInterval { 0 };
    unsigned startBytes { 0 };
    uint32_t tick { 0 };
    double clock { 0 };

    Biscotti::ProfileBackend backend()
    {
        Biscotti::ProfileBackend b;
        b.readLines = [this](const std::string& path, std::vector<std::string>& lines) {
            readPath = path;
            lines = file;
            return fileThere;
        };
        b.start = [this](uint32_t interval, uint32_t bytes, const char* const volatile*) {
            calls.push_back("start");
            startInterval = interval;
            startBytes = bytes;
            return memory;
        };
        b.ticks = [this] { return tick += 10; };
        b.mark = [this](const char* label, uint32_t number, uint32_t start, uint32_t end) {
            calls.push_back(std::string("mark ") + label + " " + std::to_string(number) + " " + std::to_string(end - start));
        };
        b.stop = [this] { calls.push_back("stop"); };
        b.write = [this](const std::string& path, std::string& summary) {
            calls.push_back("write");
            writePath = path;
            summary = "profile: 3 samples";
            return true;
        };
        b.milliseconds = [this] { return clock; };
        b.log = [this](const std::string& line) { log.push_back(line); };
        return b;
    }
};

const char* const volatile step = "x";

void offWithoutFile()
{
    Fake fake;
    Biscotti::ProfileSession session("/sd/wiiu/app", fake.backend());
    expect(!session.begin(&step), "no profile.txt: begin says no");
    session.mark("load finished");
    session.frame(1, session.ticks());
    session.finish();
    expect(fake.readPath == "/sd/wiiu/app/profile.txt", "looks in the app's folder");
    expect(fake.calls.empty() && fake.log.empty(), "no profile.txt: nothing called, nothing logged");
    expect(session.ticks() == 0, "ticks are 0 when off");

    Biscotti::ProfileSession none("", fake.backend());
    fake.fileThere = true;
    expect(!none.begin(&step) && fake.calls.empty(), "no directory: never");
    Biscotti::ProfileSession bare("/sd", { });
    expect(!bare.begin(&step), "an empty backend profiles nothing");
}

void settings()
{
    Biscotti::ProfileSettings s;
    s.read("interval = 5\n");
    s.read("frames=0\n");
    s.read("seconds = 500\n");
    s.read("megabytes = 0\n");
    s.read("bogus = 7\n");
    s.read("garbage\n");
    expect(s.interval == 100 && s.frames == 0 && s.seconds == 60 && s.megabytes == 1, "clamps and unknown lines");

    std::vector<std::string> lines;
    Biscotti::ProfileBackend::splitLines("interval = 200\n\nframes=5", lines);
    expect(lines.size() == 3 && lines[0] == "interval = 200\n" && lines[1] == "\n" && lines[2] == "frames=5", "profile.txt splits into lines");
    lines.clear();
    Biscotti::ProfileBackend::splitLines(std::string(130, ' ') + "seconds = 9\n", lines);
    expect(lines.size() == 2 && lines[0].size() == 127 && lines[1] == "   seconds = 9\n", "a line past 127 bytes is cut there");

    Fake fake;
    fake.fileThere = true;
    Biscotti::ProfileSession session("/d", fake.backend());
    expect(session.begin(&step), "an empty profile.txt turns it on");
    expect(fake.startInterval == 500 && fake.startBytes == 16u * 1024 * 1024, "defaults");
    expect(fake.log.size() == 1 && fake.log[0] == "profile: sampling every 500 us to frame 5 or 30 s", "begin line");
    expect(!session.begin(&step) && fake.calls.size() == 1, "a second begin does nothing");

    Fake custom;
    custom.fileThere = true;
    custom.file = { "interval=250\n", "megabytes = 2\n" };
    Biscotti::ProfileSettings defaults;
    defaults.frames = 0;
    defaults.seconds = 40;
    Biscotti::ProfileSession mine("/d", custom.backend(), defaults);
    mine.begin(&step);
    expect(custom.startInterval == 250 && custom.startBytes == 2u * 1024 * 1024, "file overrides");
    expect(custom.log[0] == "profile: sampling every 250 us to frame 0 or 40 s", "app defaults kept");
}

void noMemory()
{
    Fake fake;
    fake.fileThere = true;
    fake.memory = false;
    Biscotti::ProfileSession session("/d", fake.backend());
    expect(!session.begin(&step) && !session.active(), "no memory: off");
    expect(fake.log.size() == 1 && fake.log[0] == "profile: no memory to profile with", "no memory line");
    session.frame(9, 0);
    expect(fake.calls.size() == 1, "no marks after a failed start");
}

void frameLimit()
{
    Fake fake;
    fake.fileThere = true;
    fake.file = { "frames=2\n" };
    Biscotti::ProfileSession session("/d", fake.backend());
    session.begin(&step);
    session.mark("load finished");
    session.frame(1, session.ticks());
    expect(session.active(), "still going after frame 1");
    session.frame(2, session.ticks());
    expect(!session.active(), "done at frame 2");
    expect(fake.calls == (std::vector<std::string> { "start", "mark load finished 0 0", "mark frame 1 10", "mark frame 2 10", "stop", "write" }),
        "calls in order");
    expect(fake.writePath == "/d/profile.bin", "writes profile.bin beside profile.txt");
    expect(fake.log.back() == "profile: 3 samples", "summary logged");
    session.finish();
    session.frame(3, 0);
    expect(fake.calls.size() == 6, "finish once, nothing after");
}

void timeLimit()
{
    Fake fake;
    fake.fileThere = true;
    fake.file = { "frames=0\n", "seconds=2\n" };
    Biscotti::ProfileSession session("/d", fake.backend());
    fake.clock = 1000;
    session.begin(&step);
    fake.clock = 2900;
    session.frame(40, 0);
    expect(session.active(), "no frame limit, under the time");
    fake.clock = 3000;
    session.frame(41, 0);
    expect(!session.active(), "time is up");
}

void finishByHand()
{
    Fake fake;
    fake.fileThere = true;
    Biscotti::ProfileSession session("/d", fake.backend());
    session.begin(&step);
    session.finish();
    expect(fake.calls.back() == "write" && !session.active(), "finish writes");
}

} // namespace

int main()
{
    offWithoutFile();
    settings();
    noMemory();
    frameLimit();
    timeLimit();
    finishByHand();
    if (failures) {
        fprintf(stderr, "biscottiprofile-test: %d failed\n", failures);
        return 1;
    }
    printf("biscottiprofile-test: ok\n");
    return 0;
}
