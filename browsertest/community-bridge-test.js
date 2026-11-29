// Runs the window.wiiu.community script the way the engine calls it, with info and post as the
// engine's native functions, and checks what the page sees, what the engine gets, and that every
// answer settles its own Promise.
//
//   node community-bridge-test.js script.js

'use strict';

const fs = require('fs');
const vm = require('vm');

// The number of checks a full run makes. A run that ends with fewer stopped early.
const expectedChecks = 208;
let failures = 0;
let ran = 0;
let finished = false;

// Nothing keeps node alive on a Promise nobody settles, so a stalled run would exit 0.
process.on('exit', (code) => {
    if (!finished && code === 0) {
        console.log('FAIL the run ended before the last check, after ' + ran + ' checks');
        process.exitCode = 1;
    }
});
setTimeout(() => {
    console.log('FAIL the run took more than 60 seconds, after ' + ran + ' checks');
    process.exit(1);
}, 60000).unref();

function check(ok, name, detail) {
    console.log((ok ? 'PASS ' : 'FAIL ') + name + (detail ? ': ' + detail : ''));
    ran++;
    if (!ok) failures++;
}

const source = fs.readFileSync(process.argv[2], 'utf8');

function install(infoText, withWindow) {
    const posts = [];
    const opens = [];
    const state = { infoText, next: 1, refuse: false };
    const context = vm.createContext({});
    // A stand-in window that keeps each event it gets.
    const events = [];
    if (withWindow) {
        context.events = events;
        vm.runInContext(`var window = {
            CustomEvent: function (type, init) { this.type = type; this.detail = init.detail; },
            dispatchEvent: function (event) { events.push(event); return true; }
        };`, context);
    }
    const wiiu = vm.runInContext('({})', context);
    const make = vm.runInContext(source, context);
    const notify = make(wiiu, () => state.infoText, (text, topic, key, spoiler, extras) => {
        posts.push({ text, topic, key, spoiler, extras });
        return state.refuse ? 0 : state.next++;
    }, (extras) => {
        opens.push(extras);
        return state.refuse ? 0 : state.next++;
    });
    return { wiiu, posts, opens, notify, state, context, events };
}

