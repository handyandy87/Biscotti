/*
 * window.wiiu.videoplayer: the page's side of the full-screen player, the way the Wii U browser has
 * it. viewMode reads and sets which screens the video is on, 1 for the TV alone with the page on
 * the GamePad and 0 for the video on the GamePad too, and end() closes the player and says
 * whether there was one. The page's other half is the wiiu_videoplayer_end event, which the
 * engine fires at the video element (Tab::videoPlayerEnded) and which doesn't bubble.
 *
 * Plain C++, so the Mac can print the script and run it. The Driver is the app's: it answers the
 * page's calls from inside the page's script, so it notes what was asked and the app's loop does it.
 *
 * Provisional.
 */

#pragma once

namespace Biscotti {
namespace VideoMode {

constexpr int kVersion = 1;

class Driver {
public:
    virtual ~Driver() = default;
    // 1 while a full-screen player has this page's video on the TV alone, otherwise 0.
    virtual int viewMode() = 0;
    // Asks for mode 0 or 1. Does nothing while this page has no player.
    virtual void setViewMode(int mode) = 0;
    // Asks for the player to close. True when this page had one.
    virtual bool end() = 0;
};

// A function of (wiiu, native) that defines videoplayer on wiiu, read-only. native is called as
// native("viewMode"), native("setViewMode", mode) and native("end"). A call that throws, or sets
// anything but 0 or 1, does nothing.
inline const char* script()
{
    return R"JS((function (wiiu, native) {
    function call(op, value) {
        try {
            return native(op, value);
        } catch (error) {
            return undefined;
        }
    }
    var videoplayer = {};
    Object.defineProperty(videoplayer, "viewMode", {
        get: function () { return call("viewMode") === 1 ? 1 : 0; },
        set: function (value) {
            var mode;
            try {
                mode = value | 0;
            } catch (error) {
                return;
            }
            if (mode === 0 || mode === 1)
                call("setViewMode", mode);
        },
        enumerable: true
    });
    Object.defineProperty(videoplayer, "end", {
        value: function end() { return call("end") === true; },
        enumerable: true
    });
    Object.freeze(videoplayer);
    Object.defineProperty(wiiu, "videoplayer", { value: videoplayer, enumerable: true });
}))JS";
}

} // namespace VideoMode
} // namespace Biscotti
