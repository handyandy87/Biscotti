// A sampling profiler for one thread that only runs on one core. It sets a periodic alarm from that
// thread, and Cafe OS calls it back on its alarm thread for the core, which outranks every app
// thread, with the context of whatever the alarm interrupted. The followed thread is switched out
// by then, running or not, so its registers are in its OSContext: each call records its PC, LR and
// chain of return addresses, whether it was running, waiting or ready, what ran in its place, the
// step the app says it's on, and the time. The samples stay in memory until write, so taking one
// does no I/O.
//
// Provisional.

#pragma once

#include <cstdint>
#include <string>

namespace Profiler {

// From the thread to follow, which has to be made to run on one core only. step points at the
// app's name for what it's doing, which every sample reads. Returns false when there's no memory
// for the samples.
bool start(uint32_t intervalMicroseconds, uint32_t bufferBytes, const char* const volatile* step);

// Ticks since start.
uint32_t now();

// A span the report can pick out by its label and number, frame 2 for example. label has to last
// until write.
void mark(const char* label, uint32_t number, uint32_t start, uint32_t end);

// Cancels the alarm, on the thread that called start.
void stop();

// After stop: the samples, the spans, the text of every step and label, and the name of every
// thread the samples caught, in one file. summary says what went in.
bool write(const std::string& path, std::string& summary);

} // namespace Profiler
