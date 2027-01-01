# Environment switches

Every app reads `sd:/wiiu/<app>/env.txt` at startup, before the engine starts, and puts each line
in the process environment with `setenv`, replacing a value that is already set. The code reads the
switches below with `getenv`. A switch that isn't in the file is unset.

A switch the apps' engine threads read through `Present::flag` (`present/EngineSupport.h`) takes
`off`, `0`, `false` or `no` for off and `on`, `1`, `true` or `yes` for on, in any case. A value
that is none of those, and an unset switch, keep the switch's default. That covers the LITEFINU_,
REDDITU_ and TWITCH_ on/off switches, REDDIT_ACCOUNT and CONNECT_FAKE_PHONE.

The line format, as the parsers accept it:

- One `NAME=VALUE` per line, split at the first `=`, so a value can hold more `=` signs.
- A blank line, a line that starts with `#`, and a line with no `=` are skipped.
- A line ends at `\n`. Trailing spaces and `\r` come off it, so `\r\n` files read the same. The
  last line needs no newline, and an empty value is allowed.
- The parser in `webkit/browsertest/envfile.cpp` (browsertest, jsctest, atomictest) also skips a
  line with nothing before the `=`. playertest, vodtest and entropytest-v2 do the same.
- webtest, Biscotti Web and TwitchU also cut a value at a `#` that follows a space or tab, so
  `WEBKIT_HTTP2=0 # off` sets `0`. Biscotti Web trims blanks from both ends of the line.
- clocktest and clockdst cut only `\r` and `\n`, and skip a line with no `=` or one that starts
  with `#`.
- audiotest cuts `\r` and `\n`, skips a line with no `=`, and doesn't skip `#` lines. Its keys are
  the ones in the audiotest table, and it ignores any other.
- webtest also reads `sd:/wiiu/webtest/jsc.txt`, where each line becomes `JSC_<name>`.
- jsctest's own switches read the file again and count as on only when the value is exactly `1`.
  atomictest and entropytest-v2 read their own keys from the parsed lines.

Most switches are read with `getenv` and one of four rules, named in the Default column:

- on unless 0: on when unset or set to anything but `0`. Some also accept `off` as off. Those say so.
- on when 1: off when unset, on when the value is `1`.
- on when positive: off when unset, on when `atoi` of the value is above 0.
- any value: on when set at all, even to `0` or an empty string.

"Engine, all apps" means the engine and JavaScriptCore code in `webkit/port` and `webkit/deps`,
which every app that links the engine reads. "Player" means the code in `webkit/media`, linked
into playertest, vodtest, webtest, Biscotti Web and Twitch.

## Threads and clock

| Name | Read by | Default | What it does | Read in |
|---|---|---|---|---|
| `THREAD_CORE_<row>` | engine, all apps | the table's core for the row | Sets a thread row's core: `0`, `1`, `2`, `any` or `inherit`. A row that is fixed ignores it. Rows: `NETWORK`, `WEBKIT`, `SD_WRITER`, `SOCKET_MEMORY`, `PAINT_1`, `PAINT_2`, `STREAM`, `PROBE`, `VOD_FILE`, `DECODE`, `AUDIO`, `WEB_AUDIO`, `TRACE`, `THREAD_WATCH`, `CONNECT_AP`, `CONNECT_CATALOG`. `MAIN`, `ENGINE`, `WEBKIT_SCRIPT`, `WATCHDOG` and `GAMEPAD_LOG` are fixed. | `webkit/deps/compat/threads.c` |
| `THREAD_PRIORITY_<row>` | engine, all apps | the table's priority for the row | Sets a thread row's priority, `0` (first) to `31`. A value outside that range or a fixed row is ignored. | `webkit/deps/compat/threads.c` |
| `THREAD_PLACEMENT` | engine, all apps | unset, the table applies | `0` puts every row that isn't fixed back where it was before the table. | `webkit/deps/compat/threads.c` |
| `PLAYER_AUDIO_CORE` | engine, all apps | unset | Older name for the core of the `AUDIO` and `WEB_AUDIO` rows. `THREAD_CORE_<row>` wins when both are set. | `webkit/deps/compat/threads.c` |
| `PLAYER_STREAM_PRIORITY` | engine, all apps | unset | Older name for the priority of the `STREAM` row. `THREAD_PRIORITY_STREAM` wins when both are set. | `webkit/deps/compat/threads.c` |
| `WEBKIT_UTC_OFFSET_MIN` | engine, all apps | unset, the offset comes from the console's account time zone | Minutes from UTC, for example `-300`. A value that isn't a whole number within 14 hours is logged and ignored. | `webkit/deps/compat/clock.c` |
| `WEBKIT_IANA_TIME_ZONE` | engine, all apps | `0`, JavaScript gets the clock's offset as a fixed zone | `1`, `true`, `on` or `yes` (any case) gives Date and Intl a named IANA zone with its daylight saving rules: WEBKIT_TIME_ZONE when it's set, else the console account's zone when ICU's offsets for it now and half a year on are the clock's. Anything else keeps the fixed offset. The `clock` launch line ends with how the zone was picked, and a refused console zone gets its own `clock: console zone` line. | `webkit/port/Source/WebKitLegacy/wiiu/Biscotti.cpp`, `startClock` |
| `WEBKIT_TIME_ZONE` | engine, all apps | unset | An ICU system zone id such as `America/Chicago`, read only with WEBKIT_IANA_TIME_ZONE on. Aliases such as `US/Central` become the canonical id. An unknown id or a custom `GMT-05:00` keeps the fixed offset. It changes the zone Date and Intl show local times in, not the UTC clock. | `webkit/port/Source/WebKitLegacy/wiiu/Biscotti.cpp`, `startClock` |
| `WIIU_SD_WRITER` | engine, all apps | unset, the SD card writer thread runs | `0` runs every write job on the thread that asks. | `webkit/deps/compat/sdwrite.c` |
| `WIIU_DEFER_SYNCS` | engine, all apps | on unless 0 (`0` or `off` turns it off) | Sends the engine thread's fsyncs to the SD card writer. Off keeps them on the engine thread. | `webkit/port/Source/WebKitLegacy/wiiu/Biscotti.cpp` |

## App lifecycle

| Name | Read by | Default | What it does | Read in |
|---|---|---|---|---|
| `BISCOTTI_APP_FLUSH_MS` | apps on `Biscotti::App` (webtest, Biscotti Web, TwitchU, Litefin, Reddit, the Test Client) | 0, a nudge with no wait | n waits up to n ms (at most 500) at the HOME menu's release for the SD card writer's pass, and logs how far it got when the time runs out. For measuring. Read at each release. | `webkit/present/BiscottiApp.h` `writerAtRelease` |
| `BISCOTTI_APP_SAVE_MS` | apps on `Biscotti::App` (webtest, Biscotti Web, TwitchU, Litefin, Reddit, the Test Client) and Connect | 250 | How long the HOME menu's release waits for the engine thread's save of the cookie jar and web storage, at most 1000. `0` turns the save off, and a value that isn't a number keeps the default. Read at each release. | `webkit/present/BiscottiApp.h` `storageAtRelease` |
| `BISCOTTI_APP_LOOP` | apps on `Biscotti::App` (webtest, Biscotti Web, TwitchU, Litefin, Reddit, the Test Client) | unset, the shared loop | `legacy` leaves the SD card writer alone at the HOME menu's release, no nudge and no flush, and keeps the rest of the loop. Read at each release. | `webkit/present/BiscottiApp.h` `writerAtRelease` |
| `BISCOTTI_APP_FORCE_START_FAIL` | RedditU, TwitchU, Litefin, Biscotti Web, Connect | unset, the start runs as it does | `1` makes the engine's start count as failed even when it worked: both screens show "Couldn't start the engine." with this switch as the reason for about 10 s, then the app goes to the Wii U Menu. For trying that screen on the console. | `webkit/present/BiscottiApp.h` `checkStart` |
| `BISCOTTI_IDLE_SKIP` | Connect, LitefinU, RedditU and TwitchU (their engine threads, `present/LoopPacing.h`) | 0 | `1` lets a pass with no GamePad event, no wanted frame from the page (`View::wantsFrame`), no focused text field, no finger or glide moving the page and no timer due within the loop's floor skip the paint and sleep up to 100 ms, in 8 ms slices that a GamePad event cuts short. It waits for 3 such passes in a row first. The engine can't yet say when its next timer is due, so an idle sleep can serve a page timer up to 100 ms late. The log has `loop: idle: ...` and `loop: awake after N idle passes, <input, page, app or timer>` at each flip, at most one every 2 s. Off until a console run shows a still paused page with the same picture. Read at the start of the loop. | `wiiu/SpotifyConnectU/src/EngineThread.cpp` `Session::loop` and the same in `wiiu/LitefinU`, `wiiu/RedditU` and `wiiu/TwitchU` |
| `BISCOTTI_DISCOVERY_STARTS` | apps that give a View discovery ports (`View::setDiscovery`) | unset, a bucket of 6 starts with one back every 20 s | `fixed` is 16 starts per page load and none back until the next load. Read when the View is made. | `webkit/port/Source/WebKitLegacy/wiiu/DiscoveryBinding.cpp` `startLimits` |
| `BISCOTTI_TRUST_DIR` | apps on `Biscotti::initialize` | unset, reads `<data folder>/trust/*.pem` | `0` leaves the folder unread. Read at launch. | `webkit/port/Source/WebKitLegacy/wiiu/Biscotti.cpp` `initialize` |
| `WEBKIT_ACCOUNT_PROFILES` | apps on `Biscotti::initialize` | on | Each Wii U account gets its own cookies, web storage, IndexedDB and caches in `<data folder>/accounts/<persistent id>`. The first account to start takes the shared profile over, and the others start empty. `0` keeps one shared profile in the data folder. Read at launch. | `webkit/port/Source/WebKitLegacy/wiiu/Biscotti.cpp` `profileFolder` |
| `STORAGE_BUDGET_MB` | engine, all apps | 64 | Combined launch budget in MiB for the current profile's IndexedDB, ApplicationCache and retained CacheStorage. Runtime limits split it equally between IndexedDB estimates shared by all profile origins (also capped per origin) and AppCache's global and default origin quotas; native CacheStorage is compiled out. Whole decimal numbers from 0 to 2047; 0 disables eviction and runtime quotas, but still purges trash. Invalid values warn and keep 64. Oldest modified origin groups go whole before stores open. localStorage keeps its separate 64 MiB per-origin quota. See [storage](storage.md). | `webkit/port/Source/WebKitLegacy/wiiu/WebProcess.cpp` `initialize` |
| `PRESENT_TV_1080P` | every app on `present/Screen` | unset, off | `1` or `on` gives a 1080p set a 1920x1080 TV buffer under the same 1280x720 picture: the page, layers, cursor and keyboard are drawn up 1.5 times and video in the page's box is drawn at up to 1920x1080. 720p, 1080i and 480p sets keep their buffer, and so does a set whose 1920x1080 buffer doesn't fit in MEM1. The start logs `Present::Screen: PRESENT_TV_1080P=1, TV scan mode 7, a 1920x1080 buffer for the 1280x720 picture`. | `webkit/present/Screen.cpp` `Screen::start` |
| `PRESENT_PARK` | apps that read the Wii Remote or the GamePad (every app on `Biscotti::App`) | 1 | `0` or `off` leaves the Wii Remote's three threads and the GamePad reader polling while the HOME menu has the foreground, which wake about 330 times a second to do nothing. On, they wait until the app is back. Either way the acquire logs `present: Wii Remote threads, HOME had the foreground N ms, M passes made in it, parking on` (and a `GamePad reader` line); M is 0 or close to it with parking on. | `webkit/present/ParkGate.h` |

