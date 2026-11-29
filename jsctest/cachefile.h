// The files jsctest's bytecode cache mode keeps on the SD, and the sums it logs. No JavaScriptCore
// in here, so the Mac test builds it on its own.
//
// A cache file is a 32-byte header and then the bytes JavaScriptCore's CachedBytecode committed.
// The header is big-endian on every host. It holds the script's length and hash, so an edited
// script reads as stale, and the numbers from the run that wrote it, so the run that reads it can
// log the saving against them.

#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace jsctest {

constexpr size_t kCacheHeaderSize = 32;
constexpr uint32_t kCacheMagic = 0x4a534342; // "JSCB"
constexpr uint32_t kCacheFormat = 1;

struct CacheHeader {
    uint32_t sourceBytes = 0;
    uint32_t sourceHash = 0;
    uint32_t payloadBytes = 0;
    // Parse + register without the cache, and the encode, on the run that wrote the file.
    uint32_t coldMicros = 0;
    uint32_t encodeMicros = 0;
};

enum class CacheRead {
    Ok,
    Missing,
    Short,
    BadMagic,
    OtherFormat,
    Stale,
    NoMemory,
};

const char* describe(CacheRead);

// FNV-1a over the script's bytes.
uint32_t hashSource(const void* data, size_t size);

void writeHeader(const CacheHeader&, uint8_t out[kCacheHeaderSize]);
CacheRead readHeader(const uint8_t* data, size_t size, CacheHeader&);

// The script's name with anything but letters, digits, '.', '-' and '_' made '_', plus ".jsbc".
std::string cacheFileName(const std::string& scriptName);

// Collects what CachedBytecode::commitUpdates hands out, (offset, bytes) pairs that can overlap,
// into one buffer the size sizeForUpdate() gave. A pair that runs past the end is refused, and so
// is the whole image unless something was written up to its last byte.
class UpdateImage {
public:
    explicit UpdateImage(size_t size);
    bool place(int64_t offset, const uint8_t* data, size_t size);
    bool complete() const { return !m_refused && m_end == m_bytes.size(); }
    const std::vector<uint8_t>& bytes() const { return m_bytes; }

private:
    std::vector<uint8_t> m_bytes;
    size_t m_end = 0;
    bool m_refused = false;
};

// Writes header then payload, with payloadBytes set from size. False if any of it didn't go out.
bool writeCacheFile(const std::string& path, CacheHeader header, const uint8_t* payload, size_t size);

// Reads the header, checks it against the script, then reads the payload into what allocate
// returns for its size. allocate returning null gives NoMemory.
CacheRead readCacheFile(const std::string& path, uint32_t sourceBytes, uint32_t sourceHash, CacheHeader&,
    const std::function<uint8_t*(size_t)>& allocate);

inline uint32_t toMicros(double ms) { return ms <= 0 ? 0 : static_cast<uint32_t>(ms * 1000 + 0.5); }
inline double toMs(uint32_t micros) { return micros / 1000.0; }

// One script read back from the cache: what it cost without the cache on the run that wrote it,
// against reading the file and evaluating from it now.
struct CacheHit {
    double coldMs = 0;
    double readMs = 0;
    double warmMs = 0;
    uint32_t bytes = 0;
    double netMs() const { return coldMs - readMs - warmMs; }
};

// One script with no usable cache, evaluated and encoded, and written at the end.
struct CacheWrite {
    double coldMs = 0;
    double encodeMs = 0;
    double writeMs = 0;
    uint32_t bytes = 0;
};

struct CacheTotals {
    unsigned hits = 0;
    double hitColdMs = 0;
    double readMs = 0;
    double warmMs = 0;
    uint64_t hitBytes = 0;

    unsigned writes = 0;
    double writeColdMs = 0;
    double encodeMs = 0;
    double writeMs = 0;
    uint64_t writeBytes = 0;

    void add(const CacheHit&);
    void add(const CacheWrite&);
    double netMs() const { return hitColdMs - readMs - warmMs; }
};

} // namespace jsctest
