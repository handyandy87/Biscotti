#!/usr/bin/env python3
"""Runs webtest's exit hook with host thread and storage stubs."""

import pathlib
import re
import subprocess
import tempfile

here = pathlib.Path(__file__).resolve().parent
source = (here / "main.cpp").read_text()
start = source.index("    hooks.exit = [&] {")
end = source.index("\n    };", start) + len("\n    };")
hook = source[start:end]
log = re.search(r'platform.log = \[\]\(const std::string& line\) \{.*?\};', source, re.S).group(0)
fixture = r'''
#include "BoundedWait.h"
#include <cstdio>
#include <functional>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <utility>
struct OSThread { bool terminated; };
unsigned clockMs, joined, closed, flushed;
bool quitting, logBlocked;
void OSReport(const char*, ...) { }
void logLine(const char*, ...) { if (logBlocked) throw std::runtime_error("blocked log after exit"); }
void OSJoinThread(OSThread* thread, void*) {
    if (!thread->terminated) throw std::runtime_error("unbounded join");
    ++joined;
}
void wiiu_log_close(int) { ++closed; }
void wiiu_writer_flush() { throw std::runtime_error("unbounded storage drain"); }
int wiiu_writer_flush_for(unsigned ms) { clockMs += ms; ++flushed; return 0; }
namespace Present {
uint64_t consoleMs() { return clockMs; }
void consoleSleepOneMs() { ++clockMs; }
bool joinWithin(OSThread& thread, unsigned ms, const char*) {
    if (!waitWithin([&] { return thread.terminated; }, ms, consoleMs, consoleSleepOneMs)) return false;
    OSJoinThread(&thread, nullptr);
    return true;
}
}
struct Screen {
    void setVideoSource(void*) { }
    void setPageSource(void*) { }
};
struct Input { };
struct Hooks { std::function<void()> exit; };
struct Platform { std::function<void(const std::string&)> log; };
struct LogLock {
    bool busy;
    bool try_lock() { return !busy; }
    void unlock() { }
};
void runCase(unsigned blocked, bool started = true, bool logBusy = false) {
    clockMs = joined = closed = flushed = 0;
    quitting = logBlocked = false;
    OSThread thread { !(blocked & 1) }, watchdogThread { !(blocked & 2) }, logThread { !(blocked & 4) };
    bool watchdogStarted = started, logThreadStarted = started;
    LogLock logLock { logBusy };
    int resultsLog = 3;
    auto screen = std::make_unique<Screen>();
    auto input = std::make_unique<Input>();
    auto* display = screen.get();
    auto* gamePad = input.get();
    auto* keptScreen = display;
    auto* keptInput = gamePad;
    Hooks hooks;
HOOK
    hooks.exit();
    Platform platform;
LOG
    logBlocked = true;
    platform.log("closed");
    if (!quitting || clockMs > 6500) throw std::runtime_error("exit exceeded bounds");
    if (blocked && started) {
        if (screen || input || display != keptScreen || gamePad != keptInput || closed || flushed)
            throw std::runtime_error("surviving worker lost dependencies");
        delete keptScreen;
        delete keptInput;
    } else if (screen || input || display || gamePad || closed != (logBusy ? 0u : 1u) || flushed != 1 || resultsLog != (logBusy ? 3 : -1)) {
        throw std::runtime_error("completed exit did not close dependencies");
    }
}
int main() {
    try {
        for (unsigned blocked = 0; blocked < 8; ++blocked) runCase(blocked);
        runCase(0, false);
        runCase(0, true, true);
    } catch (const std::exception& error) {
        fprintf(stderr, "shutdown-test: %s\n", error.what());
        return 1;
    }
    puts("shutdown-test: ok");
}
'''.replace("HOOK", hook).replace("LOG", log)

with tempfile.TemporaryDirectory() as work:
    path = pathlib.Path(work)
    (path / "test.cpp").write_text(fixture)
    subprocess.run(["c++", "-std=c++17", "-Wall", "-Wextra", "-Werror", "-I" + str(here.parent / "present"),
                    str(path / "test.cpp"), "-o", str(path / "test")], check=True)
    subprocess.run([str(path / "test")], check=True, timeout=10)
