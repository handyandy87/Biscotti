// How an env.txt switch for the system keyboard reads: on unless it's set to 0. Plain C++ so the
// Mac can test it.

#pragma once

#include <cstring>

namespace Present {

inline bool keyboardSwitchOn(const char* value)
{
    return !value || strcmp(value, "0");
}

} // namespace Present
