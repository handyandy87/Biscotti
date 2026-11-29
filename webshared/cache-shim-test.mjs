// Runs cache-shim.js against a small fake IndexedDB and checks the limits, the matching rules,
// rollback on a failed transaction and the error paths.
//
//   node cache-shim-test.mjs
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const here = path.dirname(fileURLToPath(import.meta.url));
const source = fs.readFileSync(path.join(here, 'cache-shim.js'), 'utf8');

// One database per name. Transactions run one at a time in creation order, each on a snapshot
// that replaces the data only when it completes, which is the part of IndexedDB the helper uses.
class FakeIDB {
    constructor() {
        this.databases = new Map();
        this.failOpen = 0;
        this.failPut = 0;
        this.opens = 0;
    }

    open(name, version) {
        this.opens++;
        const opening = {};
        setImmediate(() => {
            if (this.failOpen > 0) {
                this.failOpen--;
                opening.error = new DOMException('open failed', 'UnknownError');
                opening.onerror && opening.onerror();
                return;
            }
            let data = this.databases.get(name);
            if (!data) {
                data = { stores: new Map(), idb: this };
                this.databases.set(name, data);
                opening.result = new FakeDatabase(data);
                opening.onupgradeneeded && opening.onupgradeneeded();
            }
            opening.result = new FakeDatabase(data);
            opening.onsuccess && opening.onsuccess();
        });
        return opening;
    }
}

class FakeDatabase {
    constructor(data) {
        this.data = data;
    }

    createObjectStore(name, options) {
        const store = { keyPath: options && options.keyPath, map: new Map() };
        this.data.stores.set(name, store);
        return { put(value, key) { store.map.set(store.keyPath ? value[store.keyPath] : key, structuredClone(value)); } };
    }

    close() {}

    transaction(names, mode) {
        for (const name of names)
            if (!this.data.stores.has(name))
                throw new DOMException('no store ' + name, 'NotFoundError');
        return new FakeTransaction(this, names, mode);
    }
}

function compareKeys(a, b) {
    return a < b ? -1 : a > b ? 1 : 0;
}

class FakeStore {
    constructor(store, transaction) {
        this.store = store;
        this.transaction = transaction;
    }

    request(work) {
        const transaction = this.transaction;
        const request = {};
        transaction.pending++;
        transaction.ready.then(() => setImmediate(() => {
            if (transaction.finished) return;
            transaction.pending--;
            transaction.ensureCopy();
            try {
                request.result = work();
            } catch (failure) {
                request.error = failure;
                request.onerror && request.onerror();
                transaction.abort(failure);
                return;
            }
            request.onsuccess && request.onsuccess();
            transaction.settle();
        }));
        return request;
    }

    // The table is the transaction's own copy.
    table() {
        return this.transaction.copy.get(this.name);
    }

    getAll() {
        return this.request(() => [...this.table().map.entries()]
            .sort((a, b) => compareKeys(a[0], b[0]))
            .map(pair => structuredClone(pair[1])));
    }

    get(key) {
        return this.request(() => {
            const value = this.table().map.get(key);
            return value === undefined ? undefined : structuredClone(value);
        });
    }

    put(value, key) {
        return this.request(() => {
            if (this.transaction.mode !== 'readwrite')
                throw new DOMException('read only', 'ReadOnlyError');
            const idb = this.transaction.db.data.idb;
            if (idb.failPut > 0) {
                idb.failPut--;
                throw new DOMException('disk full', 'QuotaExceededError');
            }
            const table = this.table();
            table.map.set(table.keyPath ? value[table.keyPath] : key, structuredClone(value));
            return key;
        });
    }

    delete(key) {
        return this.request(() => {
            this.table().map.delete(key);
        });
    }
}

class FakeTransaction {
    constructor(db, names, mode) {
        this.db = db;
        this.mode = mode;
        this.pending = 0;
        this.finished = false;
        this.copy = null;
        this.ready = db.data.last || Promise.resolve();
        this.done = new Promise(resolve => {
            this.markDone = resolve;
        });
        db.data.last = this.done;
    }

    objectStore(name) {
        const store = new FakeStore(this.db.data.stores.get(name), this);
        store.name = name;
        return store;
    }

