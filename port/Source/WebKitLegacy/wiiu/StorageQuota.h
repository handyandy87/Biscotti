// Runtime shares of STORAGE_BUDGET_MB. IndexedDB keeps measured bytes, completed estimates and
// in-flight reservations separate for each origin and the profile, with bounded size checks.

#pragma once

#include <cstdint>
#include <limits>
#include <map>
#include <mutex>
#include <optional>
#include <string>

namespace Biscotti::StorageQuota {

struct Limits {
    uint64_t indexedDB;
    int64_t applicationCache;
};

// The configured budget is whole MiB. CacheStorage is compiled out, so the two active stores split it.
inline Limits limits(uint64_t budget)
{
    if (!budget)
        return { 0, std::numeric_limits<int64_t>::max() };
    return { budget / 2, static_cast<int64_t>(budget - budget / 2) };
}

struct Snapshot {
    uint64_t total { 0 };
    std::map<std::string, uint64_t> origins;
};

class OriginQuota {
public:
    static constexpr uint64_t measureIntervalMs = 5000;
    explicit OriginQuota(uint64_t limit, uint64_t launchBytes = 0, std::optional<Snapshot> launch = std::nullopt)
        : m_limit(limit)
    {
        m_profile.measured = launchBytes;
        if (launch) {
            measured(*launch);
            m_haveSnapshot = true;
        }
    }

    // Opens, reads and cleanup cost zero. Positive requests must identify a transaction. A size
    // check replaces completed estimates but keeps every in-flight reservation, including spilled pages.
    template<typename Measure>
    bool request(const std::string& origin, uintptr_t transaction, uint64_t requested, uint64_t nowMs, Measure&& measure)
    {
        if (!m_limit || !requested)
            return true;
        if (!transaction)
            return false;
        std::lock_guard<std::mutex> locker(m_lock);
        if (!m_measuredAt || nowMs < *m_measuredAt || nowMs - *m_measuredAt >= measureIntervalMs) {
            bool useLaunch = !m_measuredAt && m_haveSnapshot;
            m_measuredAt = nowMs;
            if (!useLaunch) {
                if (auto snapshot = measure())
                    measured(*snapshot);
                else
                    m_profile.measured = std::nullopt;
            }
        }
        auto& usage = m_usage[origin];
        if (!fits(m_profile, requested) || !fits(usage, requested))
            return false;
        m_profile.inFlight[transaction] += requested;
        usage.inFlight[transaction] += requested;
        return true;
    }

    void finished(const std::string& origin, uintptr_t transaction, bool rolledBack)
    {
        std::lock_guard<std::mutex> locker(m_lock);
        auto found = m_usage.find(origin);
        if (found == m_usage.end())
            return;
        settle(m_profile, transaction, rolledBack);
        settle(found->second, transaction, rolledBack);
    }

private:
    struct Usage {
        std::optional<uint64_t> measured { 0 };
        uint64_t completed { 0 };
        std::map<uintptr_t, uint64_t> inFlight;
    };

    bool fits(const Usage& usage, uint64_t requested) const
    {
        if (!usage.measured || *usage.measured > m_limit)
            return false;
        uint64_t available = m_limit - *usage.measured;
        if (usage.completed > available)
            return false;
        available -= usage.completed;
        for (const auto& pending : usage.inFlight) {
            if (pending.second > available)
                return false;
            available -= pending.second;
        }
        return requested <= available;
    }

    void measured(const Snapshot& snapshot)
    {
        m_profile.measured = snapshot.total;
        m_profile.completed = 0;
        for (auto& entry : m_usage) {
            entry.second.measured = 0;
            entry.second.completed = 0;
        }
        for (const auto& entry : snapshot.origins)
            m_usage[entry.first].measured = entry.second;
    }

    static void settle(Usage& usage, uintptr_t transaction, bool rolledBack)
    {
        auto pending = usage.inFlight.find(transaction);
        if (pending == usage.inFlight.end())
            return;
        if (!rolledBack)
            usage.completed += pending->second;
        usage.inFlight.erase(pending);
    }

    uint64_t m_limit;
    std::mutex m_lock;
    Usage m_profile;
    std::map<std::string, Usage> m_usage;
    std::optional<uint64_t> m_measuredAt;
    bool m_haveSnapshot { false };
};

} // namespace Biscotti::StorageQuota