## Network and loading

| Name | Read by | Default | What it does | Read in |
|---|---|---|---|---|
| `WEBKIT_COOKIE_JAR_SEAL` | engine, apps that opt in (RedditU) | unset, so plain; RedditU sets `1` | `1` seals the profile's `cookie.jar.db` with AES-256-GCM under a key from the console's serial, and a plain jar is sealed at the next save. Anything else saves it plain; a sealed jar still opens. | `webkit/webkitty.patch` |
| `WEBKIT_COOKIE_JAR_UNUSED_DAYS` | engine, sealed jars | `30` | A sealed jar last saved more than this many days ago opens empty, which signs out of every site. `0` never times out. A non-number keeps 30. | `webkit/webkitty.patch` |
| `WEBKIT_COOKIE_NO_STORE_HOSTS` | engine, all apps | `reddit.com` | Hosts, split on commas or spaces, whose responses stay out of the disk cache when their request carried cookies; each covers its subdomains. `off` or `0` for none. | `webkit/webkitty.patch` |
| `WEBKIT_CURL_VERBOSE` | engine, all apps | any value | Sends curl's account of each request to the system log. | `webkit/webkitty.patch` |
| `WEBKIT_CURL_IDLE` | engine, all apps | 1 | `0` or `off` keeps the curl thread polling every 10 ms while no transfer runs and nothing is queued, which is 100 wakes a second for nothing. On, it sleeps until a request, a resume or a cancel is queued, which starts that work at once, and it still polls every 10 ms while a transfer runs. The thread's first line says which, and every 10 s or so it logs `curl: N idle waits, M ms asleep in S s, K woke for work, P polls while busy`. | `webkit/webkitty.patch`, `CurlRequestScheduler::workerThread` |
| `WEBKIT_CURL_MAXCONNECTS` | engine, all apps | 4 | Idle connections curl keeps. | `webkit/webkitty.patch` |
| `WEBKIT_CURL_MAX_HOST_CONNECTIONS` | engine, all apps | 10 | Curl connections to one host. | `webkit/webkitty.patch` |
| `WEBKIT_CURL_MAX_TOTAL_CONNECTIONS` | engine, all apps | 10, never past 20 | Curl connections across all hosts. Past 20, or 0 and below, gives 20. | WebKit's `CurlContext.cpp` |
| `WEBKIT_HTTP2` | engine, all apps | on unless 0 (`0` or `off` turns it off) | Offers HTTP/2 in ALPN. Off asks every request for HTTP/1.1. | `webkit/webkitty.patch` |
| `WEBKIT_TLS_HELLO` | engine, all apps | on unless 0 (`0` or `off` turns it off) | Shapes the TLS client hello like Safari's. | `webkit/webkitty.patch` |
| `WEBKIT_TLS_AIA` | engine, all apps | on unless 0 (`0` or `off` turns it off) | Fetches a server's missing intermediate certificate. | `webkit/port/Source/WebCore/platform/wiiu/TlsAiaWiiU.cpp` |
| `WEBKIT_HSTS` | engine, all apps | on unless 0 (`0` or `off` turns it off) | Keeps curl's HSTS cache in a file. | `webkit/port/Source/WebCore/platform/wiiu/HstsStoreWiiU.cpp` |
| `WEBKIT_MIXED_UPGRADE` | engine, all apps | on unless 0 (`0` or `off` turns it off) | Upgrades an http image, audio or video on an https page. Off blocks it. Scripts, stylesheets and frames stay blocked either way. | `webkit/port/Source/WebKitLegacy/wiiu/WebPage.cpp` |
| `WEBKIT_MAX_REQUESTS_PER_HOST` | engine, all apps | 8 | Loads running to one host. A value of 0 or a non-number keeps 8. | `webkit/webkitty.patch` |
| `WEBKIT_MAX_REQUESTS_TOTAL` | engine, all apps | 8 | Loads running across all HTTP hosts. `0` leaves WebKit's own per-host serving. A non-number keeps 8. | `webkit/webkitty.patch` |
| `WEBKIT_MAX_WEBSOCKETS` | engine, all apps | 4 | WebSockets open at once. `0` for no limit. | `webkit/webkitty.patch` |
| `WEBKIT_LOAD_TIMING` | engine, all apps | any value | Logs a `loads:` line every 10 s and a `load:` line for each load that goes to the network. | `webkit/webkitty.patch` |
| `WEBKIT_RECEIVE_BUFFER` | engine, all apps | 65536 | Receive buffer in bytes that a page's sockets ask for. | `webkit/port/Source/WebCore/platform/wiiu/SocketSetupWiiU.h` |
| `WEBKIT_DISK_CACHE_ENTRIES` | engine, all apps | 150 | Most entries in the disk cache, 16 to 65,536. Anything else gives 150. | `webkit/webkitty.patch` |
| `WEBKIT_DISK_CACHE_MB` | engine, all apps | the byte limit the app asks for | Byte limit in MiB, up to 1,024, in place of the app's. `0` turns the disk cache off. A non-number or a value out of range keeps the app's limit. | `webkit/webkitty.patch` |
| `WEBKIT_DISK_CACHE_BUCKETS` | engine, all apps | 16 | Folders new entries spread over: `1`, `16` or `256`. Any other value gives 16. | `webkit/webkitty.patch` |
| `WEBKIT_DISK_CACHE_FRESH` | engine, all apps | on unless 0 (`0` or `off` turns it off) | Treats an answer as fresh for its lifetime without revalidating. Off revalidates every use. | `webkit/webkitty.patch` |
| `WEBKIT_DISK_CACHE_READER` | engine, all apps | on unless 0 (`0` or `off` turns it off) | Reads fresh cache bodies off the engine thread. Off reads them on it. | `webkit/webkitty.patch` |
| `WEBKIT_COOKIES_IN_MEMORY` | engine, all apps | on unless 0 | Keeps the cookie jar in memory and saves it to a file through the SD card writer. `0` keeps SQLite on the file. | `webkit/webkitty.patch` |
| `WEBKIT_STORAGE_IN_MEMORY` | engine, all apps | on unless 0 (`0` or `off` turns it off) | Keeps web storage in memory and commits it through the SD card writer. Off keeps SQLite on the file. | `webkit/webkitty.patch` |
| `LOG_LEVEL` | every app that starts `Biscotti::Log` | `warning` in TwitchU and ConnectU; `debug` elsewhere | `error`, `warning`, `info` or `debug`: keeps that level and the more important ones in the system log and `log.txt`, overriding the app's default. See [logging](logging.md). | `webkit/deps/compat/diag.c` |
| `LOG_MAX_KB` | every app that starts `Biscotti::Log` | `1024` in TwitchU and ConnectU; `0` elsewhere | Per-run `log.txt` budget in KiB, including one cap notice; `0` means unlimited. Whole decimal 0 to 4194303. Crash and abort traces append past it. See [logging](logging.md). | `webkit/deps/compat/diag.c` |
| `CONSOLE_LOG` | engine, apps that start `Biscotti::Log` | `1` | What the page's console does when the app sets no `consoleMessage`: `0` nothing, `1` system log, and warnings and errors in `log.txt`, `2` everything in both. | `webkit/deps/compat/diag.c` |
| `LOG_SD_SPACE` | every app that starts `Biscotti::Log` | off | `1` adds `sd: N MiB free` to `log.txt` from the SD card writer, 60 s after the log starts. FSA's count takes 10 to 17 seconds on a big card and holds up every other SD call, so it stays off at start. See [logging](logging.md). | `webkit/deps/compat/diag.c` |
| `KEYBOARD_TRACE` | apps on `present/Screen` | on at debug, off otherwise | Lines around swkbd calls, lengths and settings only. Explicit `0` turns them off; any other explicit value turns them on. | `webkit/present/Screen.cpp`, `keyboardTraceOn` |
| `WEBKIT_MEMORY_LOG_S` | engine, all apps | `10` at debug, `0` otherwise | Seconds between memory reports; explicit `0` turns them off. | `webkit/port/Source/WTF/wtf/wiiu/MemoryWatchdog.h` |
| `WEBKIT_MEMORY_BREAKDOWN` | engine, all apps | event reports at debug, off otherwise | Startup and memory event reports by owner. Explicit `0` turns them off; `1` adds reports every WEBKIT_MEMORY_LOG_S seconds when that interval is nonzero. | `webkit/port/Source/WTF/wtf/wiiu/MemoryWatchdog.h` |
| `WEBKIT_GC_LOG_MS` | engine, all apps | `20` at debug, off otherwise | Logs collections at least this long in ms. `WEBKIT_GC_LOG_MS=0` logs every collection; `99999999` suppresses ordinary collections. | `webkit/port/Source/WTF/wtf/wiiu/MemoryWatchdog.h` |
| `WEBKIT_BROWSING_LOG` | engine, all apps | unset, off | Anything but `0` sends failed loads and the script time limit to the system log, each address without its user name, password, query or fragment. | `webkit/port/Source/WebKitLegacy/wiiu/BiscottiBrowsing.cpp` |
| `HOST_MAP` | webtest | empty | `name=address` pairs split by spaces or commas that send names elsewhere. | `webkit/webtest/main.cpp` |
| `PLAYER_SOCKET_MEMORY` | player, apps that call the socket setup | unset, off | Bytes of the app's memory handed to the socket library for the player's sockets, 128 KB to 3 MB. Pages never use it. | `webkit/port/Source/WebCore/platform/wiiu/SocketSetupWiiU.h` |
| `PLAYER_SOCKET_POOL_FLAGS` | player, apps that call the socket setup | unset, no flags | `big` splits the handed-over memory half big buffers, half small. Only used with `PLAYER_SOCKET_MEMORY`. | `webkit/port/Source/WebCore/platform/wiiu/SocketSetupWiiU.h` |
| `NET_TUNE` | apps on `BiscottiNet.h` | on unless 0 | `0` leaves every socket `tuneSocket()` and `get()` set up on the system's 8 KB receive buffer. | `webkit/media/BiscottiNet.cpp` |
| `NET_POOL` | apps on `BiscottiNet.h`, fetchers that set `Options::pool` | on unless 0 | `0` stops the fetchers sharing TLS sessions, so every new connection makes a full handshake. | `webkit/media/CurlFetcher.cpp` |
| `NET_PROXY` | every `Media::CurlFetcher` | on unless 0 | `0` stops requests with no proxy of their own from going through the console's proxy. | `webkit/media/CurlFetcher.cpp` |
| `NET_REDIRECT_HEADERS` | every `Media::CurlFetcher` | on unless 0 | `0` sends the request's own headers on every redirect hop again, instead of dropping all but the plain ones when a redirect leaves the origin. | `webkit/media/CurlFetcher.cpp` |
| `TLSEDGES_PROXY` | tlsedges (Mac test client) | unset, no proxy | Proxy URL the client's own requests go through, to run it against a real host. | `webkit/tlsedges/client.cpp` |