    ensureCopy() {
        if (this.copy)
            return;
        this.copy = new Map();
        for (const [name, store] of this.db.data.stores)
            this.copy.set(name, { keyPath: store.keyPath, map: structuredClone(store.map) });
    }

    settle() {
        if (this.finished || this.pending > 0)
            return;
        this.finished = true;
        for (const [name, table] of this.copy)
            this.db.data.stores.get(name).map = table.map;
        this.markDone();
        this.oncomplete && this.oncomplete();
    }

    abort(reason) {
        if (this.finished)
            return;
        this.finished = true;
        this.error = reason;
        this.markDone();
        setImmediate(() => this.onabort && this.onabort());
    }
}

let failures = 0;
let checks = 0;
function check(ok, name, detail) {
    checks++;
    if (!ok) {
        failures++;
        console.log('FAIL ' + name + (detail === undefined ? '' : ': ' + detail));
    }
}

async function rejects(operation, name, label) {
    try {
        await operation();
    } catch (failure) {
        check(failure && failure.name === name, label, 'got ' + (failure && failure.name));
        return;
    }
    check(false, label, 'did not reject');
}

function install(idb, flags) {
    const win = Object.assign({
        __biscottiCacheShimEnabled: true,
        isSecureContext: true
    }, flags);
    if (idb !== null) {
        globalThis.indexedDB = idb;
        win.indexedDB = idb;
    } else
        delete globalThis.indexedDB;
    new Function('window', source)(win);
    return win;
}

function state(idb) {
    return idb.databases.get('biscotti-owned-cache-v1').stores.get('meta').map.get('state');
}

const MiB = 1024 * 1024;
const base = 'https://cache-test.invalid/';

// Gates: the helper installs only when all three conditions hold, and only once.
{
    const idb = new FakeIDB();
    check(install(idb, { __biscottiCacheShimEnabled: false }).biscottiCaches === undefined, 'off without the flag');
    check(install(idb, { isSecureContext: false }).biscottiCaches === undefined, 'off without a secure context');
    check(install(null, {}).biscottiCaches === undefined, 'off without indexedDB');
    check(idb.opens === 0, 'a gated helper does not open the database');
    const win = install(idb, {});
    check(typeof win.biscottiCaches === 'object', 'installs when enabled');
    check(idb.opens === 0, 'loading does not open the database');
}

const idb = new FakeIDB();
const win = install(idb, {});
const storage = win.biscottiCaches;

// Open, put, match, with the fields a Response keeps.
{
    const cache = await storage.open('main');
    const request = new Request(base + 'item?q=1#first', { headers: { 'Accept-Language': 'en-US' } });
    await cache.put(request, new Response('first', {
        status: 201,
        statusText: 'Made',
        headers: { Vary: ' Accept-Language ', 'X-Test': 'yes' }
    }));
    const found = await cache.match(new Request(base + 'item?q=1#second', { headers: { 'Accept-Language': 'en-US' } }));
    check(found && found.status === 201 && found.statusText === 'Made', 'status survives');
    check(found && found.headers.get('x-test') === 'yes', 'headers survive');
    check(found && await found.text() === 'first', 'body survives');
    check(!await cache.match(base + 'item?q=1'), 'vary mismatch misses');
    check(await cache.match(base + 'item?q=1', { ignoreVary: true }), 'ignoreVary');
    check(await cache.match(base + 'item?q=2', { ignoreSearch: true, ignoreVary: true }), 'ignoreSearch');
    check(!await cache.match(base + 'item?q=2', { ignoreVary: true }), 'a different search misses');
    const post = new Request(base + 'item?q=1', { method: 'POST' });
    check(!await cache.match(post, { ignoreVary: true }), 'a POST query misses');
    check(await cache.match(post, { ignoreMethod: true, ignoreVary: true }), 'ignoreMethod');
    check((await cache.keys()).length === 1, 'one key');
    check((await cache.keys(base + 'other')).length === 0, 'keys filtered by request');
    check((await cache.keys(base + 'item?q=1', { ignoreVary: true })).length === 1, 'keys filtered, match');
    check(await storage.match(request, { cacheName: 'main' }), 'storage.match with cacheName');
    check(await storage.match(request), 'storage.match over every cache');
    check(!await storage.match(request, { cacheName: 'absent' }), 'storage.match with an absent cache');
    check((await storage.keys()).join() === 'main', 'storage.keys');
}

