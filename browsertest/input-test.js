// Runs the input script the way the engine calls it, with stand-ins for the app's two native
// calls: remotes() answering JSON, rumble() taking what the page asked for, and the object frozen.
//
//   node input-test.js script.js

'use strict';

const fs = require('fs');
const vm = require('vm');

let failures = 0;
function check(ok, name, detail) {
    console.log((ok ? 'PASS ' : 'FAIL ') + name + (detail ? ': ' + detail : ''));
    if (!ok) failures++;
}

const source = fs.readFileSync(process.argv[2], 'utf8');
const install = vm.runInNewContext(source);

let list = '[{"channel":0,"kind":"remote","battery":3,"charging":false,"rumble":true,"speaker":true},'
    + '{"channel":2,"kind":"pro","battery":null,"charging":true,"rumble":true,"speaker":false}]';
const calls = [];
const wiiu = {};
install(wiiu, () => list, (...args) => { calls.push(args); return args[0] !== 3; }, '["hover","select","connect","error"]');

const input = wiiu.input;
check(typeof input === 'object', 'wiiu.input is an object');
check(Object.isFrozen(input) && Object.isFrozen(input.patterns), 'input and its patterns are frozen');
check(JSON.stringify(input.patterns) === '["hover","select","connect","error"]', 'patterns are the app\'s', JSON.stringify(input.patterns));
const descriptor = Object.getOwnPropertyDescriptor(wiiu, 'input');
check(descriptor && !descriptor.writable && !descriptor.configurable && descriptor.enumerable, 'wiiu.input is read-only and enumerable');

const remotes = input.remotes();
check(remotes.length === 2 && remotes[0].channel === 0 && remotes[0].battery === 3 && remotes[0].speaker === true,
    'remotes() lists what the app says', JSON.stringify(remotes));
check(remotes[1].kind === 'pro' && remotes[1].battery === null && remotes[1].speaker === false, 'a Pro Controller has no speaker and an unknown battery');
check(Object.isFrozen(remotes) && Object.isFrozen(remotes[0]), 'the list and each remote are frozen');
list = '[]';
check(input.remotes().length === 0, 'remotes() asks again each call');

check(input.rumble({ channel: 0, pattern: 'select' }) === true, 'a pattern on a channel');
check(JSON.stringify(calls[0]) === '[0,"select",0,0,0]', 'the app gets the channel and pattern', JSON.stringify(calls[0]));
check(input.rumble({ pattern: 'hover' }) === true && calls[1][0] === -1, 'no channel is the pointer\'s owner', JSON.stringify(calls[1]));
check(input.rumble({ channel: 1, on: 40, off: 60, count: 2 }) === true, 'a pulse of its own');
check(JSON.stringify(calls[2]) === '[1,"",40,60,2]', 'on, off and count go over as numbers', JSON.stringify(calls[2]));
input.rumble({ channel: 1, on: '30.7' });
check(JSON.stringify(calls[3]) === '[1,"",30,0,1]', 'count defaults to one and numbers are whole', JSON.stringify(calls[3]));
input.rumble({ channel: -2, on: -5, off: 'x', count: NaN });
check(JSON.stringify(calls[4]) === '[99,"",0,0,1]', 'a bad channel names none, bad times are 0', JSON.stringify(calls[4]));
check(input.rumble({ channel: 3, pattern: 'error' }) === false, 'false when the app says no');
input.rumble();
check(JSON.stringify(calls[6]) === '[-1,"",0,0,1]', 'rumble() with nothing still asks, and the app turns down 0 ms', JSON.stringify(calls[6]));

let threw = false;
try {
    'use strict';
    input.rumble = () => true;
} catch (e) {
    threw = true;
}
check(threw || input.rumble({ channel: 3, pattern: 'x' }) === false, 'a page can\'t replace rumble()');

input.rumble({ channel: 1e300, on: 1e300, off: 4294967296, count: 1e21 });
check(JSON.stringify(calls[calls.length - 1]) === '[2147483647,"",2147483647,2147483647,2147483647]', 'numbers past int range are held at its top', JSON.stringify(calls[calls.length - 1]));

if (failures) {
    console.log(failures + ' failed');
    process.exit(1);
}
console.log('all passed');
