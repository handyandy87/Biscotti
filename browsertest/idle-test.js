// Runs the idle script the way the engine calls it, against a stand-in window, with stand-ins for
// the app's three native calls: state, keepAwake() taking a boolean, setCard() taking four strings,
// the object read-only but for onchange, and the notify function the engine calls on a change.
//
//   node idle-test.js script.js

'use strict';

const fs = require('fs');
const vm = require('vm');

let failures = 0;
function check(ok, name, detail) {
    console.log((ok ? 'PASS ' : 'FAIL ') + name + (detail ? ': ' + detail : ''));
    if (!ok) failures++;
}

const source = fs.readFileSync(process.argv[2], 'utf8');

function run() {
    const events = [];
    class CustomEvent {
        constructor(type, init) {
            this.type = type;
            this.detail = init && init.detail;
        }
    }
    const win = {
        CustomEvent,
        dispatchEvent(event) {
            if (this !== win) throw new Error('dispatchEvent called on something else');
            events.push(event);
            return true;
        }
    };
    win.window = win;
    const app = { state: 'active', holds: [], cards: [] };
    const wiiu = {};
    const context = vm.createContext({ window: win });
    const install = vm.runInContext(source, context);
    const notify = install(wiiu, () => app.state, (on) => { app.holds.push(on); },
        (title, artist, album, artUrl) => { app.cards.push([title, artist, album, artUrl]); });
    return { wiiu, app, events, notify };
}

{
    const t = run();
    const idle = t.wiiu.idle;
    check(typeof idle === 'object', 'wiiu.idle is an object');
    check(idle.version === 1, 'version is 1', String(idle.version));
    check(typeof t.notify === 'function', 'the script hands back notify');

    check(idle.state === 'active', 'state is the app\'s', idle.state);
    t.app.state = 'screensaver';
    check(idle.state === 'screensaver', 'state follows the app at each read', idle.state);
    t.app.state = 'something else';
    check(idle.state === 'active', 'a state it doesn\'t know reads as active', idle.state);

    idle.keepAwake();
    idle.keepAwake(true);
    idle.keepAwake(false);
    idle.keepAwake(0);
    idle.keepAwake('yes');
    check(JSON.stringify(t.app.holds) === '[true,true,false,false,true]', 'keepAwake() hands the app a boolean, true with nothing',
        JSON.stringify(t.app.holds));

    idle.setCard({ title: 'Song', artist: 'A, B', album: 'Record', artUrl: 'https://i.scdn.co/image/x' });
    idle.setCard({ title: 'Only', artist: null });
    idle.setCard({ title: 7, album: undefined, artUrl: { toString() { return 'u'; } } });
    idle.setCard('Song');
    idle.setCard(null);
    idle.setCard();
    check(JSON.stringify(t.app.cards) === JSON.stringify([
        ['Song', 'A, B', 'Record', 'https://i.scdn.co/image/x'],
        ['Only', '', '', ''],
        ['7', '', '', 'u'],
    ]), 'setCard() hands the app four strings, "" for a missing one, and ignores what isn\'t an object', JSON.stringify(t.app.cards));

    idle.setCard({ title: 'x'.repeat(5000), artist: 'y'.repeat(257), album: 'z'.repeat(256), artUrl: 'u'.repeat(5000) });
    const last = t.app.cards[t.app.cards.length - 1];
    check(last[0].length === 256 && last[1].length === 256 && last[2].length === 256 && last[3].length === 1024,
        'setCard() cuts the text to 256 characters and artUrl to 1024', last.map((v) => v.length).join(','));
    t.app.cards.pop();

    const descriptor = Object.getOwnPropertyDescriptor(t.wiiu, 'idle');
    check(descriptor && !descriptor.writable && !descriptor.configurable && descriptor.enumerable, 'wiiu.idle is read-only and enumerable');
    check(Object.isSealed(idle) && !Object.isExtensible(idle), 'idle is sealed');
    const fixed = ['version', 'state', 'keepAwake', 'setCard'].every((name) => {
        const d = Object.getOwnPropertyDescriptor(idle, name);
        return d && !d.configurable && !d.writable && !d.set && d.enumerable;
    });
    check(fixed, 'version, state, keepAwake and setCard are read-only');
    const onchange = Object.getOwnPropertyDescriptor(idle, 'onchange');
    check(onchange && onchange.writable && !onchange.configurable && onchange.value === null, 'onchange is writable and starts null');
    const keep = idle.keepAwake;
    try { idle.keepAwake = () => {}; } catch (e) { }
    try { idle.extra = 1; } catch (e) { }
    check(idle.keepAwake === keep && !('extra' in idle), 'a page can\'t replace a member or add one');

    t.notify('screensaver');
    check(t.events.length === 1 && t.events[0].type === 'wiiuidle' && t.events[0].detail.state === 'screensaver',
        'notify with no onchange still dispatches wiiuidle', JSON.stringify(t.events));

    const seen = [];
    let self = null;
    idle.onchange = function (state) { self = this; seen.push(state); };
    t.notify('active');
    check(JSON.stringify(seen) === '["active"]' && self === idle, 'notify calls onchange with the state, on idle', JSON.stringify(seen));
    check(t.events.length === 2 && t.events[1].detail.state === 'active', 'and then dispatches wiiuidle');
    t.notify('bogus');
    check(seen[1] === 'active' && t.events[2].detail.state === 'active', 'a state it doesn\'t know goes out as active');

    idle.onchange = 'not a function';
    t.notify('screensaver');
    check(t.events.length === 4, 'an onchange that isn\'t a function is skipped');

    idle.onchange = () => { throw new Error('page bug'); };
    let thrown = null;
    try {
        t.notify('active');
    } catch (e) {
        thrown = e;
    }
    check(t.events.length === 5 && t.events[4].detail.state === 'active', 'a throwing onchange still dispatches wiiuidle');
    check(thrown && thrown.message === 'page bug', 'and notify throws what onchange threw, for the engine\'s log', thrown && thrown.message);
}

if (failures) {
    console.log(failures + ' failed');
    process.exit(1);
}
console.log('all passed');
