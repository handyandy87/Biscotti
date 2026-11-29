/*
 * The engine's own measurements and the hooks its test apps use, kept out of what an app sees in
 * Biscotti.h. Biscotti.h brings this in only when BISCOTTI_WITH_INTERNAL is defined; code that uses
 * any of it includes this itself.
 *
 * Each declaration's comment starts with how settled it is, as in Biscotti.h.
 */

#pragma once

#include "BiscottiPlayerHealth.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>

namespace Biscotti {

// Internal.
// The paint workers since the last call as one log line: the passes painted by the engine thread
// alone and with the workers, their ns a pixel, the pieces, the record, replay and glyph time, the
// font lock's wait, the join's wait, the workers' hold-offs for the player, the breaker and the
// tuner's averages. Empty when nothing painted.
std::string takePaintThreadsLine();

// Internal.
// The GPU memory compositing holds, in bytes, for texture images, depth and stencil buffers,
// vertex data, shaders and the GL layer's own state: now, and the most since startCompositing().
struct CompositingMemory {
    size_t now { 0 };
    size_t peak { 0 };
};
// Internal.
CompositingMemory compositingMemory();

// Internal.
// For tests: opens the cookie jar at path in place of the one it has, falling back to memory the
// same way when the file can't be opened. What the old jar held stays in its file.
void reopenCookieJar(const std::string& path);

// Internal.
// Stops one of WebKit's threads the way the garbage collector does, once while it waits on a
// condition and once while it's ready to run, and logs what came back. For test apps, on the
// thread that called initialize.
void checkThreadSuspend(const std::function<void(const std::string&)>& log);

// Internal.
// Asks JavaScriptCore for a full collection and hands it to the collector thread, which stops this
// thread to scan its stack. Collections on this port otherwise run on the engine thread itself.
// For test apps, on the thread that called initialize.
void collectOnCollectorThread();

// Internal.
// How many times the garbage collector has stopped one of WebKit's threads so far, and the longest
// it has kept core 1 to itself for that.
struct ThreadStops {
    unsigned count;
    double longestMicroseconds;
};
// Internal.
ThreadStops threadStops();

} // namespace Biscotti
