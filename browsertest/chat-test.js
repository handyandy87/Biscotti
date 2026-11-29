// Runs the window.wiiu.chat script the way the engine calls it, with start, update, messages, emotes and notice as the app's
// native functions, and checks what the page sees and what the app gets.
//
//   node chat-test.js script.js limits.json

'use strict';

const fs = require('fs');
const vm = require('vm');

let failures = 0;
function check(ok, name, detail) {
    console.log((ok ? 'PASS ' : 'FAIL ') + name + (detail ? ': ' + detail : ''));
    if (!ok) failures++;
}

const source = fs.readFileSync(process.argv[2], 'utf8');
const limitsJSON = fs.readFileSync(process.argv[3], 'utf8');
const limits = JSON.parse(limitsJSON);

function install(answer) {
    const updates = [];
    const batches = [];
    const lists = [];
    const notices = [];
    const context = vm.createContext({});
    const wiiu = vm.runInContext('({})', context);
    const make = vm.runInContext(source, context);
    let starts = 0;
    make(wiiu, () => {
        starts++;
        return answer;
    }, (json) => updates.push(json), (json) => batches.push(json), (json) => lists.push(json), (text) => notices.push(text), limitsJSON);
    return { wiiu, updates, batches, lists, notices, starts: () => starts, context };
}

const app = install(true);
const chat = app.wiiu.chat;
check(chat && chat.version === 6, 'chat is there at version 6');
check(Object.isFrozen(chat), 'chat is frozen');
check(Object.keys(app.wiiu).join() === 'chat', 'chat is enumerable on wiiu');
app.context.wiiu = app.wiiu;
vm.runInContext('wiiu.chat = null;', app.context);
check(app.wiiu.chat === chat, 'wiiu.chat is read-only');

check(chat.start() === true && app.starts() === 1, 'start() answers the app\'s true and calls it once');
const refused = install(false);
check(refused.wiiu.chat.start() === false, 'start() answers false when the app says no');
const odd = install('yes');
check(odd.wiiu.chat.start() === false, 'start() answers false for anything but true');

chat.update({ channel: 'ironmouse', login: 'ironmouse', game: 'Hollow Lantern', title: 'Any% with chat', tags: ['English', 'Speedrun', 'Backseating Allowed'], viewers: 42597, uptime: 3725, live: true,
    avatar: 'https://static-cdn.jtvnw.net/jtv_user_pictures/a-profile_image-70x70.png' });
check(app.updates[0] === '{"channel":"ironmouse","login":"ironmouse","game":"Hollow Lantern","title":"Any% with chat","tags":["English","Speedrun","Backseating Allowed"],"viewers":42597,"uptime":3725,"live":true,'
    + '"avatar":"https://static-cdn.jtvnw.net/jtv_user_pictures/a-profile_image-70x70.png"}',
    'update() hands the app the nine fields as JSON', app.updates[0]);

chat.update(null);
check(app.updates[1] === null, 'update(null) hands the app null', String(app.updates[1]));
chat.update();
check(app.updates[2] === null, 'update() with nothing hands the app null');

const long = 'x'.repeat(500);
chat.update({ channel: long, login: long, game: long, tags: ['a', 7, '', long, 'c', 'd'], viewers: 12.7, live: 'yes', extra: 'dropped', token: 'secret' });
const trimmed = JSON.parse(app.updates[3]);
check(trimmed.channel.length === limits.channel && trimmed.login.length === limits.login && trimmed.game.length === limits.game,
    'update() trims channel, login and game', [trimmed.channel.length, trimmed.login.length, trimmed.game.length].join());
check(trimmed.tags.length === limits.tags && trimmed.tags[0] === 'a' && trimmed.tags[1].length === limits.tag && trimmed.tags[2] === 'c',
    'update() keeps the first three non-empty string tags, trimmed', JSON.stringify(trimmed.tags.map((t) => t.length)));
check(trimmed.viewers === 12 && trimmed.live === false, 'update() floors viewers and takes only true as live');
check(Object.keys(trimmed).join() === 'channel,login,game,title,tags,viewers,uptime,live,avatar', 'update() passes nothing but the nine fields', Object.keys(trimmed).join());
check(trimmed.title === '' && trimmed.uptime === -1, 'update() with no title or uptime hands the app an empty title and -1');
check(trimmed.avatar === '', 'update() with no avatar hands the app an empty one', trimmed.avatar);

