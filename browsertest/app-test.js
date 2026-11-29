// Runs the window.wiiu.app script against a stand-in document and window, the way the engine calls
// it: a ProcUI release and acquire arrive as visibilitychange, exit and address are the app's native
// functions.
//
//   node app-test.js script.js keys.json

'use strict';

const fs = require('fs');
const vm = require('vm');

let failures = 0;
function check(ok, name, detail) {
    console.log((ok ? 'PASS ' : 'FAIL ') + name + (detail ? ': ' + detail : ''));
    if (!ok) failures++;
}

const source = fs.readFileSync(process.argv[2], 'utf8');
const keysJSON = fs.readFileSync(process.argv[3], 'utf8');

function page(documentThere) {
    const docListeners = [];
    const winListeners = [];
    const events = [];
    const doc = {
        hidden: false,
        addEventListener(type, fn) {
            if (type === 'visibilitychange') docListeners.push(fn);
        },
        // Tab::setVisible and the event it fires at the document, which bubbles to the window. A
        // listener that throws stops nothing else, as with a real event.
        setHidden(hidden) {
            this.hidden = hidden;
            const thrown = [];
            docListeners.concat(winListeners).forEach((fn) => {
                try {
                    fn();
                } catch (e) {
                    thrown.push(e);
                }
            });
            return thrown;
        }
    };
    class CustomEvent {
        constructor(type, init) {
            this.type = type;
            this.detail = init && init.detail;
        }
    }
    const win = {
        CustomEvent,
        addEventListener(type, fn) {
            if (type === 'visibilitychange') winListeners.push(fn);
        },
        dispatchEvent(event) {
            if (this !== win) throw new Error('dispatchEvent called on something else');
            events.push(event);
            return true;
        }
    };
    win.window = win;
    if (documentThere)
        win.document = doc;
    return { win, doc, events };
}

function run({ withExit = true, address = () => '192.168.1.20', documentThere = true, hidden = false } = {}) {
    const { win, doc, events } = page(documentThere);
    doc.hidden = hidden;
    const wiiu = {};
    let exits = 0;
    const context = vm.createContext({ window: win, JSON, Object, String });
    const install = vm.runInContext(source, context);
    install(wiiu, withExit ? () => { exits++; } : null, address, keysJSON);
    win.document = doc;
    return { wiiu, app: wiiu.app, doc, events, exits: () => exits };
}

{
    const t = run();
    const app = t.app;
    check(app && app.version === 1, 'app is there with version 1');
    check(app.state === 'running', 'state starts running on a visible page');
    const calls = [];
    app.onsuspend = function () { calls.push('suspend:' + (this === app) + ':' + app.state); };
    app.onresume = function () { calls.push('resume:' + (this === app) + ':' + app.state); };
    t.doc.setHidden(true);
    check(app.state === 'suspended', 'a release makes state suspended');
    check(calls.join() === 'suspend:true:suspended', 'onsuspend runs once, on app, after state changed', calls.join());
    check(t.events.length === 1 && t.events[0].type === 'wiiususpend', 'then window gets wiiususpend');
    t.doc.setHidden(false);
    check(app.state === 'running', 'an acquire makes state running');
    check(calls.join() === 'suspend:true:suspended,resume:true:running', 'onresume runs once', calls.join());
    check(t.events.length === 2 && t.events[1].type === 'wiiuresume', 'then window gets wiiuresume');
    t.doc.setHidden(true);
    t.doc.setHidden(false);
    check(t.events.map((e) => e.type).join() === 'wiiususpend,wiiuresume,wiiususpend,wiiuresume', 'release and acquire keep their order');
}

{
    const t = run();
    t.app.onsuspend = () => { throw new Error('page bug'); };
    const thrown = t.doc.setHidden(true);
    check(t.events.length === 1 && t.events[0].type === 'wiiususpend', 'a handler that throws still lets the event out');
    check(thrown.length === 1 && thrown[0].message === 'page bug', 'and what it threw comes out after');
    check(t.app.state === 'suspended', 'and state still changed');
}

{
    const t = run();
    check(typeof t.app.exit === 'function', 'exit is a function when the app answers it');
    t.app.exit();
    check(t.exits() === 1, 'exit() reaches the app once');
    check(t.app.address === '192.168.1.20', 'address is what the app reads');
    check(t.app.keys.ColorF0Red === 403 && t.app.keys.ColorF3Blue === 406 && t.app.keys.MediaPlayPause === 415,
        'keys has the TV codes');
    check(Object.isFrozen(t.app.keys), 'keys is frozen');
    check(Object.isSealed(t.app), 'app is sealed');
    // This file is strict, so each write throws where a page's sloppy one would do nothing.
    ['version', 'keys', 'state', 'address'].forEach((name) => {
        try {
            t.app[name] = 'x';
        } catch (e) {
        }
    });
    check(t.app.version === 1 && t.app.keys && t.app.state === 'running' && t.app.address === '192.168.1.20',
        'version, keys, state and address can\'t be written');
    const d = Object.getOwnPropertyDescriptor(t.wiiu, 'app');
    check(d && d.writable === false && d.configurable === false, 'app is read-only on wiiu and can\'t be deleted');
}

{
    let address = '';
    const t = run({ address: () => address });
    check(t.app.address === '', 'address is empty with no link');
    address = '10.0.0.5';
    check(t.app.address === '10.0.0.5', 'address is read each time');
}

{
    const t = run({ withExit: false, address: null });
    check(!('exit' in t.app), 'no exit when the app doesn\'t answer it');
    check(t.app.address === '', 'address is empty when it\'s turned off');
    check(t.app.onsuspend === null && t.app.onresume === null, 'the handlers start null');
}

{
    // Run before the document exists: the window's listener still hears the change once it does.
    const t = run({ documentThere: false });
    t.doc.setHidden(true);
    check(t.events.length === 1 && t.app.state === 'suspended', 'a page with no document yet still gets one event per change');
}

{
    // A page that loads while the HOME menu is up starts suspended and gets only the resume.
    const t = run({ hidden: true });
    check(t.app.state === 'suspended', 'a page made while hidden starts suspended');
    t.doc.setHidden(false);
    check(t.events.length === 1 && t.events[0].type === 'wiiuresume', 'and its first event is wiiuresume');
}

if (failures) {
    console.log(failures + ' failed');
    process.exit(1);
}
console.log('all passed');