async function main() {
    const rose = '{"revival":"roseverse","name":"ConnectU Rose"}';
    const page = install(rose);
    const community = page.wiiu.community;
    check(community && community.version === 4, 'community is there at version 4');
    check(Object.isFrozen(community), 'community is frozen');
    check(Object.keys(page.wiiu).join() === 'community', 'community is enumerable on wiiu');
    check(Object.keys(community).join() === 'version,revival,name,pending,post,open', 'community has version, revival, name, pending, post and open', Object.keys(community).join());
    check(typeof page.notify === 'function', 'the script hands back notify');
    page.context.wiiu = page.wiiu;
    vm.runInContext('wiiu.community = null;', page.context);
    check(page.wiiu.community === community, 'wiiu.community is read-only');
    check(community.revival === 'roseverse' && community.name === 'ConnectU Rose', 'revival and name read the engine');
    check(install('{"revival":"","name":""}').wiiu.community.revival === '', 'no revival reads as an empty string');
    check(install(undefined).wiiu.community.revival === '' && install('null').wiiu.community.name === '', 'no engine answer reads as empty');
    check(install('{"revival":"juxt","name":"J"}').wiiu.community.revival === 'juxt', 'revival tracks the engine');
    const live = install('{"revival":"","name":""}');
    live.state.infoText = '{"revival":"protaverse","name":"P"}';
    check(live.wiiu.community.revival === 'protaverse' && live.wiiu.community.name === 'P', 'revival is read at each get, not kept');
    try {
        community.revival = 'x';
    } catch (e) {
        // Strict mode throws for a getter with no setter.
    }
    check(community.revival === 'roseverse', 'revival cannot be written');

    // A post is a Promise the engine settles later.
    const promise = community.post({ text: 'hello', topic: 'a topic', searchKey: 'k1', spoiler: true });
    check(promise instanceof vm.runInContext('Promise', page.context), 'post() answers a Promise');
    check(page.posts.length === 1 && page.posts[0].text === 'hello' && page.posts[0].topic === 'a topic' && page.posts[0].key === 'k1' && page.posts[0].spoiler === true,
        'the engine got text, topic, key and spoiler', JSON.stringify(page.posts));
    let settled = false;
    promise.then(() => { settled = true; });
    await new Promise((resolve) => setImmediate(resolve));
    check(!settled, 'the Promise waits for the engine');
    page.notify(1, '{"result":"posted","reason":"","retryMs":0}');
    const answer = await promise;
    check(answer.ok === true && answer.result === 'posted' && answer.reason === '' && answer.retryMs === 0, 'posted answers ok', JSON.stringify(answer));
    check(Object.isFrozen(answer) && Object.keys(answer).join() === 'ok,result,reason,retryMs,field,passed,unsupported', 'the answer is frozen with ok, result, reason, retryMs, field, passed, unsupported');
    check(answer.field === '' && answer.passed.length === 0 && answer.unsupported.length === 0 && Object.isFrozen(answer.passed), 'an old engine answer reads as no field and empty lists');
    check(page.posts[0].extras === '', 'a post with no extras hands the engine empty extras text');
    page.notify(1, '{"result":"failed","reason":"screen","retryMs":0}');
    check(true, 'a second answer for a settled request does nothing');
    page.notify(99, '{"result":"posted","reason":"","retryMs":0}');
    check(true, 'an answer for no request does nothing');

    const second = community.post({ text: 'two' });
    check(page.posts[1].topic === '' && page.posts[1].key === '' && page.posts[1].spoiler === false, 'topic, key and spoiler default to empty, empty and false', JSON.stringify(page.posts[1]));
    page.notify(2, '{"result":"cancelled","reason":"","retryMs":0}');
    let r = await second;
    check(r.ok === false && r.result === 'cancelled' && r.reason === '', 'cancelled is not ok', JSON.stringify(r));

    const third = community.post({ text: 'three', spoiler: 'yes' });
    check(page.posts[2].spoiler === false, 'spoiler is true only for the boolean true');
    page.notify(3, '{"result":"refused","reason":"gap","retryMs":41200}');
    r = await third;
    check(r.ok === false && r.result === 'refused' && r.reason === 'gap' && r.retryMs === 41200, 'a gap refusal carries retryMs', JSON.stringify(r));
    const fourth = community.post({ text: 'four' });
    page.notify(4, '{"result":"failed","reason":"library","retryMs":"junk"}');
    r = await fourth;
    check(r.result === 'failed' && r.reason === 'library' && r.retryMs === 0, 'a retryMs that is not a number is 0', JSON.stringify(r));

    // Requests settle by number, in any order.
    const a = community.post({ text: 'a' });
    const b = community.post({ text: 'b' });
    page.notify(6, '{"result":"posted","reason":"","retryMs":0}');
    page.notify(5, '{"result":"cancelled","reason":"","retryMs":0}');
    const both = await Promise.all([a, b]);
    check(both[0].result === 'cancelled' && both[1].result === 'posted', 'each answer settles its own request', both.map((x) => x.result).join());

    // What the page gets wrong is refused before the engine hears of it.
    const before = page.posts.length;
    const bad = [
        [undefined, 'text'], [null, 'text'], ['text', 'text'], [5, 'text'],
        [{ text: 5 }, 'text'], [{ text: { x: 1 } }, 'text'], [{ text: 'a', topic: 7 }, 'topic'], [{ text: 'a', searchKey: [] }, 'searchKey'],
        [{ text: 'a\ud800' }, 'text'], [{ text: '\udc00a' }, 'text'], [{ text: 'a\ud800b' }, 'text'], [{ text: 'a', topic: '\ud83d' }, 'topic'], [{ text: 'a', searchKey: 'x\ude00' }, 'searchKey'],
    ];
    for (const [input, reason] of bad) {
        const refused = await community.post(input);
        check(refused.ok === false && refused.result === 'refused' && refused.reason === reason && refused.retryMs === 0, 'post(' + JSON.stringify(input) + ') is refused as ' + reason, JSON.stringify(refused));
    }
    check(page.posts.length === before, 'a page mistakes never reach the engine');
    const pair = community.post({ text: 'ok \ud83d\ude00 pair', topic: '\ud83d\ude00' });
    check(page.posts.length === before + 1 && page.posts[before].text === 'ok \ud83d\ude00 pair', 'a surrogate pair is text and goes to the engine');
    page.notify(page.state.next - 1, '{"result":"posted","reason":"","retryMs":0}');
    await pair;
    const none = community.post({});
    check(page.posts.length === before + 2 && page.posts[before + 1].text === '', 'an empty object is passed on with empty text, the engine decides');
    page.notify(page.state.next - 1, '{"result":"refused","reason":"community","retryMs":0}');
    check((await none).reason === 'community', 'and its refusal comes back');

    page.state.refuse = true;
    const thread = await community.post({ text: 'x' });
    check(thread.result === 'failed' && thread.reason === 'thread', 'an engine that hands back no request number fails with thread', JSON.stringify(thread));
    page.state.refuse = false;
    const next = page.state.next;
    page.state.next = -1;
    const dropped = await community.post({ text: 'x' });
    check(dropped.result === 'refused' && dropped.reason === 'busy', 'a call the engine dropped with too many answers waiting is refused busy', JSON.stringify(dropped));
    page.state.next = next;
    page.state.refuse = true;

    // post never throws and never rejects, a getter that throws included.
    const throwers = [
        { get text() { throw new Error('boom'); } },
        { text: 'a', get topic() { throw new Error('boom'); } },
        { text: 'a', get spoiler() { throw new Error('boom'); } },
    ];
    for (const input of throwers) {
        let threw = false;
        let got = null;
        try {
            got = await community.post(input);
        } catch (e) {
            threw = true;
        }
        check(!threw && got && got.result === 'refused' && got.reason === 'text', 'a getter that throws answers refused text', JSON.stringify(got));
    }
    page.state.refuse = false;

    // Text past twice the engine's limit never crosses to the engine; the engine counts the rest.
    const sent = page.posts.length;
    const long = [
        [{ text: 'x'.repeat(401) }, 'text'], [{ text: '\ud83d\ude00'.repeat(201) }, 'text'],
        [{ text: 'a', topic: 'x'.repeat(101) }, 'topic'], [{ text: 'a', searchKey: 'x'.repeat(101) }, 'searchKey'],
    ];
    for (const [input, reason] of long) {
        const count = page.posts.length;
        const pendingAnswer = community.post(input);
        // One that reached the engine gets an engine answer, so the test can't wait forever.
        if (page.posts.length !== count)
            page.notify(page.state.next - 1, '{"result":"failed","reason":"screen","retryMs":0}');
        const refused = await pendingAnswer;
        check(refused.result === 'refused' && refused.reason === reason, 'an oversized ' + reason + ' is refused in the page', JSON.stringify(refused));
    }
    check(page.posts.length === sent, 'oversized strings never reach the engine');
    const edge = community.post({ text: 'x'.repeat(400), topic: 'y'.repeat(100), searchKey: 'z'.repeat(100) });
    check(page.posts.length === sent + 1, 'up to twice the limit goes to the engine to count');
    page.notify(page.state.next - 1, '{"result":"refused","reason":"text","retryMs":0}');
    await edge;

    // The page can't reach the engine's functions from what it gets.
    const inner = JSON.stringify(Object.getOwnPropertyNames(community));
    check(inner === '["version","revival","name","pending","post","open"]', 'the object shows no native handles', inner);

    // Late replacement of builtins after install changes nothing.
    const sealed = install(rose);
    sealed.context.JSON = { parse() { throw new Error('replaced'); } };
    sealed.context.Promise = function () { throw new Error('replaced'); };
    const survivor = sealed.wiiu.community.post({ text: 'ok' });
    sealed.notify(1, '{"result":"posted","reason":"","retryMs":0}');
    check((await survivor).result === 'posted', 'a page that replaces JSON and Promise afterwards changes nothing');
    check(sealed.wiiu.community.revival === 'roseverse', 'nor does it change revival');

    await pendingChecks();
    await extrasChecks();

    check(ran + 1 === expectedChecks, 'all checks ran', ran + ' before this one, ' + (expectedChecks - 1) + ' expected');
    finished = true;
    console.log(failures ? 'FAILED' : 'all passed');
    process.exit(failures ? 1 : 0);
}

