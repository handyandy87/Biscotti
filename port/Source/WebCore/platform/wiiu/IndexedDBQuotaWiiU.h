// Tags a synchronous IndexedDB space request with its transaction. Completion callbacks run after
// the backing store commits or rolls back; callbacks are removed before blocked work can resume.

#pragma once

#include <cstdint>
#include <functional>
#include <limits>
#include <map>
#include <mutex>
#include <optional>
#include <thread>
#include <utility>

namespace WebCore::IndexedDBQuotaWiiU {

// Each generated index row stores its primary key, secondary key and three integer columns.
// Invalid keys write no row; every valid multiEntry key repeats the primary key's bytes.
template<typename Keys, typename Estimate>
std::optional<uint64_t> backfillSize(uint64_t primarySize, bool multiEntry, const Keys& keys, Estimate&& estimate)
{
    uint64_t size = 0;
    auto add = [&](uint64_t bytes) {
        if (bytes > std::numeric_limits<uint64_t>::max() - size)
            return false;
        size += bytes;
        return true;
    };
    auto addKey = [&](const auto& key) {
        if (!key.isValid())
            return true;
        return (size || add(4)) && add(12) && add(primarySize) && add(estimate(key));
    };
    if (keys.isNull())
        return size;
    if (multiEntry) {
        for (const auto& key : keys.multiEntry()) {
            if (!addKey(key))
                return std::nullopt;
        }
    } else if (!addKey(keys.asOneKey()))
        return std::nullopt;
    return size;
}

// A put reserves its serialized data, metadata and every referenced payload before persistence.
// Unknown sizes, mismatched URL/path counts and overflow reject the put.
template<typename Value, typename Measure>
std::optional<uint64_t> putSize(uint64_t keySize, uint64_t indexSize, const Value& value, Measure&& measure)
{
    uint64_t size = 4;
    auto add = [&](uint64_t amount) {
        if (amount > std::numeric_limits<uint64_t>::max() - size)
            return false;
        size += amount;
        return true;
    };
    if (!add(keySize) || !add(indexSize) || !add(4) || !add(value.data().size())
        || value.blobURLs().size() != value.blobFilePaths().size())
        return std::nullopt;
    for (const auto& url : value.blobURLs()) {
        if (!add(url.sizeInBytes()))
            return std::nullopt;
    }
    for (const auto& path : value.blobFilePaths()) {
        auto bytes = measure(path);
        if (!bytes || !add(path.sizeInBytes()) || !add(*bytes))
            return std::nullopt;
    }
    return size;
}

inline uintptr_t& transaction()
{
    static std::mutex lock;
    static std::map<std::thread::id, uintptr_t> table;
    std::lock_guard<std::mutex> locker(lock);
    return table[std::this_thread::get_id()];
}

class Scope {
public:
    explicit Scope(const void* value)
        : m_current(transaction())
        , m_previous(m_current)
    {
        m_current = reinterpret_cast<uintptr_t>(value);
    }
    ~Scope() { m_current = m_previous; }
    Scope(const Scope&) = delete;
    Scope& operator=(const Scope&) = delete;

private:
    uintptr_t& m_current;
    uintptr_t m_previous;
};

using Completion = std::function<void(bool rolledBack)>;

struct Completions {
    std::mutex lock;
    std::map<uintptr_t, Completion> callbacks;
};

inline Completions& completions()
{
    static auto* state = new Completions;
    return *state;
}

inline void whenFinished(uintptr_t identifier, Completion callback)
{
    std::lock_guard<std::mutex> locker(completions().lock);
    completions().callbacks[identifier] = std::move(callback);
}

inline void finished(const void* value, bool rolledBack)
{
    Completion callback;
    {
        auto& state = completions();
        std::lock_guard<std::mutex> locker(state.lock);
        auto found = state.callbacks.find(reinterpret_cast<uintptr_t>(value));
        if (found == state.callbacks.end())
            return;
        callback = std::move(found->second);
        state.callbacks.erase(found);
    }
    callback(rolledBack);
}

} // namespace WebCore::IndexedDBQuotaWiiU
