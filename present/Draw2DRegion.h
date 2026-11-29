// The bookkeeping under Biscotti::Canvas that needs no cairo and no GPU: integer boxes, the region
// a canvas changed since its last upload, and its clip stack. Header only, so the Mac tests build
// it alone.
//
// Provisional.

#pragma once

#include <algorithm>
#include <vector>

namespace Biscotti {

// A box in a canvas's pixels. Empty when either side is 0 or less. Provisional.
struct Box {
    int x { 0 };
    int y { 0 };
    int width { 0 };
    int height { 0 };

    bool empty() const { return width <= 0 || height <= 0; }
    int right() const { return x + width; }
    int bottom() const { return y + height; }
};

inline Box intersect(const Box& a, const Box& b)
{
    int left = std::max(a.x, b.x);
    int top = std::max(a.y, b.y);
    int right = std::min(a.right(), b.right());
    int bottom = std::min(a.bottom(), b.bottom());
    if (right <= left || bottom <= top)
        return { };
    return { left, top, right - left, bottom - top };
}

inline Box unite(const Box& a, const Box& b)
{
    if (a.empty())
        return b;
    if (b.empty())
        return a;
    int left = std::min(a.x, b.x);
    int top = std::min(a.y, b.y);
    return { left, top, std::max(a.right(), b.right()) - left, std::max(a.bottom(), b.bottom()) - top };
}

// Whether two boxes overlap or share an edge, so one box holds both with nothing extra.
inline bool touches(const Box& a, const Box& b)
{
    return a.x <= b.right() && b.x <= a.right() && a.y <= b.bottom() && b.y <= a.bottom();
}

// A row range, top to bottom, bottom left out.
struct RowSpan {
    int top { 0 };
    int bottom { 0 };
};

// spans sorted and merged where they touch, and past most of them one span around all. The rows a
// screen holds for the GPU go through this, so a GPU that stays away doesn't make the list grow
// every frame.
inline void mergeRowSpans(std::vector<RowSpan>& spans, size_t most)
{
    std::sort(spans.begin(), spans.end(), [](const RowSpan& a, const RowSpan& b) { return a.top < b.top; });
    std::vector<RowSpan> merged;
    for (const RowSpan& span : spans) {
        if (!merged.empty() && span.top <= merged.back().bottom)
            merged.back().bottom = std::max(merged.back().bottom, span.bottom);
        else
            merged.push_back(span);
    }
    if (merged.size() > most && most) {
        RowSpan all { merged.front().top, merged.back().bottom };
        merged.assign(1, all);
    }
    spans.swap(merged);
}

// What a canvas changed: boxes cut to the canvas, with boxes that touch merged. Past kMostBoxes it
// keeps one box around everything, so a busy frame costs one upload, not hundreds.
class DirtyRegion {
public:
    static constexpr size_t kMostBoxes = 8;

    DirtyRegion(int width, int height)
        : m_bounds { 0, 0, width, height }
    {
    }

    void add(const Box& box)
    {
        Box added = intersect(box, m_bounds);
        if (added.empty())
            return;
        // A merged box can touch ones it didn't before, so merge until nothing does.
        bool merged = true;
        while (merged) {
            merged = false;
            for (size_t i = 0; i < m_boxes.size(); ++i) {
                if (touches(m_boxes[i], added)) {
                    added = unite(m_boxes[i], added);
                    m_boxes.erase(m_boxes.begin() + i);
                    merged = true;
                    break;
                }
            }
        }
        m_boxes.push_back(added);
        if (m_boxes.size() > kMostBoxes) {
            Box all;
            for (const Box& one : m_boxes)
                all = unite(all, one);
            m_boxes.assign(1, all);
        }
    }

    void addAll() { add(m_bounds); }

    bool empty() const { return m_boxes.empty(); }
    const std::vector<Box>& boxes() const { return m_boxes; }

    Box bounds() const
    {
        Box all;
        for (const Box& one : m_boxes)
            all = unite(all, one);
        return all;
    }

    // The rows the boxes cover, sorted and merged, which is what gets flushed to the GPU, since a
    // texture's rows sit end to end in memory.
    std::vector<RowSpan> rows() const
    {
        std::vector<RowSpan> spans;
        for (const Box& one : m_boxes)
            spans.push_back({ one.y, one.bottom() });
        std::sort(spans.begin(), spans.end(), [](const RowSpan& a, const RowSpan& b) { return a.top < b.top; });
        std::vector<RowSpan> merged;
        for (const RowSpan& span : spans) {
            if (!merged.empty() && span.top <= merged.back().bottom)
                merged.back().bottom = std::max(merged.back().bottom, span.bottom);
            else
                merged.push_back(span);
        }
        return merged;
    }

    void clear() { m_boxes.clear(); }

private:
    Box m_bounds;
    std::vector<Box> m_boxes;
};

// The canvas's clips: each push cuts the one before it, and the bottom one is the whole canvas,
// which pop never takes off.
class ClipStack {
public:
    ClipStack(int width, int height)
        : m_boxes { Box { 0, 0, width, height } }
    {
    }

    void push(const Box& box) { m_boxes.push_back(intersect(m_boxes.back(), box)); }

    // False with nothing pushed.
    bool pop()
    {
        if (m_boxes.size() == 1)
            return false;
        m_boxes.pop_back();
        return true;
    }

    const Box& current() const { return m_boxes.back(); }
    size_t depth() const { return m_boxes.size() - 1; }

private:
    std::vector<Box> m_boxes;
};

} // namespace Biscotti
