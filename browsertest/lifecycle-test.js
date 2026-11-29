// Runs the lifecycle script against a stand-in document and window, the way the engine calls it: a
// ProcUI release and acquire arrive as visibilitychange, and exit is the app's native function.
//
//   node lifecycle-test.js script.js

'use strict';

const fs = require('fs');
const vm = require('vm');

let failures = 0;
function check(ok, name, detail) {
    console.log((ok ? 'PASS ' : 'FAIL ') + name + (detail ? ': ' + detail : ''));
    if (!ok) failures++;
}

const source = fs.readFileSync(process.argv[2], 'utf8');

function page(documentThere) {
    const docListeners = [];
    const winListeners = [];
    const events = [];
    const doc = {
        hidden: false,
        addEventListener(type, fn) {
            if (type === 'visibilitychange') docListeners.push(fn);
        },
        // What the engine does when ProcUI says so: Tab::setVisible, and the event it fires at the
        // document, which bubbles to the window.
        setHidden(hidden) {
            this.hidden = hidden;
            docListeners.forEach((fn) => fn());
            winListeners.forEach((fn) => fn());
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
    // The bridge can run before the page's document is there, and the document turns up later.
    if (documentThere)
        win.document = doc;
    return { win, doc, events };
}

function run(withExit, documentThere = true) {
    const { win, doc, events } = page(documentThere);
    const wiiu = {};
    let exits = 0;
    const context = vm.createContext({ window: win });
    const install = vm.runInContext(source, context);
    install(wiiu, withExit ? () => { exits++; } : null);
    win.document = doc;
    return { wiiu, doc, events, exits: () => exits };
}

{
    const t = run(true);
    check(t.wiiu.foreground === true, 'foreground is true while the page is visible');
    t.doc.setHidden(true);
    check(t.wiiu.foreground === false, 'foreground is false once the page is hidden');
    check(t.events.length === 1 && t.events[0].type === 'wiiuforeground' && t.events[0].detail.foreground === false,
        'a release sends wiiuforeground with foreground false');
    t.doc.setHidden(false);
    check(t.wiiu.foreground === true, 'foreground is true again after the acquire');
    check(t.events.length === 2 && t.events[1].detail.foreground === true, 'an acquire sends wiiuforeground with foreground true');
    t.doc.setHidden(true);
    t.doc.setHidden(false);
    check(t.events.map((e) => e.detail.foreground).join() === 'false,true,false,true', 'release and acquire keep their order');
    check(typeof t.wiiu.exit === 'function', 'exit is a function when the app answers it');
    t.wiiu.exit();
    check(t.exits() === 1, 'exit() reaches the app once');
    const d = Object.getOwnPropertyDescriptor(t.wiiu, 'exit');
    check(d && d.writable === false && d.configurable === false, 'exit is read-only and can\'t be deleted');
}

{
    // Run before the document exists: the window's listener still hears the change once it does.
    const t = run(true, false);
    t.doc.setHidden(true);
    check(t.wiiu.foreground === false && t.events.length === 1, 'a page with no document yet still gets one event per change');
    t.doc.setHidden(false);
    check(t.events.length === 2 && t.events[1].detail.foreground === true, 'and the one after');
}

{
    const t = run(false);
    check(!('exit' in t.wiiu), 'no exit on the object when the app doesn\'t answer it');
    check(t.wiiu.foreground === true, 'foreground is there without exit');
}

if (failures) {
    console.log(failures + ' failed');
    process.exit(1);
}
console.log('all passed');
