# JS runtime

What script can rely on in a page Biscotti runs, and how to bundle npm code for it. The page is a
WebKit page (WebKitGTK 2.50.4, JavaScriptCore with the asm LLInt and the baseline and DFG JITs), not a Node process. There is no
`require`, no `process`, no `Buffer`, no file system and no raw sockets. A bundler fills in the
parts of Node a library names, and the table says which web APIs are there to build on.

This page is versioned with the engine pin. A pin bump can change a row, and the
[feature probe](features.md) run on the console is what settles each one.

## How to read the tables

The state column follows ECMA-429, the Minimum Common Web API list from WinterTC, which names the
web APIs a server or embedded runtime is expected to give a program.

| state | meaning |
|---|---|
| have | The code has it on and nothing known breaks it. |
| partial | It's there with a gap or a limit, in the notes. |
| missing | Not in the engine, or compiled out. |
| unverified | The sources say it's on, and no console run has confirmed it. |

I read these from the engine's sources and the assessments of 2026-10-05, not from a console run.
Every row marked unverified has a probe row in [features](features.md), and `biscotti-features row:`
lines in `log.txt` are the answer. When a console run disagrees with this page, the run wins and
the row changes.

## Minimum common API

| API | State | Notes |
|---|---|---|
| `console` | have | `console.log`, `warn` and `error` reach `log.txt` through `Biscotti::Log`, objects printed as JSON. See [logging](logging.md). |
| `setTimeout`, `setInterval`, `clearTimeout`, `clearInterval`, `queueMicrotask` | have | |
| `structuredClone`, `atob`, `btoa` | have | |
| `reportError` | unverified | |
| `Event`, `EventTarget`, `CustomEvent`, `AbortController`, `AbortSignal` | have | `AbortSignal.timeout` and `AbortSignal.any` are in 2.50. |
| `DOMException` | have | |
| `URL`, `URLSearchParams`, `URLPattern` | have | `URLPattern` is on by WebCore's default. |
| `TextEncoder`, `TextDecoder` | have | |
| `TextEncoderStream`, `TextDecoderStream` | unverified | |
| `fetch`, `Request`, `Response`, `Headers`, `FormData` | have | Over curl with HTTP/2 and the console's TLS limits, see [network](../network.md). CORS applies as in any page. |
| `Blob`, `File` | have | |
| `ReadableStream`, `WritableStream`, `TransformStream`, queuing strategies | unverified | The IDL is there. Whether byte streams and BYOB readers work isn't checked. |
| `CompressionStream`, `DecompressionStream` | have | On through `WEBKIT_WEB_PARITY`, which is on unless `0`. |
| `crypto.getRandomValues`, `crypto.randomUUID` | unverified | OpenSSL's seed had trouble in one test app, see the entropy notes in [posix](posix.md). |
| `crypto.subtle` | partial | SHA-1, SHA-2, HMAC, AES (CBC, CFB, CTR, GCM, KW), ECDSA, ECDH, HKDF, PBKDF2, RSA. No Ed25519 or X25519. Use `@noble/curves` for those. WebKit gives it to secure contexts, so a page from plain `http:` may not have it. The probe says. |
| `performance.now` | have | |
| `navigator.userAgent` | have | The app sets it. A Wii U user agent makes some sites turn the page down. |
| `WebAssembly` | missing | Compiled out by default. An engine built with `JSC_WASM=1` has it as an interpreter, on with `WEBKIT_WASM=1` and `WEBKIT_TYPED_ARRAY_LE=1`, each memory up to 64 MiB. The console build of it doesn't exist yet, so a Wasm build of a library needs a JS build instead. |
| `self`, `globalThis` | have | |
| `Intl` | partial | ICU data is 70. Newer locales and time zone rules are missing, and `Temporal` is off. |
| `WebSocket` | partial | Four at once by default (`WEBKIT_MAX_WEBSOCKETS`, 0 for no limit). |
| `XMLHttpRequest`, `EventSource`, `sendBeacon` | have | |
| `Worker` (dedicated) | have | No `window.wiiu` inside it. Shared and service workers are off. |
| `caches` (Cache API) | missing | Off. The engine has no store behind it yet, only WebCore's stand-in that rejects every call. |
| `biscottiCaches` | partial | An owned page can load `cache-shim.js` with `WEBKIT_CACHE_SHIM=1`. It gives bounded `open`, `match`, `put`, `delete` and `keys` over IndexedDB. No Service Workers, no full Cache API. |
| `BroadcastChannel`, Web Locks | unverified | On by WebCore's default. |
| `IndexedDB`, `localStorage` | have | On, kept on the SD card, SQLite on libwiiucompat's seeks past a file's end. See [storage](storage.md). |
| `MediaCapabilities`, `requestIdleCallback` | have | On, `WEBKIT_MEDIA_CAPABILITIES=0` and `WEBKIT_IDLE_CALLBACK=0` turn them off. `decodingInfo` answers from the `canPlayType` table, see [web](../web.md). `encodingInfo` says unsupported. |

