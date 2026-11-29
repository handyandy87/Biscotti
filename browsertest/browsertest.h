// What the checks get from main.cpp. Everything here runs on the engine thread.

#pragma once

#include "Biscotti.h"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace browsertest {

void logLine(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
double nowMs();

// The size every check makes its Views.
int viewWidth();
int viewHeight();

// Runs the engine until done() holds or seconds pass, painting every View given to watch() once a
// frame. Returns whether done() came true.
bool waitFor(const std::function<bool()>& done, double seconds);

// Runs the engine for seconds, for things that should not happen.
void idle(double seconds);

// Starts painting view once a frame in waitFor. unwatch before destroying it.
void watch(Biscotti::View&);
void unwatch(Biscotti::View&);

// Writes what view last painted to shots/<test>-<name>.png. False when it hasn't painted yet.
bool snapshot(Biscotti::View&, const std::string& name);

// Copies what view last painted in the width by height area at x, y into pixels, row by row, as
// Cairo's ARGB32. False when it hasn't painted yet or the area isn't all inside it.
bool readPixels(Biscotti::View&, int x, int y, int width, int height, std::vector<uint32_t>& pixels);

// file:///vol/content/tests/<page>
std::string testURL(const std::string& page);

// The engine's data folder, with its cookies, web storage and caches.
std::string dataDirectory();

// Starts a named test. Its checks and its snapshots go under that name.
void beginTest(const char* name);

// Records one check under the test running now, logs PASS or FAIL with detail, and returns ok.
bool expect(bool ok, const std::string& name, const std::string& detail = { });

// A file of checks under checks/ registers them with a static CheckSet, and they run with the rest
// in order of order, lowest first. Ones that need the network go at 1000 and up, so the rest report
// without a connection.
struct CheckSet {
    CheckSet(int order, void (*run)());
};

} // namespace browsertest
