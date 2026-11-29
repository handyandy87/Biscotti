// Runs the videoplayer script against a stand-in for the app's native function, the way the engine
// calls it: native("viewMode"), native("setViewMode", mode) and native("end").
//
//   node videomode-test.js script.js

'use strict';

const fs = require('fs');
const vm = require('vm');

let failures = 0;
function check(ok, name, detail) {
    console.log((ok ? 'PASS ' : 'FAIL ') + name + (detail ? ': ' + detail : ''));
    if (!ok) failures++;
}

const source = fs.readFileSync(process.argv[2], 'utf8');

// A player the page can read and ask things of, as the app's driver does.
function app(open, tvOnly) {
    const state = { open, tvOnly, sets: [], ends: 0, throws: false };
    state.native = function (op, value) {
        if (state.throws) throw new Error('native failed');
        if (op === 'viewMode') return state.open && state.tvOnly ? 1 : 0;
        if (op === 'setViewMode') {
            state.sets.push(value);
            if (state.open) state.tvOnly = value === 1;
            return undefined;
        }
        if (op === 'end') {
            if (!state.open) return false;
            state.ends++;
            state.open = false;
            return true;
        }
        return undefined;
    };
    return state;
}

function page(state) {
    const wiiu = {};
    const context = vm.createContext({});
    vm.runInContext(source, context)(wiiu, state.native);
    return wiiu;
}

{
    const state = app(true, false);
    const wiiu = page(state);
    const vp = wiiu.videoplayer;
    check(vp && typeof vp === 'object', 'wiiu.videoplayer is an object');
    const d = Object.getOwnPropertyDescriptor(wiiu, 'videoplayer');
    check(d && d.writable === false && d.configurable === false && d.enumerable === true, 'videoplayer is read-only and can\'t be deleted');
    check(vp.viewMode === 0, 'viewMode reads 0 with the video on the GamePad');
    vp.viewMode = 1;
    check(state.sets.join() === '1' && vp.viewMode === 1, 'setting 1 reaches the app and reads back');
    vp.viewMode = 0;
    check(vp.viewMode === 0, 'setting 0 puts it back');
    check(typeof vp.end === 'function', 'end is a function');
    check(vp.end() === true && state.ends === 1, 'end() with a player says true and reaches the app once');
    check(vp.end() === false && state.ends === 1, 'end() once it\'s over says false and does nothing');
    check(Object.keys(vp).join() === 'viewMode,end', 'viewMode and end are the members', Object.keys(vp).join());
    try { vp.end = 5; } catch (error) { /* strict mode says so, sloppy mode ignores it */ }
    try { vp.extra = 1; } catch (error) { /* the same */ }
    check(typeof vp.end === 'function' && !('extra' in vp), 'the object can\'t be changed or added to');
}

{
    // Values the setter turns away, and values it converts the way a long does.
    const state = app(true, false);
    const vp = page(state).videoplayer;
    [2, -1, 100, 1.9e10 + 5].forEach((v) => { vp.viewMode = v; });
    check(state.sets.join() === '', 'values outside 0 and 1 never reach the app', state.sets.join());
    ['1', 1.9, true, [1]].forEach((v) => { vp.viewMode = v; });
    check(state.sets.join() === '1,1,1,1', 'a string, a fraction, true and [1] convert to 1', state.sets.join());
    state.sets.length = 0;
    [0, '0', null, undefined, NaN, false, 0.5, -0.5].forEach((v) => { vp.viewMode = v; });
    check(state.sets.join() === '0,0,0,0,0,0,0,0', 'zero-ish values convert to 0', state.sets.join());
    let threw = false;
    try {
        vp.viewMode = Symbol('x');
        vp.viewMode = { valueOf() { throw new Error('no'); } };
    } catch (error) {
        threw = true;
    }
    check(!threw, 'a value that can\'t convert doesn\'t throw');
}

{
    // No player: the page can call all of it and nothing happens.
    const state = app(false, false);
    const vp = page(state).videoplayer;
    vp.viewMode = 1;
    check(vp.viewMode === 0, 'with no player viewMode reads 0 after a set');
    check(vp.end() === false, 'with no player end() says false');
}

{
    // The app's function failing never reaches the page.
    const state = app(true, true);
    const vp = page(state).videoplayer;
    state.throws = true;
    let threw = false;
    let mode, ended;
    try {
        vp.viewMode = 0;
        mode = vp.viewMode;
        ended = vp.end();
    } catch (error) {
        threw = true;
    }
    check(!threw && mode === 0 && ended === false, 'a native call that throws reads 0, ends nothing and doesn\'t throw');
}

{
    // The app answering with something odd still reads as 0 or 1 and true or false.
    const wiiu = {};
    const context = vm.createContext({});
    vm.runInContext(source, context)(wiiu, (op) => (op === 'end' ? 'yes' : 7));
    check(wiiu.videoplayer.viewMode === 0 && wiiu.videoplayer.end() === false, 'anything but 1 reads 0, anything but true is false');
}

if (failures) {
    console.log(failures + ' failed');
    process.exit(1);
}
console.log('all passed');