## Painting and display

| Name | Read by | Default | What it does | Read in |
|---|---|---|---|---|
| `WEBKIT_PAINT_THREADS` | engine, all apps | auto | `0` paints on the engine thread alone. `1` or `2` use that many workers on passes of 16k pixels and up. Any other value is auto. | `webkit/port/Source/WebCore/platform/graphics/wiiu/PaintWorkersWiiU.cpp` |
| `WEBKIT_PAINT_BREAKER` | engine, all apps | on unless 0 | `0` turns the paint workers' breaker off. | `webkit/port/Source/WebCore/platform/graphics/wiiu/PaintWorkersWiiU.cpp` |
| `WEBKIT_PAINT_SCALED` | engine, all apps | on unless 0 | `0` keeps scaled pieces on the engine thread. | `webkit/port/Source/WebCore/platform/graphics/wiiu/PaintWorkersWiiU.cpp` |
| `WEBKIT_PAINT_VERIFY` | engine, all apps | on when 1 | Replays each piece on the engine thread into a buffer and logs `paint verify:` when the two differ. | `webkit/port/Source/WebCore/platform/graphics/wiiu/PaintWorkersWiiU.cpp` |
| `WEBKIT_PAINT_IN_PLACE` | engine, all apps | on unless 0 | `0` has Cairo paint each tile into a buffer of its own, then copy it into the texture. | `webkit/webkitty.patch` |
| `WEBKIT_SCROLL_BLIT` | engine, all apps | off unless 1 | `1` has a painted page's scroll move the pixels already in view and paint only the band it uncovered, plus what WebCore invalidates (fixed elements). Off paints the whole view on every scroll step. Set to any value, it logs `web: painted page` every 10 s, so `0` gives the same counts without the move. Composited pages ignore it. | `webkit/port/Source/WebKitLegacy/wiiu/WebPage.cpp` |
| `WEBKIT_PAINT_VISIBLE_FIRST` | engine, all apps | on unless 0 | `0` paints every near tile in the same composite as the visible ones. | `webkit/webkitty.patch` |
| `WEBKIT_PAINT_SPLIT` | engine, all apps | off | `1` times each tile's paint in parts. `record` records each tile and then replays it. Any other value is off. | `webkit/webkitty.patch` |
| `WEBKIT_REPAINT_TRACE` | engine, all apps | any value | Logs what marks layers bigger than a tile dirty. | `webkit/webkitty.patch` |
| `WEBKIT_IMAGE_DECODE_THREAD` | engine, all apps | on unless 0 | `0` decodes images on the engine thread. | `webkit/port/Source/WebCore/platform/graphics/wiiu/ImageDecodeThreadWiiU.cpp` |
| `WEBKIT_IMAGE_TRACE` | engine, all apps | capped at debug, off otherwise | Capped gives counts and at most 8 event lines per 10 s. Explicit `0` turns image logging off; `1` logs every event with no cap. Any other explicit value is capped. | `webkit/port/Source/WebCore/platform/graphics/wiiu/ImageTraceWiiU.cpp`, `state` |
| `WEBKIT_EMOJI_BLANK` | engine, all apps; Biscotti Web sets `0` | on unless 0 | An emoji no font has a glyph for (pictographs, emoji-presentation characters, flags, skin tone modifiers, the keycap mark) draws nothing and takes no width, in place of the missing-glyph box. A character a font has still draws. `0` brings the box back. Biscotti Web sets `0` when env.txt doesn't name it. | `webkit/port/Source/WebCore/platform/graphics/wiiu/EmojiBlankWiiU.h` |
| `WEBKIT_SCRIPT_TIMING` | engine, all apps | any value | Logs a line for each script the page evaluates when it finishes. | `webkit/port/Source/WTF/wtf/wiiu/ScriptTimingWiiU.cpp` |
| `VPAD_TIGHT` | apps with a GamePad | on when 1 | Hands VPAD to a thread of its own that keeps each of the last 16 samples' own buttons. | `webkit/present/GamePadInput.cpp` |
| `VIDEO_DOWNSCALE` | player, moonlight decoder path | on unless 0 | `0` draws the picture with one tap at every scale. | `webkit/media/moonlight/present.c` |
| `TEXT_MEASURE_CACHE` | Biscotti Web, TwitchU, screensaver | on unless 0 | `0` measures every string again instead of remembering its width. Logs `text measure: memo on` or `off` the first time a thread measures. | `webkit/present/TextMeasure.h` |

## Web platform

