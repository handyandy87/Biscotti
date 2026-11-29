// The core a thread runs on, for the Mac checks. FakeAx.h sets it per thread.

#pragma once

#include <stdint.h>

uint32_t OSGetCoreId(void);