// pending reads the engine at each get, and notify(0, json) sends the change to window.
async function pendingChecks() {
    const page = install('{"revival":"roseverse","name":"R","pending":false}', true);
    const community = page.wiiu.community;
    check(community.pending === false, 'pending: false when the engine says so');
    page.state.infoText = '{"revival":"roseverse","name":"R","pending":true}';
    check(community.pending === true, 'pending: true when the engine says so, read at each get');
    check(install('{"revival":"roseverse","name":"R"}').wiiu.community.pending === false, 'pending: false from an engine that has no pending');
    check(install(undefined).wiiu.community.pending === false && install('null').wiiu.community.pending === false, 'pending: false with no engine answer');
    page.state.infoText = '{"revival":"roseverse","name":"R","pending":"yes"}';
    check(community.pending === false, 'pending: only a true is true');
    try {
        community.pending = true;
    } catch (e) {
        // Strict mode throws for a getter with no setter.
    }
    check(community.pending === false, 'pending cannot be written');

    page.notify(0, '{"pending":true}');
    page.notify(0, '{"pending":false}');
    check(page.events.length === 2 && page.events.every((e) => e.type === 'wiiucommunitypending'), 'pending: each change goes to window as wiiucommunitypending', JSON.stringify(page.events));
    check(page.events[0].detail.pending === true && page.events[1].detail.pending === false && Object.isFrozen(page.events[0].detail),
        'pending: the event carries { pending }, frozen', JSON.stringify(page.events.map((e) => e.detail)));
    const answer = community.post({ text: 'x' });
    page.notify(0, '{"pending":false}');
    page.notify(page.state.next - 1, '{"result":"posted","reason":"","retryMs":0}');
    check((await answer).result === 'posted', 'pending: request 0 never settles a post');
    const bare = install('{"revival":"roseverse","name":"R","pending":true}');
    bare.notify(0, '{"pending":false}');
    check(true, 'pending: a page with no window takes the change without throwing');
}