| Name | Read by | Default | What it does | Read in |
|---|---|---|---|---|
| `WEBKIT_CACHE_SHIM` | engine, all apps | 0 | `1` lets an owned secure page load `cache-shim.js` and use `biscottiCaches`. Native `caches` stays off. | `webkit/port/Source/WebKitLegacy/wiiu/WebPage.cpp`, `compatAdded` |
| `WEBKIT_WEB_PARITY` | engine, all apps | on unless 0 (`0` or `off` turns it off) | Turns on the Safari features WebCore leaves off: Permissions, Storage, CompressionStream, lazy images, userActivation. | `webkit/port/Source/WebKitLegacy/wiiu/WebPage.cpp` |
| `WEBKIT_OFFSCREEN_CANVAS` | engine, all apps | on unless 0 (`0` or `off` turns it off) | Turns OffscreenCanvas on. Only read in a build with OffscreenCanvas enabled. | `webkit/port/Source/WebKitLegacy/wiiu/WebPage.cpp` |
| `WEBKIT_MEDIA_CAPABILITIES` | engine, all apps | on unless 0 (`0` or `off` turns it off) | `0` leaves `navigator.mediaCapabilities` out of every page. On, `decodingInfo()` answers from the same table as `canPlayType`. | `webkit/port/Source/WebKitLegacy/wiiu/WebPage.cpp` |
| `WEBKIT_IDLE_CALLBACK` | engine, all apps | on unless 0 (`0` or `off` turns it off) | `0` leaves `requestIdleCallback` out of every page. | `webkit/port/Source/WebKitLegacy/wiiu/WebPage.cpp` |
| `WEBKIT_COMPAT_SHIMS` | engine, all apps | none | Stand-ins for APIs the engine is built without, for pages that call them without checking. `1` or `all` for every one, or a comma list of `notification`, `geolocation`, `speech` and `mediadevices`. Each fills its name only when the page lacks it and answers no: Notification permission `denied`, geolocation `PERMISSION_DENIED`, no voices, no media devices. A page that checks for the name first then takes its with-the-feature path, so it's off by default. | `webkit/port/Source/WebKitLegacy/wiiu/WebPage.cpp` |
| `WEBKIT_MEDIA_SOURCE` | engine, all apps | on unless 0 | `0` leaves MediaSource out of every page. | `webkit/port/Source/WebKitLegacy/wiiu/WebPage.cpp` |
| `WEBKIT_WEB_AUDIO` | engine, all apps | on unless 0 | `0` leaves AudioContext out of every page. | `webkit/port/Source/WebKitLegacy/wiiu/WebPage.cpp` |
| `WEBKIT_BRIDGE_CAPABILITIES` | engine, all apps | on unless 0 | `0` leaves only `player` and `videoplayer` in `window.wiiu`, for the pages that get them. A page with neither has no `window.wiiu`. | `webkit/port/Source/WebKitLegacy/wiiu/Biscotti.cpp` |
| `WEBKIT_MEDIA_DOCUMENTS` | engine, all apps | on unless 0 | A bare video or sound file opens as a page. `0` sends it to the download question. | `webkit/port/Source/WebKitLegacy/wiiu/Biscotti.cpp` |
| `WEBKIT_BEFOREUNLOAD` | engine, apps with a `leaveSite` callback | on unless 0 | A page with unsaved work asks the app whether to leave, on a load, Back or a Tab closing. `0` lets the page go without asking. | `webkit/port/Source/WebKitLegacy/wiiu/BiscottiBrowsing.cpp` |
| `WEBKIT_MEDIA_CONTROLS` | engine, all apps | on unless 0 | Reports element state for the app's own controls. `0` leaves it out. | `webkit/port/Source/WebKitLegacy/wiiu/BiscottiBrowsing.cpp` |
| `WEBKIT_SCREEN_GESTURE` | engine, all apps | on unless 0 | A `play()` with no touch or button press behind it takes the screen only from a paused video. `0` lets it take the screen. | `webkit/port/Source/WebCore/platform/graphics/wiiu/MediaPlayerPrivateWiiU.cpp` |
| `MEDIA_QUALITY` | engine, all apps | on unless 0 | A `<video>`'s `getVideoPlaybackQuality()` reports the player's pictures shown and dropped, and the system log gets `media: quality shown N dropped M` every 10 s while it plays. `0` leaves the element at 0 of 0 and the log quiet. | `webkit/port/Source/WebCore/platform/graphics/wiiu/MediaPlayerPrivateWiiU.cpp` |
| `WEBKIT_SCREEN_GUARD` | engine, all apps | on unless 0 | A 5th screen hand-off between videos inside a second is refused and the screen stays where it is. `0` lets every hand-off through. | `webkit/port/Source/WebCore/platform/graphics/wiiu/MediaPlayerPrivateWiiU.cpp` |
| `WEBKIT_FULLSCREEN` | Biscotti Web | on unless 0 | The full-screen player. It opens on a `<video>`'s fullscreen button. A play start opens it too for a video with no area in the page, or with `BISCOTTI_WEB_VIDEO_INLINE=0` for any without `playsinline`. `0` turns it off. | `wiiu/BiscottiWeb/src/Browser.cpp` |
| `MEDIA_AUDIO_ELEMENTS` | engine, all apps | 8 | `<audio>` elements that play at once. `0` for no limit. A non-number gives 8. | `webkit/port/Source/WebCore/platform/audio/wiiu/AudioLimitsWiiU.cpp` |
| `WEB_AUDIO_CONTEXTS` | engine, all apps | 1 | Web Audio contexts that render at once. `0` for no limit. A non-number gives 1. | `webkit/port/Source/WebCore/platform/audio/wiiu/AudioLimitsWiiU.cpp` |
| `WEB_AUDIO_AHEAD_MS` | engine, all apps | 40 | How far ahead of AX a context writes, in milliseconds. | `webkit/port/Source/WebCore/platform/audio/wiiu/AudioDestinationWiiU.cpp` |
| `WEB_AUDIO_OUTPUT` | engine, all apps | 1 | `0` renders and drops the samples, with nothing through AX. | `webkit/port/Source/WebCore/platform/audio/wiiu/AudioDestinationWiiU.cpp` |
| `WEB_AUDIO_ELEMENT_SOURCE` | engine, all apps | 1 | `0` leaves an element on its own AX voices, so Web Audio can't tap it. | `webkit/port/Source/WebCore/platform/audio/wiiu/AudioSourceProviderWiiU.cpp` |
| `WEB_AUDIO_HRTF` | engine, all apps | 1 | `0` leaves the HRTF data out, so HRTF panners put out silence. | `webkit/port/Source/WebCore/platform/audio/wiiu/AudioBusWiiU.cpp` |

## JavaScript

| Name | Read by | Default | What it does | Read in |
|---|---|---|---|---|
| `WEBKIT_JIT` | engine, all apps | on unless 0 | Unset or `1` runs the baseline JIT in a build that has it. `0` or any other value keeps every function on the LLInt. `debug` also validates bytecode and logs every function it compiles. | `webkit/port/Source/JavaScriptCore/runtime/RegExpJITWiiU.h` |
| `WEBKIT_JIT_ROUNDING` | engine, all apps | off | `1` lets the DFG compile `Math.floor`, `Math.ceil`, `Math.trunc` and `Math.round` inline, rounding in a directed FPSCR mode, instead of calling the C library. Only does something in a build with the DFG and with it running. Any other value is off. Logs "dfg jit: Math.floor, ceil, trunc and round inline" (or "call the C library") on the first compile that asks. | `webkit/port/Source/JavaScriptCore/assembler/MacroAssemblerPPC.h` |
| `WEBKIT_REGEXP_JIT` | engine, all apps | on, `0` turns it off | Unset or `1` compiles the patterns the 32-bit Yarr JIT takes. `debug` does that and runs the interpreter after every JIT run to compare. Any other value is off. | `webkit/port/Source/JavaScriptCore/runtime/RegExpJITWiiU.h` |
| `WEBKIT_REGEXP_PROFILE` | engine, all apps | off | Times every regexp compile and run in the Yarr interpreter and logs the totals. On for any non-empty value but `0`. | `webkit/port/Source/JavaScriptCore/runtime/RegExpProfile.h` |
| `WEBKIT_TYPED_ARRAY_LE` | engine, all apps | off | `1` keeps 16, 32 and 64-bit typed array elements little-endian, so views of different sizes over one buffer see each other the way they do in other browsers. While it's on, the interpreter loads 16 and 32-bit integer elements byte-reversed and sends float reads to the C++ slow path, and the baseline JIT's inline caches and the DFG load and store every 16, 32 and 64-bit kind byte-reversed (Float16 stays on the slow path, as it is with the switch off). Web Audio, DOMMatrix and stored values swap where WebCore hands typed arrays to its own code. Any other value is off. The startup line says `[typedarray] storage little-endian (WEBKIT_TYPED_ARRAY_LE=1)` or `[typedarray] storage native (WEBKIT_TYPED_ARRAY_LE=0)`. | `webkit/webkitty.patch` |
| `WEBKIT_WASM` | engine, apps built with `JSC_WASM=1` | off | `1` exposes `WebAssembly`, run by the Wasm LLInt (no Wasm JIT), with each memory capped at 64 MiB (`JSC_wasmMemoryCapMiB` changes it). It only turns on together with `WEBKIT_TYPED_ARRAY_LE=1`, since Wasm memory is little-endian and pages read it through typed arrays; with the flip off it's refused and logged. No app is built with Wasm yet, so in today's builds it only logs `[wasm] not in this build (WEBKIT_WASM=1)`. The startup line says `[wasm] on (WEBKIT_WASM=1), Wasm LLInt, each memory up to 64 MiB`, `[wasm] refused (WEBKIT_WASM=1): typed arrays are big-endian, WEBKIT_TYPED_ARRAY_LE=1 makes them little` or `[wasm] off (WEBKIT_WASM=0)`. | `webkit/webkitty.patch` |
| `JSC_<option>` | engine, all apps | the option's own default | Sets one of JavaScriptCore's options, named as in its options list, for example `JSC_thresholdForJITSoon=10`. JavaScriptCore reads it when it starts. The reading code is upstream and has no line in this repo: unverified. | `webkit/webtest/main.cpp` (`jsc.txt` prefix only) |
| `JSC_numberOfGCMarkers` | engine, all apps | 1 | Garbage collector marker threads. The engine sets `1` unless the app set it first. | `webkit/port/Source/WebKitLegacy/wiiu/Biscotti.cpp` |
| `JSC_useIteratorSequencing` | engine, all apps | 1 | `Iterator.concat`. The engine sets `1` unless the app set it first; `0` takes it out. The first line says `js: Iterator.concat on, Temporal off, using and DisposableStack off`. | `webkit/port/Source/WebKitLegacy/wiiu/Biscotti.cpp` |
| `JSC_useTemporal` | engine, all apps | 0 | `1` turns on `Temporal`. Its time zone rules come from ICU 70 data, and the JavaScript time zone is the clock's fixed offset, so zone names and daylight saving rules may be out of date. Not checked on the console. | `webkit/port/Source/WebKitLegacy/wiiu/Biscotti.cpp` |
| `JSC_useExplicitResourceManagement` | engine, all apps | 0 | `1` turns on `DisposableStack`, `AsyncDisposableStack`, `SuppressedError` and `Symbol.dispose`. The parser in this JSC has no `using` or `await using` syntax either way. Off until a console run. | `webkit/port/Source/WebKitLegacy/wiiu/Biscotti.cpp` |
| `JSC_thresholdForJITAfterWarmUp` | engine, all apps | 500 | Threshold for the baseline JIT to compile a function after warm-up. Takes effect with `WEBKIT_JIT=1` in a JIT build. The default is from the webtest page: unverified in code. | `webkit/webtest/main.cpp` (`jsc.txt` prefix only) |
| `JSC_thresholdForJITSoon` | engine, all apps | 100 | Threshold for the baseline JIT to compile a function soon. The default is from the webtest page: unverified in code. | `webkit/webtest/main.cpp` (`jsc.txt` prefix only) |
| `JSC_useConcurrentGC` | jsctest sets it | unset in other apps | jsctest sets it to `false`, with `JSC_numberOfGCMarkers=1`, before it makes a context. | `webkit/jsctest/main.cpp` |

