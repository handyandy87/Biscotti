// WiimoteKeyboardSamples on the Mac: a status a frame with every trigger and release since the last
// take, the extension's own, and a reset. make wiimote-keyboard-test runs it.

#include "WiimoteKeyboardSamples.h"

#include <cstdio>

using namespace Present;

static int failures = 0;

#define CHECK(condition)                                                    \
    do {                                                                    \
        if (!(condition)) {                                                 \
            std::printf("%s:%d: %s\n", __FILE__, __LINE__, #condition);     \
            ++failures;                                                     \
        }                                                                   \
    } while (0)

// KPADStatus's member names, the ones the keeper touches.
struct Stand {
    uint32_t hold { 0 }, trigger { 0 }, release { 0 };
    uint8_t extensionType { 0 };
    struct Ext {
        uint32_t hold { 0 }, trigger { 0 }, release { 0 };
    } nunchuk, classic, pro;
};

static Stand sample(uint32_t hold, uint32_t trigger, uint32_t release)
{
    Stand s;
    s.hold = hold;
    s.trigger = trigger;
    s.release = release;
    return s;
}

static void pressBetweenFrames()
{
    WiimoteKeyboardSamples<Stand> keeper;
    Stand out;
    CHECK(!keeper.take(0, out));
    // Newest first: the press came and went inside one batch, so the newest sample holds nothing.
    Stand batch[3] = { sample(0, 0, 0x0800), sample(0x0800, 0, 0), sample(0x0800, 0x0800, 0) };
    keeper.feed(0, batch, 3);
    CHECK(keeper.take(0, out));
    CHECK(out.hold == 0 && out.trigger == 0x0800 && out.release == 0x0800);
    // The next take has nothing new, and the status is still the newest.
    CHECK(keeper.take(0, out) && out.trigger == 0 && out.release == 0 && out.hold == 0);
    // Batches between takes add up.
    Stand held = sample(0x0001, 0x0001, 0);
    keeper.feed(0, &held, 1);
    Stand more = sample(0x0001, 0, 0);
    keeper.feed(0, &more, 1);
    Stand let = sample(0, 0, 0x0001);
    keeper.feed(0, &let, 1);
    CHECK(keeper.take(0, out) && out.trigger == 0x0001 && out.release == 0x0001 && out.hold == 0);
    CHECK(keeper.fed(0) == 4 && keeper.fed(1) == 0);
}

static void extensionsAndChannels()
{
    WiimoteKeyboardSamples<Stand> keeper;
    Stand out;
    Stand pro = sample(0, 0, 0);
    pro.extensionType = WiimoteExtension::Pro;
    pro.pro.hold = 0x10;
    pro.pro.trigger = 0x10;
    Stand later = pro;
    later.pro.trigger = 0;
    later.pro.release = 0x20;
    Stand batch[2] = { later, pro };
    keeper.feed(2, batch, 2);
    CHECK(!keeper.take(1, out));
    CHECK(keeper.take(2, out) && out.pro.trigger == 0x10 && out.pro.release == 0x20 && out.pro.hold == 0x10);
    CHECK(out.nunchuk.trigger == 0 && out.classic.trigger == 0);
    Stand nunchuk = sample(0, 0, 0);
    nunchuk.extensionType = WiimoteExtension::MotionPlusNunchuk;
    nunchuk.nunchuk.trigger = 0x2000;
    keeper.feed(3, &nunchuk, 1);
    CHECK(keeper.take(3, out) && out.nunchuk.trigger == 0x2000 && out.pro.trigger == 0);
    // A core remote's extension fields stay whatever they were.
    Stand core = sample(0x0800, 0x0800, 0);
    keeper.feed(0, &core, 1);
    CHECK(keeper.take(0, out) && out.trigger == 0x0800);
    // Out of range channels and an empty batch do nothing.
    keeper.feed(4, &core, 1);
    keeper.feed(-1, &core, 1);
    keeper.feed(1, &core, 0);
    CHECK(!keeper.take(4, out) && !keeper.take(1, out));
}

static void resets()
{
    WiimoteKeyboardSamples<Stand> keeper;
    Stand out;
    Stand s = sample(1, 1, 0);
    keeper.feed(0, &s, 1);
    keeper.reset(0);
    CHECK(!keeper.take(0, out) && keeper.fed(0) == 0);
    keeper.feed(0, &s, 1);
    CHECK(keeper.take(0, out) && out.trigger == 1);
}

int main()
{
    pressBetweenFrames();
    extensionsAndChannels();
    resets();
    if (failures) {
        std::printf("wiimote-keyboard-test: %d failed\n", failures);
        return 1;
    }
    std::printf("wiimote-keyboard-test: all passed\n");
    return 0;
}