// put rejections leave the stored entry alone.
{
    const cache = await storage.open('main');
    const before = state(idb);
    await rejects(() => cache.put(new Request(base + 'x', { method: 'POST' }), new Response('bad')), 'TypeError', 'put of a POST');
    await rejects(() => cache.put('data:text/plain,hi', new Response('bad')), 'TypeError', 'put of a data URL');
    await rejects(() => cache.put(base + 'x', new Response('bad', { headers: { Vary: '*' } })), 'TypeError', 'Vary star');
    await rejects(() => cache.put(base + 'x', new Response('bad', { status: 206 })), 'TypeError', 'status 206');
    await rejects(() => cache.put(base + 'x', Response.error()), 'TypeError', 'an error response (not default, basic or cors)');
    await rejects(() => cache.put(base + 'x', 'not a response'), 'TypeError', 'a non-Response');
    const used = new Response('used');
    await used.text();
    await rejects(() => cache.put(base + 'x', used), 'TypeError', 'a used body');
    await rejects(() => cache.put(base + 'x', new Response(new Uint8Array(MiB + 1))), 'QuotaExceededError', 'a body over 1 MiB');
    await rejects(() => cache.put(base + 'x', new Response('a', { headers: { 'X-Big': 'z'.repeat(17000) } })), 'QuotaExceededError', 'metadata over 16 KiB');
    check(JSON.stringify(state(idb)) === JSON.stringify(before), 'rejections change no counters');
    const old = await cache.match(base + 'item?q=1', { ignoreVary: true });
    check(old && await old.text() === 'first', 'rejections keep the old entry');
    await cache.put(base + 'exact', new Response(new Uint8Array(MiB)));
    const exact = await cache.match(base + 'exact');
    check(exact && (await exact.arrayBuffer()).byteLength === MiB, 'a 1 MiB body fits');
    await cache.delete(base + 'exact');
}

// Replacing an entry keeps the count and adjusts the size.
{
    const cache = await storage.open('replace');
    await cache.put(base + 'r', new Response('aaaa'));
    const one = state(idb);
    await cache.put(base + 'r', new Response('bbbbbbbb'));
    const two = state(idb);
    check(two.count === one.count && two.bytes === one.bytes + 4, 'replace swaps the cost');
    check(await (await cache.match(base + 'r')).text() === 'bbbbbbbb', 'replace stores the new body');
    check(await cache.delete(base + 'r'), 'delete returns true');
    check(!await cache.delete(base + 'r'), 'delete of nothing returns false');
    check(!await cache.match(base + 'r'), 'deleted entry is gone');
    const empty = await cache.put(base + 'n', new Response(null, { status: 204 }));
    const none = await cache.match(base + 'n');
    check(none && none.status === 204, 'a 204 comes back');
    await storage.delete('replace');
}

// Pending bodies: two at once, a third is refused.
{
    const cache = await storage.open('pending');
    const results = await Promise.allSettled([
        cache.put(base + 'p1', new Response('1')),
        cache.put(base + 'p2', new Response('2')),
        cache.put(base + 'p3', new Response('3'))
    ]);
    check(results[0].status === 'fulfilled' && results[1].status === 'fulfilled', 'two concurrent puts');
    check(results[2].status === 'rejected' && results[2].reason.name === 'InvalidStateError', 'a third concurrent put is refused');
    check((await cache.keys()).length === 2, 'both accepted puts persist');
    await cache.put(base + 'p3', new Response('3'));
    check((await cache.keys()).length === 3, 'a later put works once the others finish');
    await storage.delete('pending');
}

// Size limit: seven 1 MiB bodies fit in 8 MiB, the eighth does not.
{
    const cache = await storage.open('quota');
    for (let i = 0; i < 7; i++)
        await cache.put(base + 'q/' + i, new Response(new Uint8Array(MiB)));
    await rejects(() => cache.put(base + 'q/7', new Response(new Uint8Array(MiB))), 'QuotaExceededError', 'the eighth MiB');
    check((await cache.keys()).length === 7, 'the refused put adds nothing');
    await cache.put(base + 'q/0', new Response(new Uint8Array(MiB)));
    check(state(idb).count >= 7, 'replacing at the limit works');
    await storage.delete('quota');
}

