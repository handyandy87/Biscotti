/*
 * The `memory: by kind` line: what holds the memory the watchdog's line counts, by owner.
 */

#pragma once

#include <wtf/wiiu/MemoryWatchdog.h>

namespace Biscotti {

// Reads WEBKIT_MEMORY_BREAKDOWN and WEBKIT_MEMORY_LOG_S and logs which way it went. After WebKit
// and the watchdog have started.
void memoryBreakdownStart();
// From the engine thread every frame. Logs the line when the schedule says to (3 s after start, a
// line the watchdog crossed, with WEBKIT_MEMORY_BREAKDOWN=1 every period) and does nothing else.
void memoryBreakdownService();
// The line now, for a release that wants one either side of it. Engine thread only.
void memoryBreakdownLog(BreakdownWhy);

} // namespace Biscotti
