#include "cachefile.h"

#include <cstdio>
#include <cstring>

namespace jsctest {

namespace {

void put32(uint8_t* out, uint32_t value)
{
    out[0] = value >> 24;
    out[1] = value >> 16;
    out[2] = value >> 8;
    out[3] = value;
}

uint32_t get32(const uint8_t* in)
{
    return static_cast<uint32_t>(in[0]) << 24 | static_cast<uint32_t>(in[1]) << 16 | static_cast<uint32_t>(in[2]) << 8 | in[3];
}

} // namespace

const char* describe(CacheRead result)
{
    switch (result) {
    case CacheRead::Ok:
        return "ok";
    case CacheRead::Missing:
        return "no cache file";
    case CacheRead::Short:
        return "cache file cut short";
    case CacheRead::BadMagic:
        return "not a cache file";
    case CacheRead::OtherFormat:
        return "cache file in another format";
    case CacheRead::Stale:
        return "cache file is for another version of the script";
    case CacheRead::NoMemory:
        return "no memory for the cache";
    }
    return "?";
}

uint32_t hashSource(const void* data, size_t size)
{
    auto* bytes = static_cast<const uint8_t*>(data);
    uint32_t hash = 2166136261u;
    for (size_t i = 0; i < size; ++i) {
        hash ^= bytes[i];
        hash *= 16777619u;
    }
    return hash;
}

void writeHeader(const CacheHeader& header, uint8_t out[kCacheHeaderSize])
{
    memset(out, 0, kCacheHeaderSize);
    put32(out, kCacheMagic);
    put32(out + 4, kCacheFormat);
    put32(out + 8, header.sourceBytes);
    put32(out + 12, header.sourceHash);
    put32(out + 16, header.payloadBytes);
    put32(out + 20, header.coldMicros);
    put32(out + 24, header.encodeMicros);
}

CacheRead readHeader(const uint8_t* data, size_t size, CacheHeader& header)
{
    if (size < kCacheHeaderSize)
        return CacheRead::Short;
    if (get32(data) != kCacheMagic)
        return CacheRead::BadMagic;
    if (get32(data + 4) != kCacheFormat)
        return CacheRead::OtherFormat;
    header.sourceBytes = get32(data + 8);
    header.sourceHash = get32(data + 12);
    header.payloadBytes = get32(data + 16);
    header.coldMicros = get32(data + 20);
    header.encodeMicros = get32(data + 24);
    return CacheRead::Ok;
}

std::string cacheFileName(const std::string& scriptName)
{
    std::string name = scriptName;
    for (char& c : name) {
        bool keep = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '-' || c == '_';
        if (!keep)
            c = '_';
    }
    return name + ".jsbc";
}

UpdateImage::UpdateImage(size_t size)
    : m_bytes(size)
{
}

bool UpdateImage::place(int64_t offset, const uint8_t* data, size_t size)
{
    if (offset < 0 || static_cast<uint64_t>(offset) > m_bytes.size() || size > m_bytes.size() - static_cast<size_t>(offset)) {
        m_refused = true;
        return false;
    }
    if (size)
        memcpy(m_bytes.data() + offset, data, size);
    if (static_cast<size_t>(offset) + size > m_end)
        m_end = offset + size;
    return true;
}

bool writeCacheFile(const std::string& path, CacheHeader header, const uint8_t* payload, size_t size)
{
    FILE* file = fopen(path.c_str(), "wb");
    if (!file)
        return false;
    header.payloadBytes = size;
    uint8_t bytes[kCacheHeaderSize];
    writeHeader(header, bytes);
    bool ok = fwrite(bytes, 1, sizeof(bytes), file) == sizeof(bytes) && (!size || fwrite(payload, 1, size, file) == size);
    ok = !fclose(file) && ok;
    if (!ok)
        remove(path.c_str());
    return ok;
}

CacheRead readCacheFile(const std::string& path, uint32_t sourceBytes, uint32_t sourceHash, CacheHeader& header,
    const std::function<uint8_t*(size_t)>& allocate)
{
    FILE* file = fopen(path.c_str(), "rb");
    if (!file)
        return CacheRead::Missing;
    uint8_t bytes[kCacheHeaderSize];
    size_t got = fread(bytes, 1, sizeof(bytes), file);
    CacheRead result = readHeader(bytes, got, header);
    if (result == CacheRead::Ok && (header.sourceBytes != sourceBytes || header.sourceHash != sourceHash))
        result = CacheRead::Stale;
    if (result == CacheRead::Ok && !header.payloadBytes)
        result = CacheRead::Short;
    if (result == CacheRead::Ok) {
        uint8_t* payload = allocate(header.payloadBytes);
        if (!payload)
            result = CacheRead::NoMemory;
        else if (fread(payload, 1, header.payloadBytes, file) != header.payloadBytes)
            result = CacheRead::Short;
    }
    fclose(file);
    return result;
}

void CacheTotals::add(const CacheHit& hit)
{
    ++hits;
    hitColdMs += hit.coldMs;
    readMs += hit.readMs;
    warmMs += hit.warmMs;
    hitBytes += hit.bytes;
}

void CacheTotals::add(const CacheWrite& write)
{
    ++writes;
    writeColdMs += write.coldMs;
    encodeMs += write.encodeMs;
    writeMs += write.writeMs;
    writeBytes += write.bytes;
}

} // namespace jsctest