## Media player

| Name | Read by | Default | What it does | Read in |
|---|---|---|---|---|
| `PLAYER_TRACE` | player | off, on when positive | Has the player log more: each playlist and segment fetch and a report every 10 s. | `webkit/media/StreamPlayer.cpp` |
| `PLAYER_CATCH_UP` | player | on, off when the value is 0 or less | Leaves out frames to catch up to the next keyframe when decode falls behind. | `webkit/media/FfmpegBackend.cpp` |
| `PLAYER_FAKE_VIDEO` | player | off, on when positive | Sends H.264 to a fake software decoder instead of the console's. | `webkit/media/FfmpegBackend.cpp` |
| `PLAYER_THREAD_WATCH` | player | off, on when positive | Adds a thread that samples how the stream, engine, screen, decode and audio threads spend their time. | `webkit/media/StreamPlayer.cpp` |
| `PLAYER_CPU_METER` | player | off, on when positive | With the trace on, adds each core's busy percent to the 10 s report. | `webkit/media/StreamPlayer.cpp` |
| `PLAYER_RATE_LIMIT` | player | 0, no cap | Caps each of the player's requests, in bits a second. | `webkit/media/StreamPlayer.cpp` |
| `PLAYER_RECEIVE_BUFFER` | player | -1, the player's own sizing | Receive buffer in bytes for the player's sockets. `0` leaves them the system's 8 KB with nothing set up. | `webkit/media/StreamPlayer.cpp` |
| `PLAYER_READAHEAD_MB` | player | 24 | The most MB of demuxed media the player holds ahead of what's playing, beside the 10 s limit. `0` for no byte limit. | `webkit/media/FfmpegBackend.cpp`, `webkit/media/StreamPlayer.cpp` |
| `PLAYER_SPS_RESTART` | player | on, off when the value is 0 or less | `0` stops a live keyframe with its own SPS from setting the decoder up again at the same picture size. | `webkit/media/StreamPlayer.cpp` |
| `PLAYER_EDGE_CUSHION` | player | on, off when the value is 0 or less | `0` has a stall at the live edge play again with 1 s ahead, like any other stall. | `webkit/media/StreamPlayer.cpp` |
| `PLAYER_OPEN_STALL` | player | 15 | Seconds a file can open with nothing coming in. `0` for no limit. | `webkit/media/PagePlayer.cpp` |
| `PLAYER_ROUTER` | player | on unless 0 | `0` leaves the Router out, so `StreamPlayer` plays every stream itself. | `webkit/media/PagePlayer.cpp` |
| `HLS_SEEK_RESTART` | player | off, on when 1 | `1` restarts an HLS VOD's stream thread for a seek past what's queued, a quality or audio track picked partway and a seek after the end, instead of moving the thread it has. `PLAYER_SEEK_STREAM=0` does the same. | `webkit/media/FfmpegBackend.cpp` |
| `MEDIA_KEEP_SCREEN_ON` | player | on unless 0 | While a media element plays, auto power-down goes to its 4 h video mode and neither screen dims. `0` leaves both on the system's normal timers. | `webkit/media/ScreenWake.h` |
| `PLAYER_KEEP_AWAKE` | player | on unless 0 | `0` does the same as `MEDIA_KEEP_SCREEN_ON=0`. | `webkit/media/ScreenWake.h` |
| `PLAYER_MPEG2` | player | on | `0` or a value that isn't a positive number leaves MPEG-2 out of the answers and the players. | `webkit/media/AudioDecoder.cpp` |
| `PLAYER_AUDIO_FORMATS` | player | off, on when positive | `1` turns on Opus, FLAC and Vorbis in the apps whose FFmpeg set has them (Biscotti Web): canPlayType answers for Ogg, `audio/opus`, `audio/flac` and Opus or FLAC in MP4, and the files and HLS fMP4 streams play. Off, the answers stay empty and a file's track is one that isn't played. | `webkit/media/Demuxer.h` |
| `AUDIO_GAIN_RAMP` | player | off, on when positive | A playing source ramps its gain over 4 AX frames, 12 ms, instead of stepping. | `webkit/media/audio/Voices.cpp` |
| `AUDIO_LFE_MIX` | player | off, on when positive | Puts the LFE channel in the stereo fold. | `webkit/media/audio/Layout.cpp` |
| `AUDIO_SRC_TYPE` | player | 1 | The sample rate converter a voice at a rate other than 48 kHz uses, 1 to 4. A value outside that range gives 1. | `webkit/media/audio/Output.cpp` |
| `AUDIO_SOUND_TRACE` | UI sounds | off, on when positive | A `sounds trace:` line as each UI sound starts and ends, with its voice, SRC type and the AX frame gaps while it played. | `webkit/present/SoundTrace.h` |

## Biscotti Web

All read in the app's `Browser.cpp` or `main.cpp`. Biscotti Web reads its own `env.txt` from
`sd:/wiiu/biscottiweb`.