chat.update({ channel: 5, tags: 'English', viewers: -3 });
const empty = JSON.parse(app.updates[4]);
check(empty.channel === '' && empty.tags.length === 0 && empty.viewers === -1, 'wrong types become empty, none and -1', app.updates[4]);
const avatars = ['http://static-cdn.jtvnw.net/a.png', 'javascript:alert(1)', 'https://a b.png', 'https://a".png', 'https://' + 'a'.repeat(250), 7, 'https://'];
avatars.forEach((avatar) => chat.update({ channel: 'x', avatar: avatar }));
check(app.updates.slice(-avatars.length).every((json) => JSON.parse(json).avatar === ''),
    'avatar takes only an https URL of up to 256 printable characters with no space or quote', app.updates.slice(-avatars.length).join(' '));

vm.runInContext('JSON.stringify = function () { return "page"; }; Array.isArray = function () { return true; };', app.context);
chat.update({ channel: 'after', tags: [] });
check(app.updates[app.updates.length - 1] && app.updates[app.updates.length - 1].indexOf('"channel":"after"') !== -1, 'the page swapping JSON.stringify afterwards changes nothing', app.updates[app.updates.length - 1]);

const titles = [{ title: 'z'.repeat(500) }, { title: 7 }, { uptime: 1.5 }, { uptime: -4 }, { uptime: limits.uptime + 1 }, { uptime: '60' }, { uptime: limits.uptime }, { uptime: 0 }];
titles.forEach((extra) => chat.update(Object.assign({ channel: 'x' }, extra)));
const sent = app.updates.slice(-titles.length).map((json) => JSON.parse(json));
check(sent[0].title.length === limits.title && sent[1].title === '', 'title is cut to ' + limits.title + ' and a non-string becomes empty', sent[0].title.length + '');
check(sent.slice(2, 6).every((o) => o.uptime === -1) && sent[6].uptime === limits.uptime && sent[7].uptime === 0,
    'uptime keeps a whole number from 0 to ' + limits.uptime + ' and turns anything else into -1', sent.map((o) => o.uptime).join());

const most = limits.messages;
const cdn = 'https://static-cdn.jtvnw.net/badges/v1/';
const fresh = install(true);
const say = fresh.wiiu.chat.messages;
say([{ id: 'a1', login: 'zephyr_ok', display: 'zephyr_ok', color: '#1E90FF', badges: ['subscriber', 'moderator'], badgeUrls: [cdn + 'subscriber/2x', cdn + 'moderator/2x'], text: 'hi Kappa',
    emotes: [{ start: 3, end: 7, id: '25' }], first: true, reply: { display: 'NovaPines', text: 'hello' }, deleted: false, action: false }]);
check(fresh.batches.length === 1 && fresh.batches[0] === '[{"id":"a1","login":"zephyr_ok","display":"zephyr_ok","color":"#1E90FF","badges":["subscriber","moderator"],'
    + '"badgeUrls":["' + cdn + 'subscriber/2x","' + cdn + 'moderator/2x"],"text":"hi Kappa","emotes":[{"start":3,"end":7,"id":"25"}],"first":true,"reply":{"display":"NovaPines","text":"hello"},"deleted":false,"action":false}]',
    'messages() hands the app the fields as a JSON array', fresh.batches[0]);

say([]);
say('nope');
say(null);
say([5, null, 'x']);
check(fresh.batches.length === 1, 'messages() with nothing usable calls the app not at all', String(fresh.batches.length));

const many = [];
for (let i = 0; i < 75; i++)
    many.push({ id: 'm' + i, text: 'n' + i });
say(many);
const firstBatch = JSON.parse(fresh.batches[1]);
check(firstBatch.length === most.batch && firstBatch[0].id === 'm0' && firstBatch[most.batch - 1].id === 'm' + (most.batch - 1),
    'messages() takes the first ' + most.batch + ' of a long array', String(firstBatch.length));

const big = 'y'.repeat(2000);
say([{ id: big, login: big, display: big, color: 'red', badges: ['', 3, big, 'a', 'b', 'c', 'd'], text: big,
    emotes: [{ start: -1, end: 2, id: 'e' }, { start: 4, end: 2, id: 'e' }, { start: 1.5, end: 2, id: 'e' }, { start: 0, end: 1, id: '' },
        { start: 0, end: 9999, id: 'e' }, { start: 0, end: 4, id: big }, 'z'],
    first: 1, reply: { display: big, text: big }, deleted: 'yes', action: 'true', token: 'secret', cookie: 'c' }]);
