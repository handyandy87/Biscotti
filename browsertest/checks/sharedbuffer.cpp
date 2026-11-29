// Two Tabs painting into one pixel buffer, the way an app that shows one tab at a time can run
// them: the Tab shown again repaints all of it, over whatever the other one left there.

#include "browsertest.h"

#include "BiscottiBrowsing.h"

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

namespace browsertest {

namespace {

using Biscotti::Tab;
using Biscotti::ViewClient;

void sharedBuffer()
{
    beginTest("sharedbuffer");
    int width = viewWidth();
    int height = viewHeight();
    std::vector<uint32_t> buffer(width * height);
    unsigned redLoads = 0;
    unsigned blueLoads = 0;
    auto counting = [](unsigned& loads) {
        ViewClient client;
        client.loadFinished = [&loads] { ++loads; };
        return client;
    };
    // Neither Tab is watched, so only these checks paint them.
    Tab red(width, height, counting(redLoads), { }, buffer.data(), width * 4);
    Tab blue(width, height, counting(blueLoads), { }, buffer.data(), width * 4);
    red.view().loadHTML("<body style='background: #ff0000'></body>", testURL("red.html"));
    blue.view().loadHTML("<body style='background: #0000ff'></body>", testURL("blue.html"));
    expect(waitFor([&] { return redLoads && blueLoads; }, 10), "both pages load");

    // Hides one Tab, shows the other and paints it, then counts the pixels that aren't color.
    auto show = [&](Tab& shown, Tab& hidden, uint32_t color) {
        hidden.setVisible(false);
        shown.setVisible(true);
        shown.view().paint([](const uint32_t*, int, int, int, int, int) { });
        return std::count_if(buffer.begin(), buffer.end(), [&](uint32_t pixel) { return (pixel & 0xffffff) != color; });
    };
    auto wrong = show(blue, red, 0x0000ff);
    expect(!wrong, "the blue Tab fills the buffer", std::to_string(wrong) + " pixels aren't blue");
    wrong = show(red, blue, 0xff0000);
    expect(!wrong, "then the red one", std::to_string(wrong) + " pixels aren't red");
    wrong = show(blue, red, 0x0000ff);
    expect(!wrong, "and the blue one again, over the red", std::to_string(wrong) + " pixels aren't blue");
}

CheckSet checks(700, sharedBuffer);

} // namespace

} // namespace browsertest
