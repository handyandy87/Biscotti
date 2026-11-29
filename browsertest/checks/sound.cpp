// What the apps' tap sounds get from the engine: pressableAt() says a link, a button and a div
// with cursor: pointer are pressed and plain text isn't, and a page with window.wiiu gets sound,
// whose play() and mute() reach the app's Sounds and whose mute ends with the page.

#include "browsertest.h"
#include "driver.h"

#include <string>
#include <vector>

namespace browsertest {

namespace {

class FakeSounds : public Biscotti::Sounds {
public:
    using Biscotti::Sounds::play;
    std::vector<std::string> names() override { return { "touchOn", "decide" }; }
    bool play(const std::string& name) override
    {
        played.push_back(name);
        return name == "touchOn";
    }
    void setMuted(bool on) override { muted = on; }

    std::vector<std::string> played;
    bool muted { false };
};

void sound()
{
    beginTest("sound");

    FakeSounds sounds;
    TestView test;
    test.view.setBridgeOrigins({ "file://" });
    test.view.setSounds(&sounds);
    size_t mark = test.driver.mark();
    test.driver.load(testURL("sound.html"));
    std::string rest;
    expect(test.driver.logged(mark, "sound has ", rest) && rest == "true touchOn,decide", "has(\"sound\") and the app's names", rest);

    // The boxes are 200 by 40 at x 20, from y 20, 80, 140 and 200.
    uint64_t link = test.view.pressableAt(120, 40);
    uint64_t button = test.view.pressableAt(120, 100);
    uint64_t card = test.view.pressableAt(120, 160);
    uint64_t text = test.view.pressableAt(120, 220);
    expect(link != 0, "a link is pressable");
    expect(button != 0, "a button is pressable");
    expect(card != 0, "a div with cursor: pointer is pressable");
    expect(text == 0, "plain text isn't");
    expect(link != button && button != card && link != card, "each is its own element");
    expect(test.view.pressableAt(120, 45) == link, "the same element gives the same number");

    expect(test.driver.run("console.log('sound play ' + wiiu.sound.play('touchOn') + ' ' + wiiu.sound.play('nope'))", "sound play ", rest)
            && rest == "true false",
        "play() answers what the app's play() did", rest);
    expect(sounds.played.size() == 2 && sounds.played[0] == "touchOn" && sounds.played[1] == "nope", "play() reaches the app with the name");
    expect(test.driver.run("wiiu.sound.mute(true); console.log('sound muted')", "sound muted", rest) && sounds.muted, "mute(true) reaches the app");
    mark = test.driver.mark();
    test.driver.load(testURL("sound.html"));
    expect(test.driver.logged(mark, "sound has ", rest) && !sounds.muted, "the next page starts unmuted");

    test.view.setSounds(nullptr);
    expect(test.driver.run("console.log('sound after ' + wiiu.sound.play('touchOn'))", "sound after ", rest) && rest == "false",
        "after the app takes its Sounds off, play() does nothing", rest);
    mark = test.driver.mark();
    test.driver.load(testURL("sound.html"));
    expect(test.driver.logged(mark, "sound has ", rest) && rest == "false none", "a page loaded without Sounds has no sound", rest);
}

CheckSet checks(858, sound);

} // namespace

} // namespace browsertest
