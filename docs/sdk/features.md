# Feature probe

`biscottiweb/testpages/features/index.html` is one page that checks the built-ins and web APIs a web app
might use, and prints what the engine has. It's a single file with no network use and plain ES2017
syntax, so it loads on the oldest path. Its rows come from the polyfill and Node assessments: ES2022
to ES2026 built-ins, syntax, ResizeObserver, IntersectionObserver, AbortSignal, structuredClone,
URLPattern, streams, WebCrypto, BroadcastChannel, Web Locks, MediaCapabilities, requestIdleCallback,
fetch, WebSocket, text encoding, Intl, CSS feature queries, typed array byte order and `window.wiiu`.

## Rows

Every row has one of four states:

| state | meaning |
|---|---|
| have | The name is there and the one safe call gave the right answer. |
| partial | The name is there and the call gave a note instead: a different value, a missing piece. |
| missing | The name isn't there, or the syntax didn't parse. |
| broken | The name is there and the call threw, gave a wrong answer or didn't finish in 3 s. |

Rows with no safe call are `typeof` only. A row for a syntax feature builds a function from a string,
so a `SyntaxError` is missing. The byte order row is a have with a note, `big endian` on the console
and `little endian` on the Mac. A library that assumes little endian can fail on it. `Uint16 byte order`
and `Float64 byte order` read the same thing the two ways libraries test it, and say little-endian on the
console with `WEBKIT_TYPED_ARRAY_LE=1`. The Float64 row is broken when it disagrees with the Uint16 one,
which is a flip that covers the integer kinds but not the floats. The `WebAssembly` row only reports its
`typeof`. `WebAssembly add` instantiates a hand-assembled module and calls it, and `WebAssembly memory
byte order` stores an i32 in Wasm memory and reads it back through an `Int32Array`, which only agrees
when typed arrays are little-endian.

The `window.wiiu` rows read `version` and `capabilities`, then check that `window.wiiu.has(name)`
agrees with `capabilities` for every name in it, and that an unknown name and an empty name give
`false`. A disagreement is partial with the first names that differ. Without `window.wiiu` (a Mac
browser, or `WEBKIT_BRIDGE_CAPABILITIES=0` leaves the members out) those rows are missing.

## Output

- The table, grouped, with each state colored.
- A summary line and the JSON in the page, and `window.biscottiFeatures` for script.
- The same through the page's console, so `log.txt` carries it:
  - `biscotti-features: probe 1, WebKit <n>, window.wiiu <version>, <order> endian: <total> rows,
    ...`
  - `biscotti-features row: <state> <group> <name> (<note>)` for each row that isn't have
  - `biscotti-features json: {...}` with `rows` as `[group, name, state, note]`

The stamp is the page's own probe number, the `AppleWebKit` version from the user agent, and
`window.wiiu.version`. A run after an engine pin bump has a new WebKit stamp, so two logs compare.
The probe number goes up when a row's meaning changes.

`BroadcastChannel` and the other origin-bound rows differ between a `file:` page and a served one. The
console opens the page from `file:`, so a `broken` there says what that page sees.

## Where it is

The page sits in `biscottiweb/testpages/features/` next to the media and input test pages. The build
copies the folder to `testpages/features/` in the app's content, and the media test index links it
("Which web features the engine has"), which the About page's test pages link opens. Open it by
that address from any page, too.

A web app that wants it as a diagnostics page copies `index.html` into its own folder and links to it.
The webapp template ships a copy as `data/web/features.html` and shows its summary on the start page
(see [your first Biscotti app](first-app.md)). CI checks that the copy matches this one.

## Test

`make -C biscottiweb features-page-test` runs `test/features-page-test.mjs` in a headless WebKit. It needs
Node 22 and playwright-core with its WebKit build, with `PLAYWRIGHT_DIR` pointing at the folder that
holds `node_modules/playwright-core`. It checks that the page runs to the end, the JSON parses and
matches the table and the console line, every row has a state, a removed API shows as missing, a call
that throws or answers wrong shows as broken, a fake `window.wiiu` is read and a `has()` that lies is
caught, and the file keeps to ES2017 syntax (acorn, when it's installed beside playwright-core, and a
text scan always). Which rows are have in the Mac's WebKit isn't asserted.

## Console checks

Open `testpages/features/index.html` in Biscotti Web or in an app with the engine, then read
`log.txt`:

- the `biscotti-features:` summary line and its WebKit and `window.wiiu` stamps
- the `biscotti-features row:` lines, which are the engine's gaps
- the `biscotti-features json:` line, kept for the compat table
- Temporal, BroadcastChannel, Web Locks, WebCrypto, byte streams and MediaCapabilities, which the
  assessments say may be present and broken
- the byte order rows, which say `big endian` by default and little-endian with `WEBKIT_TYPED_ARRAY_LE=1`

## Network check

The probe stays off the network, so WebSocket and fetch get a page of their own:
`browsertest/netcheck/index.html`, served by `node browsertest/netcheck/server.mjs [port]` (8790 by
default) on the Mac. Open the address it prints in Biscotti Web. It checks WebSocket text, binary,
blob, a 200 KB message, a close from the server and six sockets at once, then a streamed fetch body,
`TextDecoderStream`, `AbortSignal.timeout`, `AbortController`, a 1 MiB POST and `EventSource`. Each
row goes to `log.txt` as `netcheck row: <pass|fail|note> <name> (<note>)`, then `netcheck: <n> rows,
<p> pass, <f> fail, <k> note`. `make netcheck-test` runs it in a headless WebKit with
`PLAYWRIGHT_DIR` set.

WebKit's fetch rejects with `AbortError` when `AbortSignal.timeout` fires, with the `TimeoutError`
as `signal.reason`, and Safari 26.6 does the same. That row is a note, not a fail.
