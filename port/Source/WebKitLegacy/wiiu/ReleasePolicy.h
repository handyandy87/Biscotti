// When a finished load should drop the back/forward cache. A load that starts with the process over
// the limit leaves a figure behind, and the drop happens when that load finishes, once. A release
// that didn't bring the heap down by a step keeps the next heavy start from dropping again: it
// needs the heap to have grown a step past the release's result, or to have fallen under the limit
// in between. A load that fails or a page that closes forgets its figure. Plain C++ so the Mac can
// test it. One thread only.
//
// Internal.

#pragma once

#include <unordered_map>

namespace Biscotti {

class ReleasePolicy {
public:
    static constexpr double kStepMiB = 100;

    // A limit of 0 never releases.
    explicit ReleasePolicy(double limitMiB, double stepMiB = kStepMiB)
        : m_limit(limitMiB)
        , m_step(stepMiB)
    {
    }

    double limit() const { return m_limit; }

    // A load started on page with heapMiB in use by the whole process.
    void loadStarted(int page, double heapMiB)
    {
        m_figures.erase(page);
        if (m_limit <= 0)
            return;
        if (heapMiB <= m_limit) {
            m_rearmAt = 0;
            return;
        }
        if (heapMiB >= m_rearmAt)
            m_figures[page] = heapMiB;
    }

    void loadFailed(int page) { m_figures.erase(page); }
    void pageClosed(int page) { m_figures.erase(page); }

    // The load finished. True once for a load that started heavy, with the figure it started at.
    bool loadFinished(int page, double& figureMiB)
    {
        auto found = m_figures.find(page);
        if (found == m_figures.end())
            return false;
        figureMiB = found->second;
        m_figures.erase(found);
        return true;
    }

    // The release ran and left heapMiB in use.
    void released(double heapMiB) { m_rearmAt = heapMiB + m_step; }

private:
    double m_limit;
    double m_step;
    double m_rearmAt { 0 };
    std::unordered_map<int, double> m_figures;
};

} // namespace Biscotti
