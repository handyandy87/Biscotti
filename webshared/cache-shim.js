// biscottiCaches: open, match, put, delete and keys over IndexedDB, for pages the app owns. It
// loads only when the engine set __biscottiCacheShimEnabled (WEBKIT_CACHE_SHIM=1) and leaves the
// native caches object alone. GET requests and readable responses only, bodies up to 1 MiB,
// 256 entries and 32 caches in one database, 8 MiB of logical size. IndexedDB does not use the
// .new save protocol, so an interrupted write is not recovered.
(function (global) {
    'use strict';

    if (!global.__biscottiCacheShimEnabled || !global.isSecureContext ||
        !global.indexedDB || global.biscottiCaches)
        return;

    var quota = 8 * 1024 * 1024;
    var bodyLimit = 1024 * 1024;
    var metadataLimit = 16 * 1024;
    var entryLimit = 256;
    var cacheLimit = 32;
    var pendingBodies = 0;
    var encoder = new TextEncoder();

    function error(name, message) {
        return new DOMException(message, name);
    }

    function request(input) {
        return input instanceof Request ? input : new Request(input);
    }

    function urlKey(value, ignoreSearch) {
        var url = new URL(value);
        url.hash = '';
        if (ignoreSearch)
            url.search = '';
        return url.href;
    }

    function matches(query, entry, options) {
        options = options || {};
        if (!options.ignoreMethod && query.method !== 'GET')
            return false;
        if (urlKey(query.url, options.ignoreSearch) !==
            urlKey(entry.url, options.ignoreSearch))
            return false;
        if (options.ignoreVary)
            return true;
        var storedHeaders = new Headers(entry.requestHeaders);
        return entry.vary.every(function (name) {
            return name !== '*' &&
                query.headers.get(name) === storedHeaders.get(name);
        });
    }

    async function readBody(response) {
        if (!response.body)
            return new ArrayBuffer(0);
        if (typeof response.body.getReader !== 'function')
            throw new TypeError('A readable response stream is required');

        var reader = response.body.getReader();
        var chunks = [];
        var size = 0;
        try {
            for (;;) {
                var part = await reader.read();
                if (part.done)
                    break;
                size += part.value.byteLength;
                if (size > bodyLimit) {
                    // A cloned body's cancel waits for the other branch, so it is not awaited.
                    reader.cancel().catch(function () {});
                    throw error('QuotaExceededError', 'The cache body is too large');
                }
                chunks.push(new Uint8Array(part.value));
            }
        } finally {
            reader.releaseLock();
        }

        var result = new Uint8Array(size);
        var offset = 0;
        chunks.forEach(function (chunk) {
            result.set(chunk, offset);
            offset += chunk.length;
        });
        return result.buffer;
    }

    var database = null;

    function openDatabase() {
        return new Promise(function (resolve, reject) {
            var opening = indexedDB.open('biscotti-owned-cache-v1', 1);
            opening.onupgradeneeded = function () {
                var db = opening.result;
                db.createObjectStore('caches', { keyPath: 'name' });
                db.createObjectStore('entries', { keyPath: 'id' });
                db.createObjectStore('bodies');
                var meta = db.createObjectStore('meta');
                meta.put({
                    nextCache: 1,
                    nextEntry: 1,
                    bytes: 0,
                    count: 0
                }, 'state');
            };
            opening.onerror = function () {
                reject(opening.error);
            };
            opening.onblocked = function () {
                reject(error('InvalidStateError', 'The cache database is blocked'));
            };
            opening.onsuccess = function () {
                var db = opening.result;
                db.onversionchange = function () {
                    db.close();
                    database = null;
                };
                resolve(db);
            };
        });
    }

    // The database opens on first use. A failed open is not kept, so a later call tries again.
    function getDatabase() {
        if (!database) {
            database = openDatabase();
            database.catch(function () {
                database = null;
            });
        }
        return database;
    }

    async function transact(mode, action) {
        var db = await getDatabase();
        return new Promise(function (resolve, reject) {
            var transaction;
            try {
                transaction = db.transaction(
                    ['caches', 'entries', 'bodies', 'meta'], mode);
            } catch (failure) {
                reject(failure);
                return;
            }

            var stores = {};
            ['caches', 'entries', 'bodies', 'meta'].forEach(function (name) {
                stores[name] = transaction.objectStore(name);
            });

            var requests = [
                stores.caches.getAll(),
                stores.entries.getAll(),
                stores.meta.get('state')
            ];
            var remaining = requests.length;
            var result;
            var failure;

            function abort(reason) {
                failure = reason;
                transaction.abort();
            }

            requests.forEach(function (operation) {
                operation.onsuccess = function () {
                    if (--remaining)
                        return;
                    try {
                        if (!requests[2].result)
                            throw error('InvalidStateError', 'Cache metadata is missing');
                        action(stores, requests[0].result, requests[1].result,
                            requests[2].result, function (value) {
                                result = value;
                            }, abort);
                    } catch (reason) {
                        abort(reason);
                    }
                };
            });

            transaction.oncomplete = function () {
                resolve(result);
            };
            transaction.onabort = function () {
                reject(failure || transaction.error ||
                    error('UnknownError', 'The cache transaction failed'));
            };
        });
    }

    function checkHandle(caches, name, id) {
        if (!caches.some(function (cache) {
            return cache.name === name && cache.id === id;
        }))
            throw error('InvalidStateError', 'This cache was deleted');
    }

    function removeEntries(stores, entries, state, predicate) {
        var removed = false;
        entries.forEach(function (entry) {
            if (!predicate(entry))
                return;
            removed = true;
            stores.entries.delete(entry.id);
            stores.bodies.delete(entry.id);
            state.bytes -= entry.cost;
            state.count--;
        });
        return removed;
    }

    function responseFrom(entry, body) {
        if (!(body instanceof ArrayBuffer))
            throw error('UnknownError', 'The cached body is missing');
        var noBody = entry.status === 204 || entry.status === 205 ||
            entry.status === 304;
        return new Response(noBody ? null : body, {
            status: entry.status,
            statusText: entry.statusText,
            headers: entry.headers
        });
    }

    function cacheHandle(name, id) {
        return {
            match: async function (input, options) {
                var query = request(input);
                return transact('readonly', function (stores, caches, entries,
                    state, done, abort) {
                    checkHandle(caches, name, id);
                    var found = entries.find(function (entry) {
                        return entry.cache === id && matches(query, entry, options);
                    });
                    if (!found) {
                        done(undefined);
                        return;
                    }
                    var reading = stores.bodies.get(found.id);
                    reading.onsuccess = function () {
                        try {
                            done(responseFrom(found, reading.result));
                        } catch (failure) {
                            abort(failure);
                        }
                    };
                });
            },

            put: async function (input, response) {
                var query = request(input);
                var url = new URL(query.url);
                if (query.method !== 'GET' ||
                    (url.protocol !== 'http:' && url.protocol !== 'https:'))
                    throw new TypeError('Cache put requires an HTTP GET request');
                if (!(response instanceof Response) || response.bodyUsed ||
                    response.status < 200 || response.status > 599 ||
                    response.status === 206 ||
                    ['default', 'basic', 'cors'].indexOf(response.type) < 0)
                    throw new TypeError('This response cannot be cached');

                var vary = (response.headers.get('vary') || '').split(',')
                    .map(function (name) {
                        return name.trim().toLowerCase();
                    }).filter(Boolean);
                if (vary.indexOf('*') >= 0)
                    throw new TypeError('Vary star cannot be cached');

                var entry = {
                    id: 0,
                    cache: id,
                    url: urlKey(query.url, false),
                    requestHeaders: Array.from(query.headers.entries()),
                    status: response.status,
                    statusText: response.statusText,
                    headers: Array.from(response.headers.entries()),
                    vary: vary,
                    cost: 0
                };
                var metadataBytes = encoder.encode(JSON.stringify(entry)).length;
                if (metadataBytes > metadataLimit)
                    throw error('QuotaExceededError', 'The cache metadata is too large');
                if (pendingBodies >= 2)
                    throw error('InvalidStateError', 'The cache has two pending bodies');

                pendingBodies++;
                try {
                    var body = await readBody(response.clone());
                    entry.cost = body.byteLength + metadataBytes + 1024;

                    await transact('readwrite', function (stores, caches, entries,
                        state, done) {
                        checkHandle(caches, name, id);
                        var replacing = entries.filter(function (old) {
                            return old.cache === id && matches(query, old, {});
                        });
                        var freed = replacing.reduce(function (sum, old) {
                            return sum + old.cost;
                        }, 0);
                        if (state.bytes - freed + entry.cost > quota ||
                            state.count - replacing.length + 1 > entryLimit)
                            throw error('QuotaExceededError', 'The cache quota is full');

                        removeEntries(stores, entries, state, function (old) {
                            return replacing.indexOf(old) >= 0;
                        });
                        entry.id = state.nextEntry++;
                        state.bytes += entry.cost;
                        state.count++;
                        stores.entries.put(entry);
                        stores.bodies.put(body, entry.id);
                        stores.meta.put(state, 'state');
                        done(undefined);
                    });
                } finally {
                    pendingBodies--;
                }
            },

            delete: async function (input, options) {
                var query = request(input);
                return transact('readwrite', function (stores, caches, entries,
                    state, done) {
                    checkHandle(caches, name, id);
                    var removed = removeEntries(stores, entries, state,
                        function (entry) {
                            return entry.cache === id && matches(query, entry, options);
                        });
                    stores.meta.put(state, 'state');
                    done(removed);
                });
            },

            keys: async function (input, options) {
                var query = input === undefined ? null : request(input);
                return transact('readonly', function (stores, caches, entries,
                    state, done) {
                    checkHandle(caches, name, id);
                    done(entries.filter(function (entry) {
                        return entry.cache === id &&
                            (!query || matches(query, entry, options));
                    }).map(function (entry) {
                        return new Request(entry.url, {
                            headers: entry.requestHeaders
                        });
                    }));
                });
            }
        };
    }

    var storage = {
        open: async function (value) {
            var name = String(value);
            if (encoder.encode(name).length > 256)
                throw new TypeError('The cache name is too long');
            return transact('readwrite', function (stores, caches, entries,
                state, done) {
                var found = caches.find(function (cache) {
                    return cache.name === name;
                });
                if (!found) {
                    if (caches.length >= cacheLimit)
                        throw error('QuotaExceededError', 'There are too many caches');
                    found = { name: name, id: state.nextCache++ };
                    stores.caches.put(found);
                    stores.meta.put(state, 'state');
                }
                done(cacheHandle(name, found.id));
            });
        },

        delete: async function (value) {
            var name = String(value);
            return transact('readwrite', function (stores, caches, entries,
                state, done) {
                var found = caches.find(function (cache) {
                    return cache.name === name;
                });
                if (!found) {
                    done(false);
                    return;
                }
                removeEntries(stores, entries, state, function (entry) {
                    return entry.cache === found.id;
                });
                stores.caches.delete(name);
                stores.meta.put(state, 'state');
                done(true);
            });
        },

        keys: async function () {
            return transact('readonly', function (stores, caches, entries,
                state, done) {
                caches.sort(function (a, b) {
                    return a.id - b.id;
                });
                done(caches.map(function (cache) {
                    return cache.name;
                }));
            });
        },

        match: async function (input, options) {
            options = options || {};
            var existing = await storage.keys();
            var names = options.cacheName === undefined ?
                existing : [String(options.cacheName)];
            for (var i = 0; i < names.length; i++) {
                if (existing.indexOf(names[i]) < 0)
                    continue;
                var cache = await storage.open(names[i]);
                var found = await cache.match(input, options);
                if (found)
                    return found;
            }
            return undefined;
        }
    };

    Object.defineProperty(global, 'biscottiCaches', { value: storage });
})(window);
