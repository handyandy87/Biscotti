// PageDamage on the Mac: the painted page's tile damage and the scroll move. A model page gets
// scrolled, changed and repaired at random, and after each repair the view has to match a full
// paint of the page where it is. make page-damage-test runs it.

#include "PageDamage.h"

#include <cstdio>
#include <vector>

using PageDamage::Rect;
using PageDamage::Scroll;
using PageDamage::TiledDamage;

static int failures = 0;

#define CHECK(condition)                                                          \
    do {                                                                          \
        if (!(condition)) {                                                       \
            std::printf("%s:%d: failed: %s\n", __FILE__, __LINE__, #condition);   \
            ++failures;                                                           \
        }                                                                         \
    } while (0)

static uint32_t mix(uint32_t value)
{
    value ^= value >> 16;
    value *= 0x7feb352d;
    value ^= value >> 15;
    value *= 0x846ca68b;
    value ^= value >> 16;
    return value;
}

static bool contains(const Rect& rect, int x, int y)
{
    return x >= rect.x && x < rect.x + rect.width && y >= rect.y && y < rect.y + rect.height;
}

static Rect united(const Rect& a, const Rect& b)
{
    int left = std::min(a.x, b.x);
    int top = std::min(a.y, b.y);
    int right = std::max(a.x + a.width, b.x + b.width);
    int bottom = std::max(a.y + a.height, b.y + b.height);
    return { left, top, right - left, bottom - top };
}

// A view on a tall document, with a fixed bar that doesn't scroll and a scrollbar strip at the
// right that's outside the area a scroll moves, the way WebCore's fast path sees them.
struct Model {
    static constexpr int width = 300;
    static constexpr int height = 200;
    static constexpr int stride = width * 4 + 24;
    const Rect area { 0, 0, width - 10, height };
    const Rect fixedBar { 20, 150, 100, 30 };

    std::vector<uint8_t> pixels = std::vector<uint8_t>(static_cast<size_t>(stride) * height);
    TiledDamage damage;
    Scroll scroll;
    int scrollX = 0;
    int scrollY = 0;
    std::vector<std::pair<Rect, uint32_t>> changes;
    long painted = 0;

    Model()
    {
        damage.resize(width, height);
        damage.invalidate();
        repair();
    }

    uint32_t truth(int x, int y) const
    {
        if (!contains(area, x, y))
            return 0xff000000u | mix(x * 7 + y);
        if (contains(fixedBar, x, y))
            return 0xff000000u | mix(x * 131 + y * 7919 + 1);
        int documentX = x + scrollX;
        int documentY = y + scrollY;
        uint32_t value = mix(static_cast<uint32_t>(documentX * 2654435761u) ^ static_cast<uint32_t>(documentY));
        for (auto& change : changes) {
            if (contains(change.first, documentX, documentY))
                value = mix(value ^ change.second);
        }
        return value;
    }

    uint32_t& at(int x, int y) { return *reinterpret_cast<uint32_t*>(&pixels[static_cast<size_t>(y) * stride + x * 4]); }

    // The page scrolled by dx, dy: its pixels move the other way, then the fixed bar gets
    // repainted where it was and where the move put it.
    void scrollBy(int dx, int dy)
    {
        scrollX += dx;
        scrollY += dy;
        scroll.scroll(damage, -dx, -dy, area);
        Rect bar = united(fixedBar, fixedBar.moved(-dx, -dy)).intersected(area);
        damage.invalidate(bar.x, bar.y, bar.width, bar.height);
    }

    // Something in the document changed, which WebCore invalidates in view pixels.
    void change(const Rect& document, uint32_t seed)
    {
        changes.push_back({ document, seed });
        Rect view = document.moved(-scrollX, -scrollY);
        damage.invalidate(view.x, view.y, view.width, view.height);
    }

    void repair()
    {
        scroll.apply(pixels.data(), stride);
        damage.visitDamagedTiles([&](const int x, const int y, const int w, const int h) {
            for (int row = y; row < y + h; row++) {
                for (int column = x; column < x + w; column++)
                    at(column, row) = truth(column, row);
            }
            painted += static_cast<long>(w) * h;
        });
        damage.clear();
    }

    int wrongPixels()
    {
        int wrong = 0;
        for (int y = 0; y < height; y++) {
            for (int x = 0; x < width; x++)
                wrong += at(x, y) != truth(x, y);
        }
        return wrong;
    }
};

// Tiles damaged two rows apart get painted as two rects, not one over the clean row between.
static void rowsApartStayApart()
{
    TiledDamage damage;
    damage.resize(256, 256);
    damage.clear();
    damage.invalidate(0, 0, 64, 64);
    damage.invalidate(0, 128, 64, 64);
    std::vector<Rect> rects;
    damage.visitDamagedTiles([&](int x, int y, int w, int h) { rects.push_back({ x, y, w, h }); });
    CHECK(rects.size() == 2);
    long area = 0;
    for (auto& rect : rects)
        area += static_cast<long>(rect.width) * rect.height;
    CHECK(area == 2 * 64 * 64);

    // Adjacent rows with the same run still merge.
    damage.clear();
    damage.invalidate(64, 0, 64, 128);
    rects.clear();
    damage.visitDamagedTiles([&](int x, int y, int w, int h) { rects.push_back({ x, y, w, h }); });
    CHECK(rects.size() == 1);
    CHECK(rects.size() == 1 && rects[0] == (Rect { 64, 0, 64, 128 }));
}

// One small scroll paints the band it uncovered and the fixed bar, not the view.
static void smallScrollPaintsTheBand()
{
    Model model;
    model.painted = 0;
    model.scrollBy(0, 16);
    model.repair();
    CHECK(model.wrongPixels() == 0);
    CHECK(model.painted < Model::width * Model::height / 2);
}

// Scrolls in every direction, a few at a time between repairs, with changes before and after
// them, always end up matching a full paint.
static void randomScrollsMatchAFullPaint()
{
    Model model;
    uint32_t state = 12345;
    auto next = [&](int range) {
        state = state * 1664525u + 1013904223u;
        return static_cast<int>((state >> 8) % static_cast<uint32_t>(range));
    };
    long fullPaints = 0;
    for (int step = 0; step < 400; step++) {
        int operations = 1 + next(4);
        for (int i = 0; i < operations; i++) {
            switch (next(5)) {
            case 0:
                model.change({ model.scrollX + next(Model::width), model.scrollY + next(Model::height), 1 + next(80), 1 + next(80) }, state);
                break;
            case 1:
                model.scrollBy(next(31) - 15, 0);
                break;
            default:
                model.scrollBy(next(5) == 0 ? next(9) - 4 : 0, next(121) - 60);
                break;
            }
        }
        model.repair();
        fullPaints += Model::width * Model::height;
        int wrong = model.wrongPixels();
        CHECK(wrong == 0);
        if (wrong) {
            std::printf("step %d: %d pixels wrong\n", step, wrong);
            break;
        }
    }
    std::printf("page-damage-test: painted %ld of %ld pixels a full paint each time would\n", model.painted, fullPaints);
    CHECK(model.painted < fullPaints);
}

// Scrolls that add up to the area's size, and a scroll of some other area, paint everything.
static void bigOrOtherScrollsPaintEverything()
{
    Model model;
    model.scrollBy(0, 120);
    model.scrollBy(0, 120);
    CHECK(!model.scroll.pending());
    model.painted = 0;
    model.repair();
    CHECK(model.wrongPixels() == 0);
    CHECK(model.painted == Model::width * Model::height);

    TiledDamage damage;
    damage.resize(256, 256);
    damage.clear();
    Scroll scroll;
    scroll.scroll(damage, 0, -10, { 0, 0, 256, 256 });
    CHECK(scroll.pending());
    scroll.scroll(damage, 0, -10, { 0, 0, 128, 128 });
    CHECK(!scroll.pending());
    long area = 0;
    damage.visitDamagedTiles([&](int, int, int w, int h) { area += static_cast<long>(w) * h; });
    CHECK(area == 256 * 256);
}

int main()
{
    rowsApartStayApart();
    smallScrollPaintsTheBand();
    randomScrollsMatchAFullPaint();
    bigOrOtherScrollsPaintEverything();
    if (failures) {
        std::printf("page-damage-test: %d failed\n", failures);
        return 1;
    }
    std::printf("page-damage-test: all passed\n");
    return 0;
}