| Name | Read by | Default | What it does | Read in |
|---|---|---|---|---|
| `BISCOTTI_WEB_STOCK_INPUT` | Biscotti Web | on unless 0 | The console browser's input: the sticks read clamped to a cross. `0` goes back to both sticks scrolling. | `wiiu/BiscottiWeb/src/Browser.cpp` |
| `BISCOTTI_WEB_TAP_SLOP` | Biscotti Web | `GAMEPAD_TAP_SLOP`, 13 when that's unset | Pixels a touch moves on either axis before it drags, 1 to 60. Anything else keeps the default. | `wiiu/BiscottiWeb/src/Browser.cpp` |
| `BISCOTTI_WEB_MEDIA_ELEMENTS` | Biscotti Web | on unless 0 | The player behind a page's `<video>` and `<audio>`. `0` leaves it out. | `wiiu/BiscottiWeb/src/Browser.cpp` |
| `BISCOTTI_WEB_AUTOPLAY` | Biscotti Web | unset, media needs a gesture | `1` lets WebKit's own autoplay rule decide what starts by itself. Any other value needs a gesture. | `wiiu/BiscottiWeb/src/Browser.cpp` |
| `BISCOTTI_WEB_CONTROLS_WITH_PAGE` | Biscotti Web | on unless 0 | The inline video controls go with the page they were laid out on. `0` puts them on the app's own layer. | `wiiu/BiscottiWeb/src/Browser.cpp` |
| `BISCOTTI_WEB_BOOKMARKS` | Biscotti Web | on unless 0 | The bookmark book. `0` leaves it out, so Y and the bookmark button do nothing. | `wiiu/BiscottiWeb/src/Browser.cpp` |
| `BISCOTTI_WEB_SETTINGS` | Biscotti Web | on unless 0 | The settings screen. `0` leaves it out and doesn't read `settings.txt`. | `wiiu/BiscottiWeb/src/Browser.cpp` |
| `BISCOTTI_WEB_DRAG_INVERT` | Biscotti Web | unset, `settings.txt` decides | `1` or `0` goes over what `settings.txt` says about the drag direction. Any other value is ignored. | `wiiu/BiscottiWeb/src/Browser.cpp` |
| `BISCOTTI_WEB_PAGE_BETWEEN_BARS` | Biscotti Web | on unless 0 | The page sits between the bars. `0` puts it over the whole screen, under the bars. | `wiiu/BiscottiWeb/src/Browser.cpp` |
| `BISCOTTI_WEB_SCROLL_INDICATORS` | Biscotti Web | on unless 0 | `0` leaves out the scroll bars. | `wiiu/BiscottiWeb/src/Browser.cpp` |
| `BISCOTTI_WEB_MII` | Biscotti Web | on unless 0 | `0` doesn't read the console's Mii for the shell. | `wiiu/BiscottiWeb/src/Browser.cpp` |
| `BISCOTTI_WEB_VIDEO_SYNC` | Biscotti Web | on when 1 | Logs a line a second while a video is up, with the frames where the picture or the controls were off the page by more than a pixel. | `wiiu/BiscottiWeb/src/main.cpp` |
| `BISCOTTI_WEB_REPEAT` | Biscotti Web | on unless 0 | A held D-pad or stick direction repeats after 15 frames, then every 5. | `wiiu/BiscottiWeb/src/Stock.cpp` |
| `BISCOTTI_WEB_OPTION_CAP` | Biscotti Web | on unless 0 | Lists show their first 500 items. | `wiiu/BiscottiWeb/src/Stock.cpp` |
| `BISCOTTI_WEB_FAVORITES` | Biscotti Web | on unless 0 | The start page lists the five bookmarks opened most. | `wiiu/BiscottiWeb/src/Stock.cpp` |
| `BISCOTTI_WEB_BOOK_FIRST` | Biscotti Web | on unless 0 | The book opens the long way when it's been 7 days. | `wiiu/BiscottiWeb/src/Stock.cpp` |
| `BISCOTTI_WEB_ASK_ENGINE` | Biscotti Web | on unless 0 | A search with no engine picked asks for one. | `wiiu/BiscottiWeb/src/Stock.cpp` |
| `BISCOTTI_WEB_SYSTEM_PROXY` | Biscotti Web | on unless 0 | The proxy page says when the system's proxy is on. | `wiiu/BiscottiWeb/src/Stock.cpp` |
| `BISCOTTI_WEB_UA_LOCALE` | Biscotti Web | on unless 0 | User agents carry the console's language and region. | `wiiu/BiscottiWeb/src/Stock.cpp` |
| `BISCOTTI_WEB_PROGRESS_STEPS` | Biscotti Web | on unless 0 | Load bars move in steps of 1%. | `wiiu/BiscottiWeb/src/Stock.cpp` |
| `BISCOTTI_WEB_DIALOG_MOTION` | Biscotti Web | on unless 0 | Dialogs move in and out over a fading dim. | `wiiu/BiscottiWeb/src/Stock.cpp` |
| `BISCOTTI_WEB_PROMPT` | Biscotti Web | on unless 0 | `prompt()` asks in a dialog with a field. | `wiiu/BiscottiWeb/src/Stock.cpp` |
| `BISCOTTI_WEB_CURTAIN` | Biscotti Web | on unless 0 | X closes and opens the TV's curtain. | `wiiu/BiscottiWeb/src/Stock.cpp` |
| `BISCOTTI_WEB_BOOK_SPREAD` | Biscotti Web | on unless 0 | The book opens at the spread it was left on. | `wiiu/BiscottiWeb/src/Stock.cpp` |
| `BISCOTTI_WEB_BOOK_MARKS` | Biscotti Web | on unless 0 | Moving a bookmark marks where it would go. | `wiiu/BiscottiWeb/src/Stock.cpp` |
| `BISCOTTI_WEB_STICK_TOOLBAR` | Biscotti Web | on unless 0 | Pressing the left stick hides and shows the toolbar. | `wiiu/BiscottiWeb/src/Stock.cpp` |
| `BISCOTTI_WEB_STICK_ZOOM` | Biscotti Web | on unless 0 | Pressing the right stick zooms to the fit or the block in the middle. | `wiiu/BiscottiWeb/src/Stock.cpp` |
| `BISCOTTI_WEB_FIELD_FOCUS` | Biscotti Web | on unless 0 | Only a tap or A on a page's field brings up the keyboard. | `wiiu/BiscottiWeb/src/Stock.cpp` |
| `BISCOTTI_WEB_KEYBOARD_READS` | Biscotti Web | on unless 0 | The keyboard reads the GamePad itself when the engine's thread is busy. | `wiiu/BiscottiWeb/src/Stock.cpp` |
| `BISCOTTI_WEB_PREDICT` | Biscotti Web | on unless 0 | A page field's keyboard has the word prediction row. | `wiiu/BiscottiWeb/src/Stock.cpp` |
| `BISCOTTI_WEB_LIVE_TYPING` | Biscotti Web | on unless 0 | A page field gets its text as it's typed. | `wiiu/BiscottiWeb/src/Stock.cpp` |
| `BISCOTTI_WEB_LONE_TAB_X` | Biscotti Web | on unless 0 | The only tab has an X that goes back to the start page. | `wiiu/BiscottiWeb/src/Stock.cpp` |
| `BISCOTTI_WEB_TOUCH_MARK` | Biscotti Web | on unless 0 | The TV marks the finger while a drag scrolls. | `wiiu/BiscottiWeb/src/Stock.cpp` |
| `BISCOTTI_WEB_SITE_ICONS` | Biscotti Web | on unless 0 | The start page and the book show site icons. | `wiiu/BiscottiWeb/src/Stock.cpp` |
| `BISCOTTI_WEB_SOUNDS` | Biscotti Web | on unless 0 | Buttons and pages make the browser's sounds. | `wiiu/BiscottiWeb/src/Stock.cpp` |
| `BISCOTTI_WEB_MII_SWAY` | Biscotti Web | on unless 0 | The toolbar's Mii sways and hops when tapped. | `wiiu/BiscottiWeb/src/Stock.cpp` |
| `BISCOTTI_WEB_HISTORY` | Biscotti Web | on unless 0 | Each tab keeps 16 pages back and forward. `0` keeps the engine's 100. | `wiiu/BiscottiWeb/src/Stock.cpp` |
| `BISCOTTI_WEB_HISTORY_SCREEN` | Biscotti Web | on unless 0 | The history list: pages are kept as they finish loading, and + in the bookmark book opens the list. `0` keeps and reads nothing. | `wiiu/BiscottiWeb/src/Browser.cpp` |

## Homebrew community

| Name | Read by | Default | What it does | Read in |
|---|---|---|---|---|
| `HOMEBREW_COMMUNITY` | RedditU, ConnectU, TwitchU, LitefinU | on | On gives the app's page `window.wiiu.community`, which shows the Miiverse community row in RedditU's Menu, ConnectU's Settings and Starshot's Settings, a post's Share to Miiverse chip in RedditU, ConnectU's Miiverse post button, Starshot's Post to Miiverse button in the player's controls and LitefinU's Share to Miiverse button on a details page. Off, the page has no `community` object, no row and no button. `0` turns it off. | `wiiu/RedditU/src/EngineThread.cpp`, `wiiu/SpotifyConnectU/src/EngineThread.cpp`, `wiiu/TwitchU/src/EngineThread.cpp`, `wiiu/LitefinU/src/EngineThread.cpp` |
| `WEBKIT_COMMUNITY_ID_PROTAVERSE`, `WEBKIT_COMMUNITY_ID_JUXT`, `WEBKIT_COMMUNITY_ID_ROSEVERSE` | RedditU, ConnectU, TwitchU, LitefinU | the app's row, else the generic row | A decimal community id, 1 to 4294967294, that replaces that revival's id from `webkit/present/HomebrewCommunity.h` for opening and posting, over the app's own row too. An invalid value is ignored and the table's id stays. The log's `community: ids` line says `app table`, `table` or `env.txt` for each. | `webkit/present/HomebrewCommunity.h`, `webkit/port/Source/WebKitLegacy/wiiu/Community.cpp` |

## Twitch

