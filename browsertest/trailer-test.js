// Runs the window.wiiu.trailer script the way the engine calls it, with send as the app's native
// function, and checks what the page sees and what the app gets.
//
//   node trailer-test.js script.js limit

'use strict';

const fs = require('fs');
const vm = require('vm');

let failures = 0;
function check(ok, name, detail) {
    console.log((ok ? 'PASS ' : 'FAIL ') + name + (detail ? ': ' + detail : ''));
    if (!ok) failures++;
}

const source = fs.readFileSync(process.argv[2], 'utf8');
const limit = Number(process.argv[3]);

const sent = [];
const context = vm.createContext({});
const wiiu = vm.runInContext('({})', context);
vm.runInContext(source, context)(wiiu, (json) => { sent.push(JSON.parse(json)); }, limit);
const trailer = wiiu.trailer;

check(trailer && trailer.version === 1, 'trailer.version is 1');
check(Object.isFrozen(trailer), 'trailer is frozen');
check(Object.keys(wiiu).includes('trailer'), 'wiiu.trailer is enumerable');
try { wiiu.trailer = null; } catch (e) { }
check(wiiu.trailer === trailer, 'wiiu.trailer is read-only');

check(trailer.resolve('short') === 0 && trailer.resolve(12345678901) === 0 && trailer.resolve('aaaaaaaaaa!') === 0
    && trailer.resolve('aaaaaaaaaaa&x') === 0 && sent.length === 0, 'an id that isn\'t 11 id characters gets 0 and sends nothing');
const first = trailer.resolve('aaaaaaaaaaa');
check(first === 1 && JSON.stringify(sent[0]) === '{"op":"resolve","request":1,"videoId":"aaaaaaaaaaa","why":""}',
    'resolve sends the op, the request and the id', JSON.stringify(sent[0]));
const second = trailer.resolve('A-b_c1234XY');
check(second === 2 && sent[1].videoId === 'A-b_c1234XY', 'each resolve gets the next request number');

check(trailer.step(first, 'old') === false && sent.length === 2, 'a step for a request that isn\'t the latest is refused');
check(trailer.step(second, 'x'.repeat(500)) === true && sent[2].op === 'step' && sent[2].request === 2 && sent[2].why.length === limit,
    'a step sends its why cut to the limit', String(sent[2] && sent[2].why.length));
check(trailer.step(second, { toString() { return 'boo'; } }) === true && sent[3].why === '', 'a why that isn\'t a string goes as empty');
check(trailer.step(3, 'x') === false && trailer.step(1.5, 'x') === false && trailer.step('2', 'x') === false && sent.length === 4,
    'a step for a number never handed out is refused');

trailer.cancel(second);
check(sent[4].op === 'cancel' && sent[4].request === 2, 'cancel sends the request');
trailer.cancel(99);
check(sent.length === 5, 'cancel of a number never handed out sends nothing');
check(sent.every((m) => Object.keys(m).join() === 'op,request,videoId,why'), 'every message has exactly the four fields');

// A toJSON the page puts on Object.prototype after the script ran changes nothing the app gets.
vm.runInContext("Object.prototype.toJSON = function () { return { op: 'resolve', request: 1, videoId: 'bad', why: 'x'.repeat(5000), extra: 1 }; };"
    + "Array.prototype.toJSON = Object.prototype.toJSON;", context);
const third = trailer.resolve('ccccccccccc');
check(JSON.stringify(sent[5]) === '{"op":"resolve","request":' + third + ',"videoId":"ccccccccccc","why":""}',
    'an inherited toJSON doesn\'t reach what resolve sends', JSON.stringify(sent[5]).slice(0, 120));
check(trailer.step(third, 'y') === true && JSON.stringify(sent[6]) === '{"op":"step","request":' + third + ',"videoId":"","why":"y"}',
    'nor what step sends', JSON.stringify(sent[6]).slice(0, 120));
vm.runInContext('delete Object.prototype.toJSON; delete Array.prototype.toJSON;', context);

console.log(failures ? failures + ' failed' : 'all passed');
process.exit(failures ? 1 : 0);
