# Compatibility table

This page has no measured rows yet. I haven't run the feature probe or a site on the console, so
every row below the heading is empty on purpose. A row goes in after a console run shows the
symptom, and not from reading code.

The table says, for each site or API that fails in the engine, what the symptom is and which route
fixes it. It is versioned with the engine pin, so a pin bump can close rows.

## Fix routes

| route | what it is | where it stands |
|---|---|---|
| flag | A WebCore setting the engine leaves off, turned on by an `env.txt` switch. The cheapest route, since the code is already linked. | `WEBKIT_WEB_PARITY` is the one that exists, see [env-switches](env-switches.md). Other flags wait on a measured failure. |
| polyfill | Script the app ships with its page, or the engine injects before the page's own. The app's own script: see the bundling steps in [js-runtime](js-runtime.md). | The engine's injected set is `WEBKIT_COMPAT_SHIMS`, off unless set: stand-ins that answer no for Notification, geolocation, speech and media devices, see [env-switches](env-switches.md). |
| `sites.json` | Per-host CSS and script the engine applies. | Not in the tree. |
| unfixable | Needs a feature the engine can't carry: raw sockets, a codec, memory past the console's. WebAssembly reads "not built for the console yet": a host build of the engine has an interpreter, the console build doesn't exist. | |

## Not supported

None of these is a defect to fix with a flag or a shim. A page that needs one has to do without it.

- DRM and EME. The engine is built without encrypted media, so `requestMediaKeySystemAccess` isn't
  there and a protected stream can't play.
- Service Worker and Shared Worker. Dedicated workers work, the other two are off.
- The Cache API. `caches` is turned off.
- WebGL and WebGPU. Both are compiled out, so `getContext('webgl')` gives `null` and `navigator.gpu`
  is missing. `OffscreenCanvas` is compiled out too. 2D canvas works.
- WebAssembly on the console. The console build doesn't exist, so a library that ships only a Wasm
  build needs a JS build instead.
- HTTP/3. Requests go over HTTP/1.1 or HTTP/2 with the console's TLS; curl is built without a QUIC
  library.
- AVIF, JPEG XL and LCMS color management are compiled out. A `<picture>` with a JPEG
  or PNG fallback works.
- A smooth 1080p60 promise. `StreamPlayer` only offers variants of 70 million pixels a second or
  less, and 1080p60 is 124 million. Smooth playback is for 720p60 and below, see [media](../media.md).

## Where rows come from

- The [feature probe](features.md): its `biscotti-features row:` lines name each API that is
  missing, partial or broken, with the engine's WebKit stamp.
- A site that fails to load or play. The app's `log.txt` names the host, and the console's error
  text and the page's own errors give the symptom.

A row that came from the probe has the probe number and the row name in the symptom column. A row
from a site has the page address cut to its host, with no path and no query.

## Table

| site or API | symptom | fix route | status | date |
|---|---|---|---|---|

## Adding a row

1. Reproduce it on the console and keep the `log.txt` lines.
2. Check the feature probe's rows for a named API behind it.
3. Pick the cheapest route that can work. Try a flag, then a polyfill, then `sites.json`.
4. Write the row: one line, the symptom in the page's terms, and the date of the run.
5. When the engine pin moves, run the probe again and close the rows the new pin fixes.