Language: the 2.50 engine has the Set methods, the iterator helpers, `Array.fromAsync`, `Promise.try`,
`RegExp.escape`, `Float16Array` and `Math.sumPrecise` on by its own default. `Iterator.concat` is on
too (`JSC_useIteratorSequencing=0` takes it out). `Temporal` (`JSC_useTemporal=1`) and explicit
resource management builtins (`JSC_useExplicitResourceManagement=1`, `DisposableStack` without the
`using` syntax, which this JSC's parser doesn't have) are compiled in and off. Still missing:
`Iterator.prototype.chunks` and `windows`, import defer and `ShadowRealm`, which aren't standard yet,
and `SharedArrayBuffer`, which needs cross-origin isolation headers. The feature probe lists each as a
row.

## Cache subset for owned pages

`WEBKIT_CACHE_SHIM=1` lets a secure owned page load `webshared/cache-shim.js` and use
`biscottiCaches`. It stays separate from native `caches`, which is off.

A cache has `match`, `put`, `delete` and `keys`. The storage object has `open`, `match`, `delete` and
`keys`. Matching takes `ignoreSearch`, `ignoreMethod` and `ignoreVary`, ignores URL fragments and
compares the request headers a `Vary` names. `put` takes HTTP GET requests and readable responses. It
rejects opaque responses, status 206 and `Vary: *`. A body is at most 1 MiB, metadata at most 16 KiB.
One database holds 256 entries and 32 named caches in 8 MiB of logical size. A put that doesn't fit
rejects; nothing is evicted, so delete the old cache before filling its replacement. Two bodies can be
collected at once in a page.

A mutation resolves when its IndexedDB transaction completes, and a failed one rolls back. IndexedDB
keeps its SQLite files on the SD card without the `.new` save protocol, so an interrupted write isn't
recovered; the data has to be something the app can fetch again. The 8 MiB doesn't count SQLite
overhead or journals. Use one owned storage origin per app. A returned response keeps its body,
status, status text and headers, not its URL, type or redirect history. A handle to a deleted cache
rejects. There is no `add`, `addAll` or `matchAll`, and nothing intercepts navigation.

## Limits

- **Speed.** The one measurement I have, taken on the CLoop interpreter, put the
  console at 19 to 28 times slower than V8 without its JIT. Code that is fine on a desktop can be
  slow here, and a bundle's parse time counts.
- **Memory.** The JS heap is collected when it reaches the planned size: 256 MiB, then every 24
  percent of growth past 128 MiB. `WEBKIT_JS_RAM_MIB` changes it. A page shares the console's
  memory with the engine, and the app has the loader's 64 MiB code area to itself.
- **Sockets.** About 32 per process. A page's WebSockets, fetches and the player's connections all
  count. Four WebSockets open at once unless `WEBKIT_MAX_WEBSOCKETS` says otherwise. A socket's
  receive window starts at 8 KB.
- **No raw network.** No TCP, UDP or TLS sockets from script. `window.wiiu.discovery` covers a
  UDP broadcast probe on ports the app names, and nothing else.
- **No threads but workers.** `worker_threads` and native addons don't exist.
- **Byte order.** The console is big endian, and so are typed arrays by default. A library that
  views a typed array's buffer as another width reads bytes in the wrong order unless it checks.
  `WEBKIT_TYPED_ARRAY_LE=1` in env.txt makes typed array storage little-endian, for now with the
  interpreter's float reads on the slow path. The JIT tiers read and write every element kind
  byte-reversed, and Web Audio and DOMMatrix swap at their edges. The probe has a row for it.