| Name | Read by | Default | What it does | Read in |
|---|---|---|---|---|
| `TWITCH_BOOT_SOUND` | Twitch | on unless 0 | `0` starts the app without its boot jingle. | `wiiu/TwitchU/src/BootJingle.cpp` |
| `TWITCH_GAMEPAD_CHAT` | Twitch | on unless 0 | `0` turns the GamePad's chat screen off, and the page gets no `window.wiiu.chat`. | `wiiu/TwitchU/src/EngineThread.cpp` |
| `TWITCH_CHAT_CLOCK` | Twitch | on unless 0 | The stream's uptime on the GamePad's chat view draws again each second it moves, so a quiet chat's clock keeps running. `0` redraws it only when something else changes. The log line `chat: the uptime redraws each second` shows once it has. | `wiiu/TwitchU/src/EngineThread.cpp` |
| `TWITCH_CHAT_NOTICE` | Twitch | on unless 0 | The reason Twitch gave for a refused chat message, or the chat connection's state, from `wiiu.chat.notice`, shows above the Send bar on the GamePad's chat view until it's tapped or typed over. `0` keeps it off the screen; the log line stays. | `wiiu/TwitchU/src/EngineThread.cpp` |
| `TWITCH_CHAT_PAD` | Twitch | on unless 0 | The GamePad's chat screen takes the left stick to scroll the chat and B to go back to the stream, close the emote grid or take the empty compose keys down. `0` leaves it touch only. | `wiiu/TwitchU/src/EngineThread.cpp` |
| `TWITCH_CHAT_PIP` | Twitch | on unless 0 | The GamePad's chat view shows the live stream in its 192x108 slot, the TV's own decoded picture drawn a second time in the GamePad's frame. `0` leaves a dark stand-in there. | `wiiu/TwitchU/src/EngineThread.cpp` |
| `TWITCH_EMOTE_IMAGES` | Twitch | on unless 0 | `0` draws emotes as their names in chips and the channel's picture as a plain circle, with nothing fetched from the CDN or kept on the SD card. | `wiiu/TwitchU/src/EngineThread.cpp` |
| `TWITCH_EMOTE_WARM` | Twitch | on unless 0 | `0` stops the card being filled with a channel's emotes and the recent ones when the channel's emote list arrives. | `wiiu/TwitchU/src/EngineThread.cpp` |
| `TWITCH_EMOTE_FETCHES` | Twitch | 6 | How many emote pictures are fetched at once, 1 to 8. | `wiiu/TwitchU/src/EngineThread.cpp` |

## Test apps

| Name | Read by | Default | What it does | Read in |
|---|---|---|---|---|
| `JSCTEST_JS_CORPUS` | jsctest | on when 1 | Runs the JavaScript test scripts. | `webkit/jsctest/main.cpp` |
| `JSCTEST_JS_CASE` | jsctest | unset, all scripts | Comma-separated names. Runs only the scripts whose path contains one of them. | `webkit/jsctest/main.cpp` |
| `JSCTEST_REGEXP_CASES` | jsctest | on when 1 | Runs the regexp cases and compares each pattern with the reference. | `webkit/jsctest/main.cpp` |
| `JSCTEST_EXCEPTIONS` | jsctest | on when 1 | Runs `jsctest/exceptions.js`. | `webkit/jsctest/main.cpp` |
| `JSCTEST_BYTECODE_CACHE` | jsctest | on when 1 | Runs the `.js` files through JavaScriptCore's bytecode cache in `jscache` next to the app. | `webkit/jsctest/main.cpp` |
| `JSCTEST_FP_IEEE` | jsctest | on when 1 | Clears the FPSCR non-IEEE bit on the JavaScript thread. | `webkit/jsctest/main.cpp` |
| `JSCTEST_REGEXP_JIT` | jsctest | on when 1 | Held for the regexp JIT. Logs that it isn't built in. | `webkit/jsctest/main.cpp` |
| `ATOMIC_SOAK_MIN` | atomictest | 0, the races run | Minutes to run the soak. | `webkit/atomictest/main.cpp` |
| `PLAYER_CLIP` | playertest | unset, the normal run | Comma-separated clip names, or `all`. Each raw H.264 file or MP4 in `streams` goes through the console's decoder once, timed. | `webkit/playertest/main.cpp` |
| `PLAYER_LOOP_MIN` | playertest | 0, no loop | Minutes a stream replays from its start. | `webkit/playertest/main.cpp` |
| `ENTROPY_DUMP_MIB` | entropytest-v2 | 0 | MiB of `getentropy` output to write per core, 0 to 16. | `webkit/entropytest-v2/capture.h` |
| `ENTROPY_RESTARTS` | entropytest-v2 | 0 | Restart sets per core, up to 10,000. | `webkit/entropytest-v2/capture.h` |
| `ENTROPY_RESTART_SAMPLES` | entropytest-v2 | 1000 | Samples per restart set, 1 to 100,000. | `webkit/entropytest-v2/capture.h` |
| `ENTROPY_ONLY` | entropytest-v2 | 0 | A nonzero number skips the other tests and runs only the capture modes that are on. | `webkit/entropytest-v2/capture.h` |
| `AUDIOTEST_POLL_S` | audiotest | 30 | Poll length in seconds, at most 300. Meaning from the key name: unverified. | `webkit/audiotest/main.cpp` |
| `AUDIOTEST_STEP_S` | audiotest | 2 | Step length in seconds, 1 to 10. Anything else gives 2. Meaning from the key name: unverified. | `webkit/audiotest/main.cpp` |
| `AUDIOTEST_SRC_S` | audiotest | 5 | Sample rate converter step length in seconds, 1 to 10. Anything else gives 5. Meaning from the key name: unverified. | `webkit/audiotest/main.cpp` |
| `AUDIOTEST_CORE` | audiotest | 0 | Core number, 0 to 2. Anything else gives 0. What it selects is unverified. | `webkit/audiotest/main.cpp` |
| `AUDIOTEST_PASSES` | audiotest | 10 | Pass count, 1 to 100. Anything else gives 10. | `webkit/audiotest/main.cpp` |
| `AUDIOTEST_MIXER` | audiotest | -1 | Mixer number. What it selects, and what -1 means, is unverified. | `webkit/audiotest/main.cpp` |
| `AUDIOTEST_DRC_LFE` | audiotest | 0 | Any nonzero number turns on the DRC LFE setting. What it changes is unverified. | `webkit/audiotest/main.cpp` |
| `AUDIOTEST_PARTS` | audiotest | `facts,poll,channels,ac3,src` | Comma-separated parts to run. | `webkit/audiotest/main.cpp` |
| `TZ` | clocktest | unset | Logged next to `localtime_r`'s result. Nothing else reads it. | `webkit/clocktest/main.cpp` |
| `NETDEMO_URL` | netdemo | unset | The URL netdemo makes one GET of. Unset, it only logs the network state. The headers and body are never logged. | `webkit/samples/netdemo/main.cpp` |
| `NETDEMO_DISCOVER_PORT` | netdemo | unset | The UDP port netdemo sends one discovery probe to. Unset, it sends none. | `webkit/samples/netdemo/main.cpp` |
| `NETDEMO_DISCOVER_PROBE` | netdemo | `who?` | The text of the discovery probe. | `webkit/samples/netdemo/main.cpp` |
| `TESTCLIENT_AUTORUN` | testclient | on when 1 | Skips the start screen and runs `TESTCLIENT_ONLY`'s modules, or else `TESTCLIENT_TIERS`'s, at once. | `webkit/testclient/main.cpp` |
| `TESTCLIENT_TIERS` | testclient | `unattended,guided` | Comma list of the tiers Run all runs: `unattended`, `guided`, `audio`. | `webkit/testclient/core/Runner.cpp` |
| `TESTCLIENT_ONLY` | testclient | unset | Comma list of module ids. With `TESTCLIENT_AUTORUN=1`, only those run, whatever their tier. | `webkit/testclient/core/Runner.cpp` |
| `TESTCLIENT_SKIP` | testclient | unset | Comma list of module ids recorded as skipped in every run but a hand pick. | `webkit/testclient/core/Runner.cpp` |
| `TESTCLIENT_EXIT` | testclient | on when 1 | With `TESTCLIENT_AUTORUN=1`, goes back to the Wii U Menu 3 seconds after the last module instead of waiting for HOME. | `webkit/testclient/core/Runner.cpp` |
| `TESTCLIENT_TIMEOUT_SCALE` | testclient | `1` | Multiplies every module's time limit and every prompt's wait. A value of 0 or less is ignored. | `webkit/testclient/core/Runner.cpp` |

## Mac test tools

These read the Mac process environment, not an `env.txt`.

| Name | Read by | Default | What it does | Read in |
|---|---|---|---|---|
| `PLAYER_DUMP` | player-live test | unset | File that the units the decoder gets are written to. | `webkit/media/test/player-live.cpp` |
| `PLAYER_REPLAY` | player-live test | on when positive | Plays a `file://` clip as live through `ReplayFetcher`. | `webkit/media/test/player-live.cpp` |
| `SWITCH_TEST_LOG` | switch-test | any value | Prints each log line from the test. | `webkit/media/test/switch-test.cpp` |
| `VOD_TEST_LOG` | ffmpeg-backend-test | any value | Prints each backend log line. | `webkit/media/test/ffmpeg-backend-test.cpp` |
| `CEMUCTL_AX` | cemuctl, Cemu injection library | unset, no AX hook | Directory for the AX hook's output. The use of the directory is unverified. | `reference/tools/cemu-applet/inject/cemuctl.c` |
| `CEMUCTL_PATCH` | cemuctl | unset | Byte patches to apply to the running Cemu. The list format is unverified. | `reference/tools/cemu-applet/inject/cemuctl.c` |
| `CEMUCTL_SWKBD` | cemuctl | unset, no keyboard hook | Turns on the software keyboard hook. Needs `CEMUCTL_SWKBD_LOG` too. | `reference/tools/cemu-applet/inject/cemuctl.c` |
| `CEMUCTL_SWKBD_LOG` | cemuctl | unset | Path of the software keyboard hook's log. | `reference/tools/cemu-applet/inject/cemuctl.c` |
| `CEMUCTL_WINDOW_INFO` | cemuctl | unset | Address of the window info symbol, as `nm` prints it, since the symbol isn't exported. | `reference/tools/cemu-applet/inject/cemuctl.c` |

