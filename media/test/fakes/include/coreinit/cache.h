// The cache calls UiSoundBank makes, as nothing on the Mac.

#pragma once

#include <cstddef>

inline void DCFlushRange(void*, size_t) { }
