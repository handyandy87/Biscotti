// jsctest's garbage collection probe. Adds three functions to a script context:
//   gc()       runs a full collection and returns when it's done
//   gcCount()  the number of collections started since installGCProbe
//   gcStats()  a string: the counts by kind, the last collection's wall time and the total
// and the memory watchdog's memoryPoll().
// Only this file's .cpp includes JavaScriptCore's private headers.

#pragma once

#include <JavaScriptCore/JavaScript.h>

namespace jsctest {

// Registers the observer on the context's heap and the three functions on its global object.
void installGCProbe(JSGlobalContextRef);

// Starts the engine's memory watchdog for the context, after installGCProbe, which feeds it the JS
// heap's size. Its releases are a full collection, run from memoryPoll() (the watchdog's counts and
// malloc in use, as "<soft> <hard> <exhausted> <KiB>") and from serviceMemoryWatchdog().
void startMemoryWatchdog(JSGlobalContextRef);
void serviceMemoryWatchdog();

} // namespace jsctest
