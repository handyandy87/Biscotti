#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <type_traits>

// Moves multi-byte typed array elements between JavaScriptCore's storage and code that wants
// native values. While WEBKIT_TYPED_ARRAY_LE is on the storage is in the opposite of the CPU's
// byte order. swapped is JSC::Options::swapTypedArrayStorage(), passed in so this needs nothing
// from WebKit. Swapped bits only ever sit in an unsigned integer, never in a float.

namespace WebCore {

template<typename T>
using TypedArrayStorageWord = std::conditional_t<sizeof(T) == 2, uint16_t, std::conditional_t<sizeof(T) == 4, uint32_t, uint64_t>>;

inline uint16_t flipTypedArrayStorageWord(uint16_t word) { return __builtin_bswap16(word); }
inline uint32_t flipTypedArrayStorageWord(uint32_t word) { return __builtin_bswap32(word); }
inline uint64_t flipTypedArrayStorageWord(uint64_t word) { return __builtin_bswap64(word); }

template<typename T>
inline T loadFromTypedArrayStorage(const T* slot, bool swapped)
{
    static_assert(std::is_trivially_copyable_v<T>);
    T value;
    if constexpr (sizeof(T) > 1) {
        if (swapped) {
            TypedArrayStorageWord<T> word;
            memcpy(&word, slot, sizeof(word));
            word = flipTypedArrayStorageWord(word);
            memcpy(&value, &word, sizeof(value));
            return value;
        }
    }
    memcpy(&value, slot, sizeof(value));
    return value;
}

template<typename T>
inline void storeToTypedArrayStorage(T* slot, T value, bool swapped)
{
    static_assert(std::is_trivially_copyable_v<T>);
    if constexpr (sizeof(T) > 1) {
        if (swapped) {
            TypedArrayStorageWord<T> word;
            memcpy(&word, &value, sizeof(word));
            word = flipTypedArrayStorageWord(word);
            memcpy(slot, &word, sizeof(word));
            return;
        }
    }
    memcpy(slot, &value, sizeof(value));
}

// Native values in, storage out. Copies min(storage.size(), native.size()) elements.
template<typename T>
inline void copyToTypedArrayStorage(std::span<T> storage, std::span<const T> native, bool swapped)
{
    size_t count = storage.size() < native.size() ? storage.size() : native.size();
    if (sizeof(T) == 1 || !swapped) {
        memmove(storage.data(), native.data(), count * sizeof(T));
        return;
    }
    for (size_t i = 0; i < count; ++i)
        storeToTypedArrayStorage(storage.data() + i, native[i], true);
}

// Storage in, native values out.
template<typename T>
inline void copyFromTypedArrayStorage(std::span<T> native, std::span<const T> storage, bool swapped)
{
    size_t count = storage.size() < native.size() ? storage.size() : native.size();
    if (sizeof(T) == 1 || !swapped) {
        memmove(native.data(), storage.data(), count * sizeof(T));
        return;
    }
    for (size_t i = 0; i < count; ++i)
        native[i] = loadFromTypedArrayStorage(storage.data() + i, true);
}

// Turns native values written straight into storage into storage order, or the other way. Same
// operation both ways.
template<typename T>
inline void flipTypedArrayStorageInPlace(std::span<T> data, bool swapped)
{
    if constexpr (sizeof(T) > 1) {
        if (!swapped)
            return;
        uint8_t* bytes = reinterpret_cast<uint8_t*>(data.data());
        for (size_t i = 0; i < data.size(); ++i) {
            TypedArrayStorageWord<T> word;
            memcpy(&word, bytes + i * sizeof(T), sizeof(word));
            word = flipTypedArrayStorageWord(word);
            memcpy(bytes + i * sizeof(T), &word, sizeof(word));
        }
    }
}

// The same on raw bytes, for elementSize 2, 4 or 8. A trailing partial element is left as is.
inline void flipTypedArrayStorageBytes(std::span<uint8_t> bytes, size_t elementSize)
{
    size_t count = elementSize ? bytes.size() / elementSize : 0;
    uint8_t* base = bytes.data();
    for (size_t i = 0; i < count; ++i) {
        uint8_t* element = base + i * elementSize;
        for (size_t low = 0, high = elementSize - 1; low < high; ++low, --high) {
            uint8_t byte = element[low];
            element[low] = element[high];
            element[high] = byte;
        }
    }
}

// Bit 7 of the serialized minor version marks a value whose typed array views were written while
// the storage was swapped. The minor version is the top byte of the version word, so an older
// reader sees 0x80 + n, which is past its own minor and refuses the value.
constexpr unsigned SwappedTypedArrayStorageVersionBit = 0x80u << 24;

constexpr unsigned typedArrayStorageVersionBitFor(bool swapped) { return swapped ? SwappedTypedArrayStorageVersionBit : 0; }
constexpr bool typedArrayStorageVersionMarked(unsigned version) { return version & SwappedTypedArrayStorageVersionBit; }
constexpr unsigned unmaskTypedArrayStorageVersion(unsigned version) { return version & ~SwappedTypedArrayStorageVersionBit; }

} // namespace WebCore