// The extras on post and open: what each field takes, the caps, the unproven flags, names that
// aren't fields, the text the engine gets, and the answer's field, passed and unsupported.
async function extrasChecks() {
    const page = install('{"revival":"protaverse","name":"P"}');
    const community = page.wiiu.community;
    const U8 = vm.runInContext('Uint8Array', page.context);
    const AB = vm.runInContext('ArrayBuffer', page.context);
    const bytes = (n, fill) => { const b = new U8(n); b.fill(fill || 7); return b; };
    const jpeg = (n) => { const b = bytes(n, 0); b[0] = 0xff; b[1] = 0xd8; b[2] = 0xff; return b; };
    const ok = { appData: true, externalUrl: true, externalImage: true, externalBinary: true, postId: true };

    async function refusedAs(promise, reason, fieldName, name) {
        const before = page.posts.length + page.opens.length;
        const r = await promise;
        check(r.result === 'refused' && r.reason === reason && r.field === fieldName && page.posts.length + page.opens.length === before,
            name + ' is refused in the page as ' + reason + ' ' + fieldName, JSON.stringify(r));
    }
    function lastPost() {
        return page.posts[page.posts.length - 1].extras;
    }
    // The post was handed to the engine when post() was called, before this runs.
    async function goes(promise, expect, name) {
        const got = lastPost();
        page.notify(page.state.next - 1, '{"result":"posted","reason":"","retryMs":0,"field":"","passed":"","unsupported":""}');
        await promise;
        check(got === expect, name + ' reaches the engine as its extras text', JSON.stringify(got));
    }

    // communityId is proven, so it needs no flag.
    await goes(community.post({ text: 'a', communityId: 43 }), 'communityId=43', 'communityId 43 on a post');
    await goes(community.post({ text: 'a', communityId: 4294967294 }), 'communityId=4294967294', 'the highest community id');
    for (const bad of [0, -1, 1.5, 4294967295, 4294967296, '43', NaN, null])
        await refusedAs(community.post({ text: 'a', communityId: bad }), 'field', 'communityId', 'communityId ' + String(bad));
    await goes(community.post({ text: 'a', communityId: undefined }), '', 'communityId undefined as not given');

    // Every unproven field without its flag.
    const samples = { appData: bytes(4), externalUrl: 'https://example.com/a', externalImage: jpeg(64) };
    // A new post has no post id slot and the post screen takes the binary as its own archive, so both
    // are refused as fields, flag or not.
    for (const [name, value] of [['externalBinary', bytes(4)], ['postId', 'AYMHAAACAAADVHkzBGw3hw']]) {
        await refusedAs(community.post({ text: 'a', [name]: value }), 'field', name, name + ' on a post');
        await refusedAs(community.post({ text: 'a', [name]: value, unproven: { [name]: true } }), 'field', name, name + ' on a post with its flag');
    }
    await refusedAs(community.open({ externalBinary: bytes(4), unproven: { externalBinary: true } }), 'field', 'externalBinary', 'externalBinary on an open');
    for (const name of Object.keys(samples)) {
        await refusedAs(community.post({ text: 'a', [name]: samples[name] }), 'unproven', name, name + ' without its flag');
        await refusedAs(community.post({ text: 'a', [name]: samples[name], unproven: { [name]: false } }), 'unproven', name, name + ' with its flag false');
    }

    // With the flags, each goes as hex or text.
    await goes(community.post({ text: 'a', appData: new U8([0, 1, 254, 255]), unproven: { appData: true } }), 'appData=0001feff\nunproven=appData', 'appData as a Uint8Array');
    const buffer = new AB(2);
    new U8(buffer)[0] = 0xab;
    await goes(community.post({ text: 'a', appData: buffer, unproven: { appData: true } }), 'appData=ab00\nunproven=appData', 'appData as an ArrayBuffer');
    await goes(community.post({ text: 'a', externalUrl: 'https://x.y/z?q=1', unproven: { externalUrl: true } }), 'externalUrl=https://x.y/z?q=1\nunproven=externalUrl', 'externalUrl');
    await goes(community.post({ text: 'a', externalImage: jpeg(3), unproven: { externalImage: true } }), 'externalImage=ffd8ff\nunproven=externalImage', 'a JPEG header');
    await goes(community.post({ text: 'a', externalImage: jpeg(524288), unproven: { externalImage: true } }), 'externalImage=ffd8ff' + '07'.repeat(524285) + '\nunproven=externalImage', 'a JPEG of 524288 bytes');
    await goes(community.post({ text: 'a', unproven: ok }), 'unproven=appData,externalUrl,externalImage,externalBinary,postId', 'flags alone go as the unproven line');

    // A PNG chip: bytes, or the data URL a canvas gives, up to 2 MiB.
    const pngSignature = [0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a];
    const png = (n) => { const b = bytes(n, 0); b.set(pngSignature.slice(0, n)); return b; };
    const pngHex = '89504e470d0a1a0a';
    await goes(community.post({ text: 'a', externalImage: png(9), unproven: { externalImage: true } }), 'externalImage=' + pngHex + '07\nunproven=externalImage', 'PNG bytes');
    const whole = community.post({ text: 'a', externalImage: png(2097152).buffer, unproven: { externalImage: true } });
    const wholeText = lastPost();
    page.notify(page.state.next - 1, '{"result":"posted","reason":"","retryMs":0,"field":"","passed":"","unsupported":""}');
    await whole;
    check(wholeText === 'externalImage=' + pngHex + '07'.repeat(2097144) + '\nunproven=externalImage', 'a 2 MiB PNG as an ArrayBuffer reaches the engine as hex', String(wholeText.length) + ' characters');
    const url = 'data:image/png;base64,' + Buffer.from(Uint8Array.from(pngSignature.concat([1, 2, 254]))).toString('base64');
    await goes(community.post({ text: 'a', externalImage: url, unproven: { externalImage: true } }), 'externalImage=' + pngHex + '0102fe\nunproven=externalImage', 'a PNG data URL with one = of padding');
    for (const extra of [[], [1], [1, 2], [1, 2, 3]]) {
        const tail = Uint8Array.from(pngSignature.concat(extra));
        const text = 'data:image/png;base64,' + Buffer.from(tail).toString('base64');
        await goes(community.post({ text: 'a', externalImage: text, unproven: { externalImage: true } }), 'externalImage=' + Buffer.from(tail).toString('hex') + '\nunproven=externalImage',
            'a PNG data URL with ' + extra.length + ' bytes past the signature');
    }
    const big = Buffer.alloc(2097152);
    big.set(pngSignature);
    await refusedAs(community.post({ text: 'a', externalImage: 'data:image/png;base64,' + Buffer.concat([big, Buffer.alloc(1)]).toString('base64'), unproven: ok }), 'field', 'externalImage', 'a PNG data URL past 2 MiB');

    // thumbnail, bodyMemo, stamps, feeling and searchKeys.
    {
        const U8C = vm.runInContext('Uint8ClampedArray', page.context);
        const hexOf = (b) => Buffer.from(b).toString('hex');
        const flag = (name) => 'unproven=' + name;
        const thumb = jpeg(5);
        await goes(community.post({ text: 'a', thumbnail: thumb, unproven: { thumbnail: true } }), 'thumbnail=' + hexOf(thumb) + '\n' + flag('thumbnail'), 'a thumbnail');
        await refusedAs(community.post({ text: 'a', thumbnail: thumb }), 'unproven', 'thumbnail', 'a thumbnail without its flag');
        for (const value of [bytes(5), jpeg(131073), new U8(0), 'ffd8ff', [0xff, 0xd8, 0xff]])
            await refusedAs(community.post({ text: 'a', thumbnail: value, unproven: { thumbnail: true } }), 'field', 'thumbnail', 'a bad thumbnail');
        await goes(community.post({ text: 'a', thumbnail: jpeg(131072), unproven: { thumbnail: true } }), 'thumbnail=' + hexOf(jpeg(131072)) + '\n' + flag('thumbnail'), 'a thumbnail of 131072 bytes');
        await refusedAs(community.open({ thumbnail: thumb, unproven: { thumbnail: true } }), 'field', 'thumbnail', 'a thumbnail on an open');

        const rgba = (n) => { const b = new U8C(n); for (let i = 0; i < n; i++) b[i] = (i * 7) & 255; return b; };
        const memo = rgba(153600);
        await goes(community.post({ text: '', bodyMemo: memo, unproven: { bodyMemo: true } }), 'bodyMemo=' + hexOf(memo) + '\n' + flag('bodyMemo'), 'a memo as a Uint8ClampedArray');
        await goes(community.post({ text: '', bodyMemo: new U8(memo.buffer), unproven: { bodyMemo: true } }), 'bodyMemo=' + hexOf(memo) + '\n' + flag('bodyMemo'), 'a memo as a Uint8Array');
        await goes(community.post({ text: '', bodyMemo: memo.buffer, unproven: { bodyMemo: true } }), 'bodyMemo=' + hexOf(memo) + '\n' + flag('bodyMemo'), 'a memo as an ArrayBuffer');
        const wide = new U8C(153600 + 10);
        wide.set(memo, 6);
        await goes(community.post({ text: '', bodyMemo: new U8C(wide.buffer, 6, 153600), unproven: { bodyMemo: true } }), 'bodyMemo=' + hexOf(memo) + '\n' + flag('bodyMemo'), 'a memo view at an offset');
        await refusedAs(community.post({ text: '', bodyMemo: rgba(153599), unproven: { bodyMemo: true } }), 'field', 'bodyMemo', 'a memo one byte short');
        await refusedAs(community.post({ text: '', bodyMemo: rgba(153601), unproven: { bodyMemo: true } }), 'field', 'bodyMemo', 'a memo one byte long');
        await refusedAs(community.post({ text: '', bodyMemo: 'x', unproven: { bodyMemo: true } }), 'field', 'bodyMemo', 'a memo that is a string');
        await refusedAs(community.post({ text: 'a', bodyMemo: memo, unproven: { bodyMemo: true } }), 'field', 'bodyMemo', 'text beside a memo');
        await refusedAs(community.post({ text: 'a', bodyMemo: memo }), 'field', 'bodyMemo', 'the text conflict comes before the proof gate');
        await refusedAs(community.open({ bodyMemo: memo, unproven: { bodyMemo: true } }), 'field', 'bodyMemo', 'a memo on open');

        for (const v of [0, 1, 5])
            await goes(community.post({ text: 'a', feeling: v, unproven: { feeling: true } }), 'feeling=' + v + '\n' + flag('feeling'), 'feeling ' + v);
        for (const v of [6, -1, 1.5, '1', true, NaN, null === 1])
            await refusedAs(community.post({ text: 'a', feeling: v, unproven: { feeling: true } }), 'field', 'feeling', 'feeling ' + String(v));
        await refusedAs(community.post({ text: 'a', feeling: 0 }), 'unproven', 'feeling', 'feeling 0 without its flag');

        await goes(community.post({ text: 'a', searchKeys: ['a', '\u00e9', '\ud83d\ude00', '\u20ac', 'e'], unproven: { searchKeys: true } }),
            'searchKeys=61,c3a9,f09f9880,e282ac,65\n' + flag('searchKeys'), 'five keys');
        await goes(community.post({ text: 'a', searchKeys: ['\ud83d\ude00'.repeat(25)], unproven: { searchKeys: true } }),
            'searchKeys=' + 'f09f9880'.repeat(25) + '\n' + flag('searchKeys'), 'a key of 50 units');
        const sparse = ['a', 'b'];
        sparse[3] = 'd';
        for (const v of [[], ['a', 'b', 'c', 'd', 'e', 'f'], [''], ['a'.repeat(51)], ['\ud83d\ude00'.repeat(26)], ['\ud800'], ['a\u0000b'], [5], sparse, 'abc', { length: 1, 0: 'a' }])
            await refusedAs(community.post({ text: 'a', searchKeys: v, unproven: { searchKeys: true } }), 'field', 'searchKeys', 'searchKeys ' + JSON.stringify(v).slice(0, 30));
        await refusedAs(community.post({ text: 'a', searchKey: 'k', searchKeys: ['a'], unproven: { searchKeys: true } }), 'field', 'searchKeys', 'scalar and plural keys');
        await refusedAs(community.post({ text: 'a', searchKey: 'k', searchKeys: ['a'] }), 'field', 'searchKeys', 'the conflict comes before the proof gate');
        await goes(community.post({ text: 'a', searchKey: '', searchKeys: ['a'], unproven: { searchKeys: true } }), 'searchKeys=61\n' + flag('searchKeys'), 'an empty scalar beside plural keys');

        const stamp = (side, fill) => ({ side, rgba: new U8C(side * side * 4).fill(fill) });
        await goes(community.post({ text: 'a', stamps: [stamp(100, 1), stamp(200, 2)], unproven: { stamps: true } }),
            'stamps=100:' + '01'.repeat(40000) + ',200:' + '02'.repeat(160000) + '\n' + flag('stamps'), 'a small and a large stamp');
        await goes(community.post({ text: 'a', stamps: [stamp(200, 2), stamp(100, 3), stamp(100, 4)], unproven: { stamps: true } }),
            'stamps=200:' + '02'.repeat(160000) + ',100:' + '03'.repeat(40000) + ',100:' + '04'.repeat(40000) + '\n' + flag('stamps'), 'stamps at 240000 bytes');
        const noMore = [[stamp(200, 1), stamp(200, 1)], [stamp(200, 1), stamp(100, 1), stamp(100, 1), stamp(100, 1)], [],
            Array.from({ length: 101 }, () => stamp(100, 1)), [{ side: 100, rgba: new U8C(39999) }], [{ side: 150, rgba: new U8C(90000) }],
            [{ side: 100 }], [null], 'x', [{ side: 100, rgba: [1, 2] }]];
        for (const v of noMore)
            await refusedAs(community.post({ text: 'a', stamps: v, unproven: { stamps: true } }), 'field', 'stamps', 'stamps ' + (Array.isArray(v) ? v.length + ' entries' : typeof v));
        const stampView = new U8C(40000 + 8);
        stampView.fill(9, 4, 40004);
        await goes(community.post({ text: 'a', stamps: [{ side: 100, rgba: new U8C(stampView.buffer, 4, 40000) }], unproven: { stamps: true } }),
            'stamps=100:' + '09'.repeat(40000) + '\n' + flag('stamps'), 'a stamp view at an offset');
        await goes(community.post({ text: 'a', thumbnail: thumb, feeling: 2, searchKeys: ['k'], unproven: { thumbnail: true, feeling: true, searchKeys: true } }),
            'thumbnail=' + hexOf(thumb) + '\nfeeling=2\nsearchKeys=6b\n' + flag('thumbnail,feeling,searchKeys'), 'several of the new extras together');
    }

    // Caps and shapes.
    const bad = [
        ['appData', bytes(1025)], ['appData', new U8(0)], ['appData', [1, 2]], ['appData', 'text'],
        ['externalImage', jpeg(524289)], ['externalImage', bytes(64)], ['externalImage', new U8([0xff, 0xd8])],
        ['externalImage', png(2097153)], ['externalImage', png(7)], ['externalImage', 'data:image/jpeg;base64,/9j/'],
        ['externalImage', 'data:image/png;base64,iVBORw0KGgo'], ['externalImage', 'data:image/png;base64,iVBORw0K*go='],
        ['externalImage', 'data:image/png;base64,/9j/4AAQ'], ['externalImage', 'data:image/png;base64,'], ['externalImage', 'iVBORw0KGgo='],
        ['externalUrl', 'x'.repeat(256)], ['externalUrl', ''], ['externalUrl', 'has space'], ['externalUrl', 'café'], ['externalUrl', 5],
    ];
    for (const [name, value] of bad)
        await refusedAs(community.post({ text: 'a', [name]: value, unproven: ok }), 'field', name, name + ' ' + (typeof value === 'string' ? JSON.stringify(value.slice(0, 12)) : String(value && value.length)));
    await goes(community.post({ text: 'a', appData: bytes(1024), unproven: ok }), 'appData=' + '07'.repeat(1024) + '\nunproven=appData,externalUrl,externalImage,externalBinary,postId', '1024 bytes of appData');
    await goes(community.post({ text: 'a', externalUrl: 'u'.repeat(255), unproven: ok }), 'externalUrl=' + 'u'.repeat(255) + '\nunproven=appData,externalUrl,externalImage,externalBinary,postId', 'a 255 character URL');

    // A post id for an open is 1 to 22 characters.
    for (const value of ['x'.repeat(23), 'a/b', '', 7])
        await refusedAs(community.open({ postId: value, unproven: { postId: true } }), 'field', 'postId', 'open postId ' + JSON.stringify(value));
    check((await (async () => { const p = community.open({ postId: 'x'.repeat(22), unproven: { postId: true } }); const t = page.opens[page.opens.length - 1]; page.notify(page.state.next - 1, '{"result":"opened","reason":"","retryMs":0,"field":"","passed":"","unsupported":""}'); await p; return t; })()) === 'postId=' + 'x'.repeat(22) + '\nunproven=postId', 'a 22 character post id goes with an open');

    // Names that aren't fields.
    await refusedAs(community.post({ text: 'a', image: jpeg(8) }), 'field', 'image', 'an unknown name');
    await refusedAs(community.post({ text: 'a', unproven: { image: true } }), 'field', 'image', 'an unknown unproven flag');
    await refusedAs(community.post({ text: 'a', unproven: { appData: 'yes' } }), 'field', 'appData', 'a flag that is not a boolean');
    await refusedAs(community.post({ text: 'a', unproven: 'all' }), 'field', 'unproven', 'unproven that is not an object');
    await refusedAs(community.post({ text: 'a', get appData() { throw new Error('boom'); } }), 'field', 'extras', 'an extra whose getter throws');

    // open: no options, a community, a post id, and what it can't take.
    const plain = community.open();
    check(page.opens[page.opens.length - 1] === '', 'open() hands the engine empty extras text');
    page.notify(page.state.next - 1, '{"result":"opened","reason":"","retryMs":0,"field":"","passed":"","unsupported":""}');
    let r = await plain;
    check(r.ok === true && r.result === 'opened', 'opened is ok', JSON.stringify(r));
    const withId = community.open({ communityId: 43 });
    check(page.opens[page.opens.length - 1] === 'communityId=43', 'open with communityId', page.opens[page.opens.length - 1]);
    page.notify(page.state.next - 1, '{"result":"opened","reason":"","retryMs":0,"field":"","passed":"communityId","unsupported":""}');
    r = await withId;
    check(r.passed.join() === 'communityId' && Object.isFrozen(r.passed), 'passed lists what the library got', JSON.stringify(r));
    const withPost = community.open({ postId: 'AYMH', unproven: { postId: true } });
    check(page.opens[page.opens.length - 1] === 'postId=AYMH\nunproven=postId', 'open with a postId', page.opens[page.opens.length - 1]);
    page.notify(page.state.next - 1, '{"result":"refused","reason":"unsupported","retryMs":0,"field":"postId","unsupported":"postId"}');
    r = await withPost;
    check(r.ok === false && r.reason === 'unsupported' && r.field === 'postId' && r.unsupported.join() === 'postId', 'the library refusing a field comes back named', JSON.stringify(r));
    await refusedAs(community.open({ postId: 'AYMH' }), 'unproven', 'postId', 'open postId without its flag');
    await refusedAs(community.open({ appData: bytes(4), unproven: ok }), 'field', 'appData', 'open with appData, which only a post takes');
    await refusedAs(community.open({ text: 'x' }), 'field', 'text', 'open with text');
    await refusedAs(community.open('43'), 'field', 'options', 'open with a string');
    page.state.refuse = true;
    r = await community.open();
    check(r.result === 'failed' && r.reason === 'thread', 'open with no request number fails with thread');
    page.state.refuse = false;
}

main().catch((e) => {
    console.log('FAIL ' + (e && e.stack || e));
    process.exit(1);
});
