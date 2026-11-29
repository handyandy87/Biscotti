// What a page with window.wiiu gets of the app leaving: exit() and app.exit() reaching the app's
// callback once each, has("exit") following whether the app answers it, window.wiiu.app's members,
// a color key arriving as an engine key, and the pointer leaving the view when a touch ends, which
// is what takes :hover and mouseenter's state off an element after a tap.

#include "browsertest.h"
#include "driver.h"

#include <string>

namespace browsertest {

namespace {

void lifecycle()
{
    beginTest("lifecycle");

    {
        Driver driver;
        auto client = driver.client();
        unsigned exits = 0;
        client.exitRequested = [&exits] { ++exits; };
        Biscotti::View view(viewWidth(), viewHeight(), std::move(client));
        driver.attach(view);
        view.setBridgeOrigins({ "file://" });
        size_t mark = driver.mark();
        driver.load(testURL("lifecycle.html"));
        std::string rest;
        expect(driver.logged(mark, "lifecycle exit ", rest) && rest == "has function", "the app answers exit: has(\"exit\") and a function", rest);
        expect(driver.logged(mark, "lifecycle foreground ", rest) && rest == "true", "foreground is true on a page that just loaded", rest);
        expect(driver.run("window.wiiu.exit(); console.log('lifecycle called')", "lifecycle called", rest) && exits == 1,
            "wiiu.exit() reaches the app's callback once", std::to_string(exits));

        expect(driver.run("var a = window.wiiu.app; console.log('lifecycle app ' + [a.version, a.state, typeof a.exit, window.wiiu.has('app.exit'),"
                          " window.wiiu.has('app.keys'), a.keys.ColorF0Red, a.keys.MediaPlayPause, Object.isFrozen(a.keys)].join(' '))",
                   "lifecycle app ", rest)
                && rest == "1 running function true true 403 415 true",
            "window.wiiu.app has version 1, running, exit and the key map", rest);
        expect(driver.run("console.log('lifecycle address ' + (/^\\d+\\.\\d+\\.\\d+\\.\\d+$/.test(window.wiiu.app.address) ? 'dotted' : 'empty ' + JSON.stringify(window.wiiu.app.address)))",
                   "lifecycle address ", rest)
                && (rest == "dotted" || rest == "empty \"\""),
            "app.address is a dotted address, or empty with no link", rest);
        expect(driver.run("window.wiiu.app.exit(); console.log('lifecycle app called')", "lifecycle app called", rest) && exits == 2,
            "app.exit() reaches the same callback", std::to_string(exits));
        driver.run("document.addEventListener('keydown', function (e) { console.log('lifecycle key ' + e.key + ' ' + e.keyCode + ' ' + e.isTrusted); });"
                   " console.log('lifecycle listening')",
            "lifecycle listening", rest);
        mark = driver.mark();
        view.key(Biscotti::Key::ColorF0Red, true);
        view.key(Biscotti::Key::ColorF0Red, false);
        expect(driver.logged(mark, "lifecycle key ", rest) && rest == "ColorF0Red 403 true", "the red key is an engine key with code 403", rest);
        // A tap on the box and the finger lifting, the way the GamePad sends it.
        mark = driver.mark();
        view.pointer(Biscotti::Pointer::Down, 50, 50);
        view.pointer(Biscotti::Pointer::Up, 50, 50);
        expect(driver.logged(mark, "lifecycle enter", rest), "a tap makes the page see the pointer enter the box");
        mark = driver.mark();
        view.pointer(Biscotti::Pointer::Leave, 50, 50);
        expect(driver.logged(mark, "lifecycle leave", rest), "Pointer::Leave makes the page see the pointer leave the box");
        driver.detach();
    }

    {
        TestView test;
        test.view.setBridgeOrigins({ "file://" });
        size_t mark = test.driver.mark();
        test.driver.load(testURL("lifecycle.html"));
        std::string rest;
        expect(test.driver.logged(mark, "lifecycle exit ", rest) && rest == "none undefined", "an app that doesn't answer exit has no exit on the page", rest);
        expect(test.driver.run("console.log('lifecycle app exit ' + typeof window.wiiu.app.exit + ' ' + window.wiiu.has('app.exit'))", "lifecycle app exit ", rest)
                && rest == "undefined false",
            "and no app.exit either", rest);
    }
}

CheckSet checks(855, lifecycle);

} // namespace

} // namespace browsertest