// Entry limit: 256 across the database.
{
    const cache = await storage.open('count');
    const start = state(idb).count;
    for (let i = start; i < 256; i++)
        await cache.put(base + 'c/' + i, new Response('x'));
    check(state(idb).count === 256, 'reaches 256 entries');
    await rejects(() => cache.put(base + 'c/over', new Response('x')), 'QuotaExceededError', 'entry 257');
    await cache.put(base + 'c/' + start, new Response('y'));
    check(state(idb).count === 256, 'replacing at 256 entries works');
    await storage.delete('count');
    check(state(idb).count === start && state(idb).bytes >= 0, 'deleting the cache frees its entries');
}

// Cache limit: 32 names, an existing name still opens.
{
    const existing = (await storage.keys()).length;
    for (let i = existing; i < 32; i++)
        await storage.open('n' + i);
    check((await storage.keys()).length === 32, 'reaches 32 caches');
    await rejects(() => storage.open('n-over'), 'QuotaExceededError', 'cache 33');
    check(await storage.open('main'), 'an existing name opens at 32');
    await rejects(() => storage.open('z'.repeat(257)), 'TypeError', 'a name over 256 bytes');
    for (let i = existing; i < 32; i++)
        await storage.delete('n' + i);
    check(await storage.open('n-after'), 'a deleted name frees a slot');
    await storage.delete('n-after');
}

// Deleted handles reject.
{
    const cache = await storage.open('gone');
    await cache.put(base + 'g', new Response('g'));
    check(await storage.delete('gone'), 'storage.delete returns true');
    check(!await storage.delete('gone'), 'storage.delete of nothing returns false');
    await rejects(() => cache.match(base + 'g'), 'InvalidStateError', 'match on a deleted cache');
    await rejects(() => cache.put(base + 'g', new Response('g')), 'InvalidStateError', 'put on a deleted cache');
    await rejects(() => cache.delete(base + 'g'), 'InvalidStateError', 'delete on a deleted cache');
    await rejects(() => cache.keys(), 'InvalidStateError', 'keys on a deleted cache');
}

// A failed transaction rolls back. The old entry stays and a later put works.
{
    const cache = await storage.open('fail');
    await cache.put(base + 'f', new Response('old'));
    const before = JSON.stringify(state(idb));
    idb.failPut = 1;
    await rejects(() => cache.put(base + 'f', new Response('new')), 'QuotaExceededError', 'a put the store refuses');
    check(JSON.stringify(state(idb)) === before, 'a failed put rolls its counters back');
    check(await (await cache.match(base + 'f')).text() === 'old', 'a failed put keeps the old body');
    await cache.put(base + 'f', new Response('new'));
    check(await (await cache.match(base + 'f')).text() === 'new', 'a put works after a failure');
    await storage.delete('fail');
}

// The data survives a new page that loads the helper again over the same database.
{
    const cache = await storage.open('persist');
    await cache.put(base + 'keep', new Response('kept'));
    const second = install(idb, {}).biscottiCaches;
    const again = await second.open('persist');
    const found = await again.match(base + 'keep');
    check(found && await found.text() === 'kept', 'a second page reads the first one\'s entry');
    await storage.delete('persist');
}

// Damage: a missing body and missing metadata are errors, not empty answers.
{
    const cache = await storage.open('damage');
    await cache.put(base + 'd', new Response('d'));
    const bodies = idb.databases.get('biscotti-owned-cache-v1').stores.get('bodies').map;
    const saved = new Map(bodies);
    bodies.clear();
    await rejects(() => cache.match(base + 'd'), 'UnknownError', 'a missing body');
    for (const [key, value] of saved)
        bodies.set(key, value);
    const meta = idb.databases.get('biscotti-owned-cache-v1').stores.get('meta').map;
    const keep = meta.get('state');
    meta.delete('state');
    await rejects(() => cache.keys(), 'InvalidStateError', 'missing metadata');
    meta.set('state', keep);
    await storage.delete('damage');
}

// A failed open is not remembered.
{
    const fresh = new FakeIDB();
    const other = install(fresh, {}).biscottiCaches;
    fresh.failOpen = 1;
    await rejects(() => other.open('x'), 'UnknownError', 'a failed open rejects');
    check(await other.open('x'), 'the next call opens again');
}

console.log('cache-shim ' + (checks - failures) + '/' + checks + (failures ? ' FAILED' : ' ok'));
process.exit(failures ? 1 : 0);
