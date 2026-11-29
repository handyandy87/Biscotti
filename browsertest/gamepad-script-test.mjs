// window.wiiu.gamepad's script under node, with stand-ins for the two native calls: state, events,
// listeners, a throwing listener, setMapping and releaseKeys. The page side is browsertest's on the
// console.
//
//   node browsertest/gamepad-script-test.mjs port/Source/WebKitLegacy/wiiu/GamePadScript.h
import fs from 'node:fs';

const header = fs.readFileSync(process.argv[2], 'utf8');
const source = header.slice(header.indexOf('R"JS(') + 5, header.indexOf(')JS"'));
let failures = 0;
function check(ok, name, detail) {
    console.log((ok ? 'PASS ' : 'FAIL ') + name + (detail === undefined ? '' : ': ' + detail));
    if (!ok) {
        failures++;
    }
}

const calls = [];
const make = (0, eval)(source);
const [pad, dispatch] = make(
    (name, action) => {
        calls.push('map ' + name + ' ' + action);
        return name === 'A';
    },
    (toApp) => {
        calls.push('release ' + toApp);
        return true;
    }
);

check(Object.isFrozen(pad), 'the object is frozen');
check(pad.pressed === 0 && pad.buttons.A === false && pad.sticks.left.x === 0, 'starts with nothing held');
check(!('Home' in pad.buttons), 'HOME is not a button the page sees');

const seen = [];
pad.addEventListener('buttondown', (e) => seen.push('down ' + e.button + ' ' + e.pressed));
pad.addEventListener('buttonup', (e) => seen.push('up ' + e.button + ' ' + e.pressed));
const stick = (e) => seen.push('stick ' + e.sticks.left.y + ' ' + e.sticks.right.x);
pad.addEventListener('stick', stick);
pad.addEventListener('stick', stick);
pad.onbuttondown = (e) => seen.push('on ' + e.button);

dispatch('buttondown', 'A', 0x8000, 0, 0, 0, 0);
check(pad.buttons.A === true && pad.pressed === 0x8000, 'A down shows in buttons and pressed');
dispatch('stick', null, 0x8000, 0, 0.5, -0.25, 0);
check(pad.sticks.left.y === 0.5 && pad.sticks.right.x === -0.25, 'sticks follow');
const copy = pad.sticks;
copy.left.y = 9;
check(pad.sticks.left.y === 0.5, 'sticks hands out a copy');
dispatch('buttonup', 'A', 0, 0, 0.5, -0.25, 0);
check(pad.buttons.A === false && pad.pressed === 0, 'A up');
check(seen.join('|') === 'on A|down A 32768|stick 0.5 -0.25|up A 0', 'events in order, on<type> first, a listener once', seen.join('|'));

pad.removeEventListener('stick', stick);
pad.onbuttondown = 'not a function';
check(pad.onbuttondown === null, 'a handler that is not a function is null');
seen.length = 0;
dispatch('stick', null, 0, 0, 0, 0, 0);
check(seen.length === 0, 'a removed listener hears nothing');

pad.addEventListener('buttondown', () => {
    throw new Error('page bug');
});
const after = [];
pad.addEventListener('buttondown', () => after.push('after'));
let threw = false;
try {
    dispatch('buttondown', 'B', 0x4000, 0, 0, 0, 0);
} catch (e) {
    threw = /page bug/.test(e.message);
}
check(threw && after.length === 1, 'a listener that throws doesn\'t stop the rest, and the error comes back');

check(pad.setMapping('A', 'Enter') === true && pad.setMapping('Q', 'Enter') === false, 'setMapping answers what the app says');
check(pad.releaseKeys(false) === true && pad.releaseKeys() === true, 'releaseKeys');
check(calls.join('|') === 'map A Enter|map Q Enter|release false|release true', 'native calls get strings and booleans', calls.join('|'));

console.log(failures ? failures + ' failed' : 'all passed');
process.exit(failures ? 1 : 0);
