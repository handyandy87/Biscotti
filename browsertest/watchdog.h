// A watchdog on core 0, away from everything else. When the main loop or the engine stops moving
// for three seconds, it puts every thread's state and call stack in the system log, then checks
// whether the SD card still answers and saves the same report to watchdog.txt. While it reports it
// takes no locks of the app's and allocates nothing, since the stuck thread may hold the heap or a
// lock.

#pragma once

namespace browsertest {

// The main loop moved on.
void mainBeat();
// The engine moved on, with step naming what it's at when there's one. step has to stay valid: a
// string literal, or the name a test began with.
void engineBeat(const char* step = nullptr);
// Whether a still main loop or engine counts. The main loop is off while the app is in the
// background, the engine while it starts up and once it's done.
void watchMain(bool);
void watchEngine(bool);

// directory takes watchdog.txt.
void startWatchdog(const char* directory);
void stopWatchdog();

} // namespace browsertest
