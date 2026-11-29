#pragma once

// The test says whether the calling thread is WTF's main thread.
bool& standInIsMainThread();
inline bool isMainThread() { return standInIsMainThread(); }