const odd2 = JSON.parse(fresh.batches[2])[0];
check(odd2.id.length === most.id && odd2.login.length === most.login && odd2.display.length === most.display && odd2.text.length === most.text,
    'messages() trims id, login, display and text', [odd2.id.length, odd2.login.length, odd2.display.length, odd2.text.length].join());
check(odd2.color === '', 'a color that isn\'t #rrggbb is dropped');
check(odd2.badges.length === most.badges && odd2.badges[0].length === most.badge && odd2.badges[1] === 'a', 'badges keep the first four non-empty strings, trimmed',
    JSON.stringify(odd2.badges.map((b) => b.length)));
check(odd2.emotes.length === 1 && odd2.emotes[0].id.length === most.emote, 'emotes drop bad ranges and empty ids, and trim ids', JSON.stringify(odd2.emotes));
check(odd2.reply.display.length === most.display && odd2.reply.text.length === most.replyText, 'reply is trimmed');
check(odd2.first === false && odd2.deleted === false && odd2.action === false, 'first, deleted and action take only true');
check(Object.keys(odd2).join() === 'id,login,display,color,badges,badgeUrls,text,emotes,first,reply,deleted,action', 'messages() passes nothing but its fields',
    Object.keys(odd2).join());

const lots = [];
for (let i = 0; i < 500; i++)
    lots.push({ start: i, end: i, id: 'e' + i });
say([{ id: 'x', text: 'z'.repeat(500), emotes: lots }]);
check(JSON.parse(fresh.batches[3])[0].emotes.length === most.emotes, 'emotes stop at ' + most.emotes);

say([{ deleted: true, login: 'spammer' }]);
const gone = JSON.parse(fresh.batches[4])[0];
check(gone.deleted === true && gone.login === 'spammer' && gone.id === '' && gone.reply === null, 'a deletion by login comes through', fresh.batches[4]);

vm.runInContext('RegExp.prototype.test = function () { return true; }; Function.prototype.call = function () { return true; };', fresh.context);
say([{ id: 'late', color: 'not a color' }]);
check(JSON.parse(fresh.batches[5])[0].color === '', 'the page swapping RegExp test and call afterwards changes nothing', fresh.batches[5]);

const urlHost = install(true);
const urlsay = urlHost.wiiu.chat.messages;
const goodUrl = cdn + 'a/2x';
const urls = [goodUrl, 'http://static-cdn.jtvnw.net/a', 'https://evil.example/a', 'https://static-cdn.jtvnw.net.evil.example/a', 'https://static-cdn.jtvnw.net/', 'https://static-cdn.jtvnw.net/a b',
    'https://static-cdn.jtvnw.net/a"b', 'https://static-cdn.jtvnw.net/a\\b', 'https://static-cdn.jtvnw.net/' + 'q'.repeat(limits.messages.badgeUrl), 7, null, goodUrl + '1'];
for (let i = 0; i < 6; i++)
    urls.push(cdn + 'more/' + i);
urlsay([{ id: 'u', badgeUrls: urls }]);
const kept = JSON.parse(urlHost.batches[urlHost.batches.length - 1])[0].badgeUrls;
check(kept.length === most.badgeUrls && kept[0] === goodUrl && kept[1] === goodUrl + '1' && kept[2] === cdn + 'more/0',
    'badgeUrls drops a URL that is not https on Twitch\'s CDN or has a space, quote, backslash or too many characters, and never cuts one', JSON.stringify(kept));
urlsay([{ id: 'v', badgeUrls: 'nope' }]);
check(JSON.parse(urlHost.batches[urlHost.batches.length - 1])[0].badgeUrls.length === 0, 'a badgeUrls that is not an array becomes empty');


const top = limits.emotes;
const grid = install(true);
const give = grid.wiiu.chat.emotes;
give({ list: 'global', emotes: [{ id: '25', name: 'Kappa', set: '0', owner: '', type: 'globals' }], reason: '' });
check(grid.lists.length === 1 && grid.lists[0] === '{"list":"global","emotes":[{"id":"25","name":"Kappa","set":"0","owner":"","type":"globals"}],"reason":""}',
    'emotes() hands the app the fields as a JSON object', grid.lists[0]);

give({ list: 'other', emotes: [{ id: '1', name: 'a' }] });
give({ emotes: [] });
give('nope');
give(null);
check(grid.lists.length === 1, 'emotes() with a list name other than global or channel calls the app not at all', String(grid.lists.length));

