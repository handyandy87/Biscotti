// GX2's component map macro, for Screen.h in the Mac checks.

#pragma once

#include <gx2/enum.h>

#define GX2_COMP_MAP(r, g, b, a) \
    ((((r) & 7) << 24) | (((g) & 7) << 16) | (((b) & 7) << 8) | ((a) & 7))
