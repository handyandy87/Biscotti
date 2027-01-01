// Big-endian integers out of a file's bytes, wherever they start.
//
// Internal.

#pragma once

#include <cstdint>

namespace Media {

inline uint16_t be16(const uint8_t* at)
{
    return static_cast<uint16_t>(at[0] << 8 | at[1]);
}

inline uint32_t be24(const uint8_t* at)
{
    return static_cast<uint32_t>(at[0]) << 16 | static_cast<uint32_t>(at[1]) << 8 | at[2];
}

inline uint32_t be32(const uint8_t* at)
{
    return static_cast<uint32_t>(at[0]) << 24 | static_cast<uint32_t>(at[1]) << 16 | static_cast<uint32_t>(at[2]) << 8 | at[3];
}

inline uint64_t be64(const uint8_t* at)
{
    return static_cast<uint64_t>(be32(at)) << 32 | be32(at + 4);
}

} // namespace Media
