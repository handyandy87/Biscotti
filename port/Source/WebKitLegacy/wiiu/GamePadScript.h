/*
 * The script behind window.wiiu.gamepad, plain C++ so the Mac can run it under node. It's a function
 * of (setMapping, releaseKeys), the two native calls, that gives back [gamepad, dispatch]: the object
 * for window.wiiu.gamepad and the function the engine thread calls with each change, as
 * dispatch(type, button name or null, pressed mask, left x, left y, right x, right y).
 *
 * The object:
 *   buttons             names to booleans, every button the app hands on
 *   pressed             the mask of VPAD bits held
 *   sticks              { left: { x, y }, right: { x, y } }, -1 to 1, up and right positive
 *   addEventListener(type, listener), removeEventListener(type, listener)
 *   onbuttondown, onbuttonup, onstick
 *   setMapping(name, action), releaseKeys(toApp)
 * Each event is { type, button, pressed, sticks }, button null for a stick event.
 */

#pragma once

namespace Biscotti {

inline const char* gamePadScript()
{
    return R"JS((function (nativeSetMapping, nativeReleaseKeys) {
    var names = ["A", "B", "X", "Y", "Left", "Right", "Up", "Down", "L", "R", "ZL", "ZR", "Plus", "Minus",
        "LeftStickPress", "RightStickPress"];
    var buttons = {};
    names.forEach(function (name) { buttons[name] = false; });
    var sticks = { left: { x: 0, y: 0 }, right: { x: 0, y: 0 } };
    var pressed = 0;
    var listeners = { buttondown: [], buttonup: [], stick: [] };
    var gamepad = {};
    function snapshot() {
        return { left: { x: sticks.left.x, y: sticks.left.y }, right: { x: sticks.right.x, y: sticks.right.y } };
    }
    Object.defineProperty(gamepad, "buttons", { enumerable: true, get: function () {
        var copy = {};
        names.forEach(function (name) { copy[name] = buttons[name]; });
        return copy;
    } });
    Object.defineProperty(gamepad, "pressed", { enumerable: true, get: function () { return pressed; } });
    Object.defineProperty(gamepad, "sticks", { enumerable: true, get: snapshot });
    ["onbuttondown", "onbuttonup", "onstick"].forEach(function (name) {
        var handler = null;
        Object.defineProperty(gamepad, name, { enumerable: true,
            get: function () { return handler; },
            set: function (value) { handler = typeof value == "function" ? value : null; } });
    });
    gamepad.addEventListener = function (type, listener) {
        var list = listeners[type];
        if (list && typeof listener == "function" && list.indexOf(listener) < 0)
            list.push(listener);
    };
    gamepad.removeEventListener = function (type, listener) {
        var list = listeners[type];
        var at = list ? list.indexOf(listener) : -1;
        if (at >= 0)
            list.splice(at, 1);
    };
    gamepad.setMapping = function (name, action) {
        return !!nativeSetMapping(String(name), String(action));
    };
    gamepad.releaseKeys = function (toApp) {
        return !!nativeReleaseKeys(toApp === undefined ? true : !!toApp);
    };
    Object.freeze(gamepad);
    function dispatch(type, name, mask, lx, ly, rx, ry) {
        pressed = mask;
        if (name !== null && Object.prototype.hasOwnProperty.call(buttons, name))
            buttons[name] = type == "buttondown";
        sticks = { left: { x: lx, y: ly }, right: { x: rx, y: ry } };
        var event = { type: type, button: name, pressed: mask, sticks: snapshot() };
        var handler = gamepad["on" + type];
        var list = (listeners[type] || []).slice();
        if (handler)
            list.unshift(handler);
        var failure = null;
        list.forEach(function (listener) {
            try {
                listener.call(gamepad, event);
            } catch (error) {
                failure = failure || error;
            }
        });
        if (failure)
            throw failure;
    }
    return [gamepad, dispatch];
}))JS";
}

} // namespace Biscotti
