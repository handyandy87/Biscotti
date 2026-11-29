// The browser title's .oma packs and SARC archives, read in memory. Plain C++, so the Mac tests run
// it.
//
// A pack is one zlib stream that inflates to files laid end to end, then a table of them, all big
// endian:
//   u32 count
//   count x { u32 name length with its NUL, u32 name offset, u32 data offset, u32 size }
//   the names, NUL ended, running to the very end
// Name offsets count from the first name, data offsets from the start. A loose .arc is one zlib
// stream that inflates to a single SARC. Every offset and size is checked against the buffer it
// points into, and every count and size has a cap.

#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace Present {

// What a pack may inflate to. The browser's preload.oma is about 11 MiB.
constexpr size_t kMaxPackInflated = 64u << 20;
constexpr size_t kMaxPackFiles = 4096;
constexpr size_t kMaxPackName = 256;

struct PackEntry {
    std::string name;
    // From the start of the buffer that was read.
    size_t offset { 0 };
    size_t size { 0 };
};

// Inflates a whole zlib stream into out, refusing anything that would pass cap. False with a reason
// for a broken, cut short or oversized stream.
bool inflateBounded(const uint8_t* data, size_t size, size_t cap, std::vector<uint8_t>& out, std::string& reason);

// The files in an inflated pack. False with a reason when there's no table or any of it points
// outside.
bool readPackTable(const uint8_t* data, size_t size, std::vector<PackEntry>& files, std::string& reason);

// The SARC at the start of data, read through its SFAT and SFNT. A node without a name gets
// "hash XXXXXXXX".
bool readSarc(const uint8_t* data, size_t size, std::vector<PackEntry>& files, std::string& reason);

} // namespace Present
