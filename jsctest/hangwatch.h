// jsctest's watchdog for core 1 (JSCTEST_WATCHDOG=1). A thread on core 2 checks two counters every
// 500 ms: one the main loop bumps on every pass, and one a 100 ms alarm on core 1 bumps. When
// either has stood still for 3 s it logs, then at most every 5 s while it stays still, both app
// threads' saved registers, the malloc lock's owner, WTF's count of stopped threads and the last
// lines the run wrote. It only reads core 1's words, and the report takes no lock and allocates
// nothing.

#pragma once

#include <coreinit/thread.h>

#include <cstdint>

namespace jsctest::hangwatch {

constexpr unsigned kTailLines = 6;
constexpr unsigned kTailSize = 160;

// Keeps a copy of the line for the report, cut to kTailSize. The caller holds the log lock.
void noteLine(const char* line);

// Copies the last lines kept, oldest first, and returns how many there were.
unsigned copyTail(char lines[kTailLines][kTailSize]);

// Starts the core 1 alarm and the watchdog thread. Has to be called on core 1.
bool start(OSThread* jscThread, OSThread* mainThread);

// The main loop's pass counter.
void mainLoopPass();

// Cancels the alarm and joins the watchdog thread.
void stop();

// Where the malloc lock and WTF's stoppedThreadCount are, 0 when the code that uses them didn't
// have the expected shape.
uint32_t mallocLockAddress();
uint32_t stoppedThreadCountAddress();

} // namespace jsctest::hangwatch