- **Time and time zone.** From the console's clock and zone. JavaScript gets the zone's current
  offset as a fixed offset, so a date in the other half of the year shows the current offset, not
  that date's. `WEBKIT_IANA_TIME_ZONE=1` gives it a named zone instead, see
  [Named time zones](#named-time-zones).
- **`eval` and `new Function`.** Both work. A library that compiles code at run time (Ajv does) is
  slow in an interpreter.

## Not supported

DRM and EME, Service Workers and Shared Workers, the Cache API, WebGL, WebGPU, `OffscreenCanvas`,
WebAssembly on the console and HTTP/3 are not there, and a smooth 1080p60 isn't promised. Each is
explained in [compat](compat.md#not-supported).

## Named time zones

`WEBKIT_IANA_TIME_ZONE=1` in env.txt gives Date and Intl a named IANA zone, so each date gets the
offset its zone's daylight saving rules give it. It's off by default. `WEBKIT_TIME_ZONE` picks the
zone for the app, `America/Chicago` for example. Without it the engine takes the console account's
zone, but only when ICU's offsets for it now and half a year on are the ones the clock uses, and
only when `WEBKIT_UTC_OFFSET_MIN` isn't set. Otherwise it keeps the fixed offset. The `clock`
launch line says which zone JavaScript got and why.

The zone only changes how Date and Intl show an instant. `Date.now()` and the clock that checks
certificate dates stay on UTC either way, and a named zone stays put when a server's `Date:` moves
the clock. `Intl.DateTimeFormat` with an explicit `timeZone` uses that zone, one without uses the
selected one.

The rules are ICU 70's, tzdata 2021a3. The clock's own daylight saving table is tzdata 2026c, so
the two disagree for zones that changed in between. In 2026 that's Cairo (ICU has no daylight
saving), Nuuk, Scoresbysund and Ojinaga (other offsets), Kyiv and Ciudad Juarez (ICU doesn't know
the id), and the zones ICU still gives daylight saving that 2026c doesn't: Mexico City and most of
Mexico, Asuncion, Amman, Damascus, Tehran, Fiji, Vancouver, Edmonton and Yellowknife. An account
in one of those keeps the fixed offset, since its offsets disagree in at least one half of the
year. `WEBKIT_TIME_ZONE` set to one of them gets ICU 70's rules as they are. `make icu-zone-test`
lists the differences again.

## Bundling

Bundle for the browser platform with esbuild. I built 28 npm libraries this way and ran them under
the macOS JavaScriptCore shell, not on the console.

    esbuild app.js --bundle --platform=browser --target=es2020 --format=iife --minify \
        --alias:events=events   # after `npm install events`

1. Keep the default browser conditions and main fields, so each package picks its browser entry.
2. Alias exactly one Node built-in, `events`, to the npm `events` package. 26 of the 28 libraries
   built and ran without it. @xmpp/client and matrix-js-sdk needed it, and with it all 28 passed.
3. Add the npm `buffer` package, or any other Node built-in's package, only for a library whose
   bundle needs it. Injecting `Buffer` and `process` into every bundle cost about 29 KiB raw and 9
   KiB gzipped each time and fixed nothing in the survey.
4. Leave every other built-in (`fs`, `net`, `tls`, `dns`, `http`, `https`, `zlib`,
   `child_process`) as an empty module on purpose. A library that really calls one throws at the
   call, not at load.
5. Use the page's own `WebSocket`, not the `ws` package. Its browser entry is a stub that throws.
6. Pick the lighter library when two do one job: htmlparser2 over cheerio (68 KiB against 373),
   fflate or pako over jszip, dayjs or date-fns over moment, Ajv (121 KiB, uses `new Function`) or
   `zod/mini` over full zod (442 KiB).
7. A bundle that runs on a desktop browser isn't a promise here. The engine is an interpreter, and
   a library counts as listed only once the console run says so.

Globals some libraries want at load: `AbortSignal.any` (mqtt), `MessageChannel` (jszip),
`clearTimeout` as a window property (socket.io-client), `queueMicrotask`, `BigInt`, `TextEncoder`,
`TextDecoder`, `URL`, `URLSearchParams`, `crypto.getRandomValues`, `WebSocket` and
`XMLHttpRequest`. The feature probe has a row for each.

### Libraries tried

All ran under macOS JavaScriptCore, not on the console. Sizes are minified, raw.

| Library | Size | Note |
|---|---|---|
| big.js, dayjs, nanoid, uuid, jose (decode only), immer, semver, lodash-es, date-fns, msgpack, pako, fflate | 0.6 to 24 KiB | Small and fine. |
| ajv, marked, htmlparser2, fast-xml-parser, bson, papaparse, protobufjs, jszip, axios | 19 to 121 KiB | Fine. Ajv needs `new Function`. jszip needs `MessageChannel`. |
| mqtt, socket.io-client | 41 to 338 KiB | Load and construct. Real use goes over `WebSocket`. |
| @xmpp/client | 42 KiB | Needs the `events` alias. |
| zod | 442 KiB | Heavy for what it does. |
| cheerio | 373 KiB | Heavy. |
| matrix-js-sdk | 1.07 MiB | Loads with the `events` alias. Parse and run time is untried. |
| ws | 0.8 KiB | A stub that throws. Don't use it. |

Not tried: anything whose only entry is Node's (`jsonwebtoken`, `pg`, `mongodb`, `node-fetch`).

## Types

`window.wiiu` has TypeScript declarations in [window-wiiu.d.ts](window-wiiu.d.ts). They are
checked against the bridge's own tables in CI. Add the file to `include` in `tsconfig.json`.

## Console checks

Open `testpages/features/index.html` in an app with the engine, then read `log.txt`:

- `biscotti-features:` summary, with the WebKit and `window.wiiu` stamps
- `biscotti-features row:` for each row that isn't have, which settles every unverified row above
- the Wasm, `crypto.subtle`, `Temporal`, byte stream and `BroadcastChannel` rows in particular
