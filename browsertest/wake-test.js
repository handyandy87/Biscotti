// Runs the window.wiiu.wake script the way the engine calls it, with network and send as the
// engine's native functions, and checks what the page sees and what the engine gets.
//
//   node wake-test.js script.js

'use strict';

const fs = require('fs');
const vm = require('vm');

let failures = 0;
function check(ok, name, detail) {
    console.log((ok ? 'PASS ' : 'FAIL ') + name + (detail ? ': ' + detail : ''));
    if (!ok) failures++;
}

const source = fs.readFileSync(process.argv[2], 'utf8');
const packet = 'ff'.repeat(6) + '001122334455'.repeat(16);

function install(networkText, reason) {
    const calls = [];
    const context = vm.createContext({});
    const wiiu = vm.runInContext('({})', context);
    const make = vm.runInContext(source, context);
    make(wiiu, () => networkText, (address, port, bytes) => {
        calls.push([address, port, bytes]);
        return reason;
    });
    return { wiiu, calls, context };
}

const up = install('{"address":"192.168.1.20","netmask":"255.255.255.0","broadcast":"192.168.1.255"}', '');
const wake = up.wiiu.wake;
check(wake && wake.version === 1, 'wake is there at version 1');
check(Object.isFrozen(wake), 'wake is frozen');
check(Object.keys(up.wiiu).join() === 'wake', 'wake is enumerable on wiiu');
check(Object.keys(wake).join() === 'version,network,send', 'wake has version, network and send', Object.keys(wake).join());
up.context.wiiu = up.wiiu;
vm.runInContext('wiiu.wake = null;', up.context);
check(up.wiiu.wake === wake, 'wiiu.wake is read-only');

const info = wake.network();
check(info.address === '192.168.1.20' && info.netmask === '255.255.255.0' && info.broadcast === '192.168.1.255', 'network() gives the three addresses',
    JSON.stringify(info));
check(Object.keys(info).join() === 'address,netmask,broadcast', 'network() gives nothing else');
check(install('null', '').wiiu.wake.network() === null, 'network() is null while the console is offline');
check(install('"x"', '').wiiu.wake.network() === null, 'network() is null for JSON that is not an object');
check(install(undefined, '').wiiu.wake.network() === null, 'network() is null when the engine gives no text');
const extra = install('{"address":"1.2.3.4","netmask":"255.0.0.0","broadcast":"1.255.255.255","secret":"x"}', '').wiiu.wake.network();
check(Object.keys(extra).length === 3, 'network() drops fields it does not know');

const good = { address: '192.168.1.255', port: 9, packet: packet };
let answer = wake.send(good);
check(answer.ok === true && answer.reason === '', 'send() answers ok when the engine says nothing', JSON.stringify(answer));
check(up.calls.length === 1 && up.calls[0][0] === '192.168.1.255' && up.calls[0][1] === 9 && up.calls[0][2] === packet, 'the engine got the address, port and packet');
check(wake.send({ address: '255.255.255.255', port: 7, packet: packet.toUpperCase() }).ok === true && up.calls.length === 2, 'port 7, 255.255.255.255 and capitals go through');

const before = up.calls.length;
const refusals = [
    ['no argument', undefined, 'packet'],
    ['null', null, 'packet'],
    ['a string', 'x', 'packet'],
    ['no packet', { address: '192.168.1.255', port: 9 }, 'packet'],
    ['a short packet', { address: '192.168.1.255', port: 9, packet: packet.slice(2) }, 'packet'],
    ['a long packet', { address: '192.168.1.255', port: 9, packet: packet + '00' }, 'packet'],
    ['a packet that is not hex', { address: '192.168.1.255', port: 9, packet: packet.slice(0, 200) + 'zzzz' }, 'packet'],
    ['a packet that is a number', { address: '192.168.1.255', port: 9, packet: 5 }, 'packet'],
    ['port 80', { address: '192.168.1.255', port: 80, packet: packet }, 'port'],
    ['port as text', { address: '192.168.1.255', port: '9', packet: packet }, 'port'],
    ['port 9.5', { address: '192.168.1.255', port: 9.5, packet: packet }, 'port'],
    ['no port', { address: '192.168.1.255', packet: packet }, 'port'],
    ['a host name', { address: 'example.com', port: 9, packet: packet }, 'address'],
    ['an address with a port', { address: '192.168.1.255:9', port: 9, packet: packet }, 'address'],
    ['no address', { port: 9, packet: packet }, 'address'],
    ['an address as a number', { address: 3232235999, port: 9, packet: packet }, 'address'],
];
refusals.forEach(([name, arg, reason]) => {
    const got = wake.send(arg);
    check(got.ok === false && got.reason === reason, 'send() refuses ' + name + ' with ' + reason, JSON.stringify(got));
});
check(up.calls.length === before, 'none of them reached the engine', String(up.calls.length - before));

['port', 'address', 'packet', 'rate', 'network', 'socket'].forEach((reason) => {
    const refused = install('null', reason);
    const got = refused.wiiu.wake.send(good);
    check(got.ok === false && got.reason === reason && refused.calls.length === 1, 'the engine\'s ' + reason + ' comes back as it is', JSON.stringify(got));
});
const odd = install('null', undefined).wiiu.wake.send(good);
check(odd.ok === false && odd.reason === 'socket', 'a missing answer from the engine is a refusal', JSON.stringify(odd));

process.exit(failures ? 1 : 0);
