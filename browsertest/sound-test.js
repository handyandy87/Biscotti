// Runs the sound script the way the engine calls it, with stand-ins for the app's two native
// calls: names, play() answering a boolean, mute() taking one, targets and channels, speakers(),
// and the object frozen.
//
//   node sound-test.js script.js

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

const played = [];
const mutes = [];
const wiiu = {};
install(wiiu, (name) => { played.push(name); return name === 'touchOn'; }, (on) => { mutes.push(on); }, '["touchOn","decide"]');

const sound = wiiu.sound;
check(typeof sound === 'object', 'wiiu.sound is an object');
check(JSON.stringify(sound.names) === '["touchOn","decide"]', 'names are the app\'s', JSON.stringify(sound.names));
check(Object.isFrozen(sound) && Object.isFrozen(sound.names), 'sound and its names are frozen');
const descriptor = Object.getOwnPropertyDescriptor(wiiu, 'sound');
check(descriptor && !descriptor.writable && !descriptor.configurable && descriptor.enumerable, 'wiiu.sound is read-only and enumerable');

check(sound.play('touchOn') === true, 'play() of a sound that started is true');
check(sound.play('decide') === false, 'play() of one that didn\'t is false');
check(sound.play(42) === false && played[2] === '42', 'play() hands the app a string', played[2]);
check(sound.play() === false && played[3] === 'undefined', 'play() with nothing hands the app "undefined"', played[3]);

sound.mute(true);
sound.mute(false);
sound.mute();
sound.mute(0);
sound.mute('yes');
check(JSON.stringify(mutes) === '[true,false,true,false,true]', 'mute() hands the app a boolean, true with nothing', JSON.stringify(mutes));

let threw = false;
try {
    'use strict';
    sound.play = () => true;
} catch (e) {
    threw = true;
}
check(threw || sound.play('x') === false, 'a page can\'t replace play()');

check(JSON.stringify(sound.speakers()) === '[]', 'speakers() with no native call is empty');

const routed = [];
const withSpeakers = {};
install(withSpeakers, (...args) => { routed.push(args); return true; }, () => {}, '["decide"]', () => 0x5);
const remote = withSpeakers.sound;
remote.play('decide');
check(JSON.stringify(routed[0]) === '["decide","",-1]', 'play(name) leaves the target to the app', JSON.stringify(routed[0]));
remote.play('decide', { target: 'remote', channel: 2 });
check(JSON.stringify(routed[1]) === '["decide","remote",2]', 'a target and channel go over', JSON.stringify(routed[1]));
remote.play('decide', { target: 'both' });
check(JSON.stringify(routed[2]) === '["decide","both",-1]', 'no channel is the pointer\'s remote', JSON.stringify(routed[2]));
remote.play('decide', {});
check(JSON.stringify(routed[3]) === '["decide","tv",-1]', 'options with no target are the TV', JSON.stringify(routed[3]));
remote.play('decide', { target: 'remote', channel: -1 });
remote.play('decide', { target: 'remote', channel: '1.5' });
check(routed[4][2] === -1 && routed[5][2] === 1, 'channels are whole and never under -1', JSON.stringify(routed.slice(4)));
remote.play('decide', 'remote');
check(JSON.stringify(routed[6]) === '["decide","",-1]', 'options that aren\'t an object are ignored', JSON.stringify(routed[6]));
const speakers = remote.speakers();
check(JSON.stringify(speakers) === '[0,2]' && Object.isFrozen(speakers), 'speakers() lists the channels on, frozen', JSON.stringify(speakers));

remote.play('decide', { target: 'remote', channel: 1e300 });
check(routed[routed.length - 1][2] === 99, 'a channel past int range stays one the native call can hold', JSON.stringify(routed[routed.length - 1]));

if (failures) {
    console.log(failures + ' failed');
    process.exit(1);
}
console.log('all passed');
