// The address translation AudioOutput logs, as the identity on the Mac.
#pragma once
#include <cstdint>
inline uint32_t OSEffectiveToPhysical(uint32_t address) { return address; }
