// Runs the mediaSession script the way the engine calls it, against a stand-in navigator and
// window, with a stand-in for the native report call and the run function the engine calls.
//
//   node media-session-test.js script.js

'use strict';

const fs = require('fs');
const vm = require('vm');

let failures = 0;
function check(ok, name, detail) {
    console.log((ok ? 'PASS ' : 'FAIL ') + name + (detail ? ': ' + detail : ''));
    if (!ok) failures++;
}

function throwsType(fn) {
    try {
        fn();
    } catch (e) {
        return e instanceof TypeError || (e && e.constructor && e.constructor.name === 'TypeError');
    }
    return false;
}

const source = fs.readFileSync(process.argv[2], 'utf8');
const context = vm.createContext({});
const install = vm.runInContext(source, context);

const reports = [];
const nav = {};
const win = {};
const run = install(nav, win, (list) => reports.push(list));
const session = nav.mediaSession;
check(typeof run === 'function', 'install hands back run');
check(session && typeof session.setActionHandler === 'function', 'navigator.mediaSession has setActionHandler');
check(typeof win.MediaMetadata === 'function', 'window has MediaMetadata');

check(run('nexttrack') === false, 'run with no handler says so');
const calls = [];
session.setActionHandler('nexttrack', (details) => calls.push(details));
session.setActionHandler('previoustrack', (details) => calls.push(details));
check(reports[reports.length - 1] === 'previoustrack,nexttrack', 'report lists the actions in WebKit order', reports[reports.length - 1]);
check(run('nexttrack') === true && calls.length === 1 && calls[0].action === 'nexttrack', 'run calls the handler with the action');
check(!('seekOffset' in calls[0]), 'with no seekOffset when none is given');
session.setActionHandler('seekforward', (details) => calls.push(details));
run('seekforward', 10);
check(calls[1].action === 'seekforward' && calls[1].seekOffset === 10, 'seekforward gets seekOffset');
session.setActionHandler('nexttrack', null);
check(reports[reports.length - 1] === 'seekforward,previoustrack', 'null clears a handler', reports[reports.length - 1]);
check(run('nexttrack') === false, 'and run finds none');
session.setActionHandler('seekto', function (details) { calls.push(details); });
run('seekto', 42.5);
check(calls[calls.length - 1].action === 'seekto' && calls[calls.length - 1].seekTime === 42.5 && !('seekOffset' in calls[calls.length - 1]), 'seekto gets seekTime and no seekOffset');
run('seekto', 0);
check(calls[calls.length - 1].seekTime === 0, 'a seekTime of 0 is passed');

check(throwsType(() => session.setActionHandler('rewind', () => {})), 'an unknown action throws a TypeError');
check(throwsType(() => session.setActionHandler('play', 5)), 'a handler that is no function throws a TypeError');
check(throwsType(() => session.setActionHandler('play')), 'one argument throws a TypeError');

const metadata = new win.MediaMetadata({ title: 'Song', artist: 'Band', artwork: [{ src: 'a.png' }] });
session.metadata = metadata;
check(session.metadata === metadata && metadata.title === 'Song' && metadata.album === '' && metadata.artwork.length === 1, 'metadata keeps a MediaMetadata');
check(throwsType(() => { session.metadata = { title: 'x' }; }), 'metadata refuses a plain object');
session.metadata = null;
check(session.metadata === null, 'metadata takes null');
check(throwsType(() => win.MediaMetadata({})), 'MediaMetadata needs new');

check(session.playbackState === 'none', 'playbackState starts at none');
session.playbackState = 'playing';
session.playbackState = 'bogus';
check(session.playbackState === 'playing', 'playbackState takes the three values only');

session.setPositionState({ duration: 60, position: 10, playbackRate: 1 });
check(throwsType(() => session.setPositionState({ duration: 10, position: 20 })), 'a position past the duration throws');
session.setPositionState({});
check(true, 'an empty dictionary clears the state without throwing');
check(throwsType(() => session.setPositionState({ duration: 10, position: Infinity })), 'an infinite position throws');
check(throwsType(() => session.setPositionState({ duration: Infinity, position: Infinity })), 'an infinite position throws with an infinite duration');
check(throwsType(() => session.setPositionState({ duration: 10, position: 1, playbackRate: Infinity })), 'an infinite rate throws');
check(throwsType(() => session.setPositionState({ position: 1 })), 'a position with no duration throws');

const thrower = new Error('page bug');
session.setActionHandler('stop', () => { throw thrower; });
let caught = null;
try {
    run('stop');
} catch (e) {
    caught = e;
}
check(caught === thrower, 'what a handler throws comes out of run, for the engine to log');

const owned = { mediaSession: { own: true } };
check(install(owned, {}, () => {}) === null && owned.mediaSession.own, 'a navigator with a mediaSession already keeps it');

console.log(failures ? failures + ' failed' : 'all passed');
process.exit(failures ? 1 : 0);