## Build variables

These are `make` variables, set on the command line, not read at run time.

| Name | Read by | Default | What it does | Read in |
|---|---|---|---|---|
| `JSC_LLINT_ASM` | `webkit/Makefile` | 0 | `1` builds JavaScriptCore with the asm LLInt in place of CLoop, into `build/jsc-wiiu-llint` and the `-llint` app folders. | `webkit/Makefile` |
| `JSC_JIT` | `webkit/Makefile`, `wiiu/mk/webapp.mk` | 0 | `1` builds JavaScriptCore with the baseline JIT next to the LLInt, into `build/jsc-wiiu-jit` and `build-jit/`. The JIT runs unless `WEBKIT_JIT=0`. An app build has the DFG on by default, which wins, so it takes `JSC_DFG=0 JSC_JIT=1`. | `webkit/Makefile` |
| `CCACHE` | `webkit/Makefile` | `ccache` if it's on `PATH` | Compiler cache the builds go through. `make CCACHE=` turns it off. | `webkit/Makefile` |
| `JOBS` | `webkit/Makefile`, `wiiu/mk/webapp.mk` | 4 | Parallel build jobs. The app passes the count to the engine, which exports it to ICU and the other libraries. | `webkit/Makefile` |

## Switches the topic pages describe

The tables above are the ones with a read site. These switches are described on the topic page next
to the feature they change, with their defaults.

| Page | Switches |
|---|---|
| [building.md](../building.md) | `DEPS_TRIM`, `ICU_DATA_LEAN`, `JSC_COLD_OS`, `WEBKIT_FONT_STUBS`, `WEBKIT_ICU_PRELOAD` |
| [display.md](../display.md) | `GAMEPAD_AXIS_LOCK`, `GAMEPAD_BUSY_LOOP_MS`, `GAMEPAD_DRAG_SCROLL`, `GAMEPAD_FILTER`, `GAMEPAD_FILTER_BETA`, `GAMEPAD_FILTER_MINCUTOFF`, `GAMEPAD_GATE_PX`, `GAMEPAD_MEDIAN`, `GAMEPAD_SAMPLE_MS`, `GAMEPAD_SCROLL_INDICATORS`, `GAMEPAD_SETTLE`, `GAMEPAD_TAP_SLOP`, `GAMEPAD_TIGHT`, `GAMEPAD_VELOCITY_MS`, `GAMEPAD_WHEEL_AT_TOUCH`, `IDLE_APD`, `IDLE_ART_MAX_PIXELS`, `IDLE_PHONE_COMMANDS_WAKE`, `IDLE_SCREENSAVER_MOVE_SECONDS`, `IDLE_SCREENSAVER_SECONDS`, `KEYBOARD_ENTER_ON_OK`, `KEYBOARD_FOCUS_HOLD`, `KEYBOARD_LANGUAGE`, `KEYBOARD_OK_GO`, `KEYBOARD_REGION`, `KEYBOARD_REOPEN`, `KEYBOARD_SANITIZE`, `KEYBOARD_SPLIT`, `KEYBOARD_SRGB`, `KEYBOARD_TRACE`, `NATIVE_ASSETS`, `NATIVE_ASSETS_PACKED`, `UI_SOUNDS`, `UI_SOUNDS_VOLUME`, `WIIMOTE_BALANCE_BOARD`, `WIIMOTE_BATTERY_ICON`, `WIIMOTE_CALIBRATION`, `WIIMOTE_CHORDS`, `WIIMOTE_CROSS_CLAMP`, `WIIMOTE_CURSORS`, `WIIMOTE_CURSOR_HIDE`, `WIIMOTE_GRIP`, `WIIMOTE_KEYBOARD`, `WIIMOTE_LED`, `WIIMOTE_LOW_BATTERY`, `WIIMOTE_MOTIONPLUS`, `WIIMOTE_MPLS_HOLD`, `WIIMOTE_POINTER`, `WIIMOTE_POINTER_MAP`, `WIIMOTE_POINTER_PLAY`, `WIIMOTE_REPEAT`, `WIIMOTE_RUMBLE`, `WIIMOTE_RUMBLE_CONNECT`, `WIIMOTE_RUMBLE_HOVER`, `WIIMOTE_RUMBLE_SELECT`, `WIIMOTE_RUMBLE_SETTING`, `WIIMOTE_SENSOR_BAR`, `WIIMOTE_SPEAKER`, `WIIMOTE_TILT_CHORD`, `WIIMOTE_TILT_GYRO`, `WIIMOTE_TILT_HOLD`, `WIIMOTE_TILT_SCROLL` |
| [media.md](../media.md) | `AUDIO_AX_CORE`, `AUDIO_DIALNORM_TARGET`, `AUDIO_DRC`, `AUDIO_FEED_WATCH`, `AUDIO_FOLD_GAIN`, `AUDIO_FRAME_WATCH`, `AUDIO_HOLD_TRACE`, `AUDIO_HOLD_TRACE_CORES`, `AUDIO_RELEASE_STOP`, `AUDIO_RING_FRAMES`, `AUDIO_RING_ZERO`, `AUDIO_TV_ORDER`, `AUDIO_TV_SURROUND`, `HLS_AES128`, `HLS_ALT_AUDIO`, `HLS_AUDIO_LANGUAGE`, `HLS_SUBTITLES`, `PLAYER_CAPTIONS`, `PLAYER_GAPLESS`, `PLAYER_GAPLESS_LEAD_MS`, `PLAYER_GAPLESS_SHORTEST`, `PLAYER_HOME_PAUSE`, `PLAYER_HOME_REWIND`, `PLAYER_KEEP_AWAKE`, `PLAYER_PACKED_AUDIO`, `PLAYER_RATE`, `PLAYER_SEEK_RETARGET`, `PLAYER_SOUND_ONLY_FALLBACK`, `WEBKIT_MEDIA_SESSION`, `WEBKIT_MSE_TRACE` |
| [network.md](../network.md) | `WEBKIT_LINK_CHECK` |
| [runtime.md](../runtime.md) | `CRASH_CONTEXT`, `CRASH_CONTEXT_TEST`, `HEARTBEAT_ENGINE_STALL_MS`, `HEARTBEAT_LATE_MS`, `HEARTBEAT_MAIN_STALL_MS`, `JSCTEST_MEMORY_GROW`, `JSCTEST_MEMORY_STRESS`, `MEMORY_STATS_WALK`, `WEBKIT_BLOCK_POOL`, `WEBKIT_DISK_CACHE_PACK`, `WEBKIT_EXIT_GC`, `WEBKIT_JS_RAM_MIB`, `WEBKIT_LOCALSTORAGE_MB` |
| [tests-input.md](../tests-input.md) | `HEARTBEAT_MS`, `WIIMOTETEST_HANDS`, `WIIMOTETEST_PRESSES` |
| [tests-jsctest.md](../tests-jsctest.md) | `JSCTEST_WATCHDOG`, `WEBKIT_DFG` |
| [tests-webtest.md](../tests-webtest.md) | `PLAYER_FILE_START_AHEAD`, `PLAYER_LIVE_RECONNECT`, `PLAYER_LIVE_START`, `PLAYER_SEEK_QUEUED`, `PLAYER_SEEK_STREAM`, `PLAYER_TEXTURE_WAIT` |
| [compat-log.md](../compat-log.md) | `COMPAT_LOG` |
| [web.md](../web.md) | `GAMEPAD_STICKS`, `GAMEPAD_TV_KEYS`, `WEBKIT_APP`, `WEBKIT_APP_ADDRESS`, `WEBKIT_COMMUNITY`, `WEBKIT_COMMUNITY_ACCESS_KEY`, `WEBKIT_COMMUNITY_BACKEND`, `WEBKIT_COMMUNITY_FAKE_RESULT`, `WEBKIT_COMMUNITY_ID_JUXT`, `WEBKIT_COMMUNITY_ID_PROTAVERSE`, `WEBKIT_COMMUNITY_ID_ROSEVERSE`, `WEBKIT_COMMUNITY_NAME_JUXT`, `WEBKIT_COMMUNITY_NAME_PROTAVERSE`, `WEBKIT_COMMUNITY_NAME_ROSEVERSE`, `WEBKIT_COMMUNITY_TITLE_ID`, `WEBKIT_CONNECT`, `WEBKIT_DISCOVERY`, `WEBKIT_GAMEPAD`, `WEBKIT_IDLE`, `WEBKIT_VIDEOPLAYER`, `WEBKIT_WAKE` |
