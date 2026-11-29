// Biscotti2D's dirty region and clip stack: boxes cut to the canvas, touching boxes merged, the cap
// that folds everything into one box, row spans, and clips that only ever shrink.

#include "Draw2DRegion.h"

#include <cstdio>

namespace {

int failures = 0;

// Variadic, so a braced box in the condition stays one argument.
#define CHECK(...)                                                          \
    do {                                                                    \
        if (!(__VA_ARGS__)) {                                               \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #__VA_ARGS__); \
            ++failures;                                                     \
        }                                                                   \
    } while (0)

bool same(const Biscotti::Box& a, const Biscotti::Box& b)
{
    return a.x == b.x && a.y == b.y && a.width == b.width && a.height == b.height;
}

void boxes()
{
    using Biscotti::Box;
    CHECK(Box { }.empty());
    CHECK(Box { 3, 3, 0, 5 }.empty());
    CHECK(same(Biscotti::intersect({ 0, 0, 10, 10 }, { 5, 5, 10, 10 }), { 5, 5, 5, 5 }));
    CHECK(Biscotti::intersect({ 0, 0, 10, 10 }, { 10, 0, 5, 5 }).empty());
    CHECK(same(Biscotti::unite({ 0, 0, 2, 2 }, { 8, 8, 2, 2 }), { 0, 0, 10, 10 }));
    CHECK(same(Biscotti::unite({ }, { 8, 8, 2, 2 }), { 8, 8, 2, 2 }));
    CHECK(Biscotti::touches({ 0, 0, 10, 10 }, { 10, 0, 5, 5 }));
    CHECK(!Biscotti::touches({ 0, 0, 10, 10 }, { 11, 0, 5, 5 }));
}

void dirty()
{
    Biscotti::DirtyRegion region(100, 50);
    CHECK(region.empty());
    region.add({ -10, -10, 20, 20 });
    CHECK(region.boxes().size() == 1);
    CHECK(same(region.boxes()[0], { 0, 0, 10, 10 }));
    // Off the canvas: nothing.
    region.add({ 200, 0, 10, 10 });
    region.add({ 0, 60, 10, 10 });
    CHECK(region.boxes().size() == 1);
    // Apart, then a box that touches both, which merges all three.
    region.add({ 20, 0, 10, 10 });
    CHECK(region.boxes().size() == 2);
    region.add({ 10, 5, 10, 2 });
    CHECK(region.boxes().size() == 1);
    CHECK(same(region.bounds(), { 0, 0, 30, 10 }));
    region.clear();
    CHECK(region.empty());

    // Past the cap, one box around everything.
    for (int i = 0; i < 9; ++i)
        region.add({ i * 10, i * 5, 2, 2 });
    CHECK(region.boxes().size() == 1);
    CHECK(same(region.boxes()[0], { 0, 0, 82, 42 }));
    region.clear();
    for (int i = 0; i < 8; ++i)
        region.add({ i * 10, 0, 2, 2 });
    CHECK(region.boxes().size() == 8);

    region.clear();
    region.addAll();
    CHECK(same(region.bounds(), { 0, 0, 100, 50 }));
}

void rows()
{
    Biscotti::DirtyRegion region(100, 100);
    region.add({ 0, 40, 5, 10 });
    region.add({ 50, 0, 5, 10 });
    region.add({ 80, 45, 5, 20 });
    region.add({ 20, 90, 5, 5 });
    auto spans = region.rows();
    CHECK(spans.size() == 3);
    CHECK(spans.size() == 3 && spans[0].top == 0 && spans[0].bottom == 10);
    CHECK(spans.size() == 3 && spans[1].top == 40 && spans[1].bottom == 65);
    CHECK(spans.size() == 3 && spans[2].top == 90 && spans[2].bottom == 95);
    // Spans that meet end to end become one.
    Biscotti::DirtyRegion meeting(100, 100);
    meeting.add({ 0, 0, 5, 10 });
    meeting.add({ 50, 10, 5, 10 });
    auto joined = meeting.rows();
    CHECK(joined.size() == 1 && joined[0].top == 0 && joined[0].bottom == 20);
}

void clips()
{
    Biscotti::ClipStack stack(100, 50);
    CHECK(stack.depth() == 0);
    CHECK(same(stack.current(), { 0, 0, 100, 50 }));
    CHECK(!stack.pop());
    stack.push({ 10, 10, 200, 20 });
    CHECK(same(stack.current(), { 10, 10, 90, 20 }));
    stack.push({ 0, 0, 20, 20 });
    CHECK(same(stack.current(), { 10, 10, 10, 10 }));
    stack.push({ 50, 50, 5, 5 });
    CHECK(stack.current().empty());
    CHECK(stack.depth() == 3);
    CHECK(stack.pop());
    CHECK(stack.pop());
    CHECK(same(stack.current(), { 10, 10, 90, 20 }));
    CHECK(stack.pop());
    CHECK(!stack.pop());
    CHECK(same(stack.current(), { 0, 0, 100, 50 }));
}

void spans()
{
    std::vector<Biscotti::RowSpan> held;
    for (int i = 0; i < 200; ++i)
        held.push_back({ i * 2, i * 2 + 1 });
    Biscotti::mergeRowSpans(held, 64);
    CHECK(held.size() == 1);
    CHECK(held[0].top == 0 && held[0].bottom == 399);

    held = { { 40, 50 }, { 0, 10 }, { 10, 20 }, { 100, 120 } };
    Biscotti::mergeRowSpans(held, 64);
    CHECK(held.size() == 3);
    CHECK(held[0].top == 0 && held[0].bottom == 20);
    CHECK(held[1].top == 40 && held[2].top == 100);

    held.clear();
    Biscotti::mergeRowSpans(held, 64);
    CHECK(held.empty());
}

} // namespace

int main()
{
    boxes();
    dirty();
    rows();
    clips();
    spans();
    if (failures) {
        fprintf(stderr, "draw2d-region-test: %d failed\n", failures);
        return 1;
    }
    printf("draw2d-region-test: passed\n");
    return 0;
}