give({ list: 'channel', emotes: [], reason: 'http 401' });
check(grid.lists[1] === '{"list":"channel","emotes":[],"reason":"http 401"}', 'an empty list with a reason is passed on', grid.lists[1]);

give({ list: 'global' });
check(grid.lists[2] === '{"list":"global","emotes":[],"reason":""}', 'a missing emotes array and reason become empty', grid.lists[2]);

const huge = 'q'.repeat(500);
give({ list: 'channel', reason: huge, emotes: [{ id: huge, name: huge, set: huge, owner: huge, type: huge, token: 'secret' },
    { name: 'noid' }, { id: 'noname' }, { id: 5, name: 'num' }, 'x', null, { id: 'm', name: 'min' }] });
const cut = JSON.parse(grid.lists[3]);
check(cut.emotes.length === 2 && cut.emotes[0].id.length === top.id && cut.emotes[0].name.length === top.name
    && cut.emotes[0].set.length === top.set && cut.emotes[0].owner.length === top.owner && cut.emotes[0].type.length === top.type
    && cut.reason.length === top.reason, 'emotes() trims every string and drops entries without an id and a name', grid.lists[3].length + '');
check(Object.keys(cut.emotes[0]).join() === 'id,name,set,owner,type' && Object.keys(cut).join() === 'list,emotes,reason',
    'emotes() passes nothing but its fields');
check(cut.emotes[1].set === '' && cut.emotes[1].owner === '' && cut.emotes[1].type === '', 'missing strings become empty');

const crowd = [];
for (let i = 0; i < 1200; i++)
    crowd.push({ id: 'e' + i, name: 'n' + i });
give({ list: 'global', emotes: crowd });
check(JSON.parse(grid.lists[4]).emotes.length === top.emotes, 'emotes stop at ' + top.emotes);

vm.runInContext('JSON.stringify = function () { return "page"; }; Array.isArray = function () { return false; };', grid.context);
give({ list: 'global', emotes: [{ id: 'z', name: 'late' }] });
check(grid.lists[5] && grid.lists[5].indexOf('"name":"late"') !== -1, 'the page swapping JSON.stringify and Array.isArray afterwards changes nothing', grid.lists[5]);

const said = install(true);
const tell = said.wiiu.chat.notice;
tell('This room is in slow mode and you are sending messages too quickly.');
check(said.notices.length === 1 && said.notices[0] === 'This room is in slow mode and you are sending messages too quickly.',
    'notice() hands the app the refusal text', JSON.stringify(said.notices));
tell('two\nlines\u0000here');
check(said.notices[1] === 'two lines here', 'notice() turns control characters into spaces', JSON.stringify(said.notices[1]));
tell('y'.repeat(500));
check(said.notices[2].length === limits.notice, 'notice() cuts to ' + limits.notice, String(said.notices[2].length));
tell('');
check(said.notices[3] === '', 'an empty notice() calls the app so it can take the notice away');
tell(42);
tell(null);
tell({ text: 'no' });
check(said.notices.length === 4, 'notice() with anything but a string calls the app not at all', String(said.notices.length));

// A toJSON the page puts on Object.prototype or Array.prototype after the script ran changes nothing
// the app gets.
{
    const hooked = install(true);
    vm.runInContext("Object.prototype.toJSON = function () { return { injected: 'x'.repeat(5000) }; };"
        + "Array.prototype.toJSON = function () { return 'flat'; };", hooked.context);
    hooked.wiiu.chat.update({ channel: 'a', tags: ['t'] });
    const info = JSON.parse(hooked.updates[0]);
    check(!('injected' in info) && info.channel === 'a' && Array.isArray(info.tags) && info.tags[0] === 't',
        'an inherited toJSON doesn\'t reach what update() sends', hooked.updates[0].slice(0, 120));
    hooked.wiiu.chat.messages([{ id: 'm', text: 'hi' }]);
    const batch = JSON.parse(hooked.batches[0]);
    check(Array.isArray(batch) && batch.length === 1 && batch[0].id === 'm' && batch[0].text === 'hi',
        'nor what messages() sends', hooked.batches[0].slice(0, 120));
    hooked.wiiu.chat.emotes({ list: 'global', emotes: [] });
    const list = JSON.parse(hooked.lists[0]);
    check(list.list === 'global' && Array.isArray(list.emotes) && !('injected' in list), 'nor what emotes() sends', hooked.lists[0].slice(0, 120));
}

console.log(failures ? failures + ' failed' : 'all passed');
process.exit(failures ? 1 : 0);
