// navigator.storage.estimate()'s free-space answer, kept for the run. Asking FSA for a big SD
// card's free space can take seconds, and every other call on the card waits behind it, so the
// query runs off the engine thread and pages get the last answer. Only the engine thread uses a
// Cache. No WebCore types, so a Mac test builds it alone.

#pragma once

#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

namespace QuotaCache {

// An answer this old starts a new query; the page still gets the old one at once.
constexpr uint64_t kRefreshMs = 10 * 60 * 1000;
// A query that found nothing isn't tried again for this long; pages get the last answer, or 0,
// meanwhile.
constexpr uint64_t kRetryMs = 60 * 1000;

// Handler is anything called once as handler(bytes).
template<typename Handler>
class Cache {
public:
    // Answers handler now when there is an answer to give, or keeps it for finished(). Returns
    // true when the caller should start a query and call finished() when it's done.
    bool ask(uint64_t nowMs, Handler&& handler)
    {
        bool failedLately = m_failedAt && nowMs - *m_failedAt < kRetryMs;
        if (m_bytes || failedLately) {
            bool start = !m_running && !failedLately && m_bytes && nowMs - m_at >= kRefreshMs;
            if (start)
                m_running = true;
            handler(m_bytes.value_or(0));
            return start;
        }
        m_waiting.push_back(std::move(handler));
        if (m_running)
            return false;
        m_running = true;
        return true;
    }

    // The query's answer: nothing when FSA didn't answer, and 0 for a full card. Every page still
    // waiting gets it.
    void finished(uint64_t nowMs, std::optional<uint64_t> bytes)
    {
        m_running = false;
        if (bytes) {
            m_bytes = bytes;
            m_at = nowMs;
            m_failedAt.reset();
        } else
            m_failedAt = nowMs;
        auto waiting = std::move(m_waiting);
        m_waiting.clear();
        for (auto& handler : waiting)
            handler(m_bytes.value_or(0));
    }

    bool running() const { return m_running; }
    size_t waiting() const { return m_waiting.size(); }

private:
    std::optional<uint64_t> m_bytes;
    uint64_t m_at { 0 };
    std::optional<uint64_t> m_failedAt;
    bool m_running { false };
    std::vector<Handler> m_waiting;
};

} // namespace QuotaCache
