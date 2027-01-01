# The network stack

## Connections

The engine keeps to the stock browser's connection limits, read from the browser's own code: 8
transfers running at once across every host, 4 idle connections kept, and 4 WebSockets. Each can be
changed in `env.txt`.

| limit | value | where | env.txt |
|---|---|---|---|
| loads running, all HTTP hosts together | 8 | `WebResourceLoadScheduler.cpp`, counted by `port/.../wiiu/LoadBudget.h` | `WEBKIT_MAX_REQUESTS_TOTAL`, 0 for WebKit's own per-host serving |
| loads running to one host | 8 | `WebResourceLoadScheduler.cpp` | `WEBKIT_MAX_REQUESTS_PER_HOST` |
| curl connections, all hosts | 10 | `CurlContext.cpp` | `WEBKIT_CURL_MAX_TOTAL_CONNECTIONS`, never past 20 |
| curl connections to one host | 10 | `CurlContext.cpp` | `WEBKIT_CURL_MAX_HOST_CONNECTIONS` |
| idle connections curl keeps | 4 | `CurlContext.cpp` | `WEBKIT_CURL_MAXCONNECTS` |
| WebSockets open at once | 4 | `WebSocketChannel.cpp` | `WEBKIT_MAX_WEBSOCKETS`, 0 for no limit |

The three `.cpp` files are WebKit's, changed in `webkitty.patch`. A value that isn't a whole number
keeps the default, so a typo doesn't turn a limit into 0.

curl here has no socketpair, so a poll can't be cut short and the curl thread polls every 10 ms while a
transfer runs. With no transfer and no queued task it sleeps instead, until a request, a resume or a
cancel is queued, and that work starts at once. `WEBKIT_CURL_IDLE=0` keeps the 10 ms poll through
idle. The thread logs `curl: N idle waits, M ms asleep in S s, K woke for work, P polls while busy,
W streams open` about every 10 s while it has anything to count.

A WebSocket isn't a transfer on this thread. Each one is a stream on the stream thread
(`curlStreamThread`), which has its own `select` over the open sockets with a 20 ms timeout, so the
idle gate doesn't touch it. A stream's handle has no share, so it keeps its own DNS answers and TLS
sessions and never sees the HSTS cache. A stream stops reading while 1 MiB it received waits for the
engine thread, so a fast peer fills the socket's window instead of memory, and logs `websocket: stream I
holds its reads, K KiB wait for the engine thread` when it starts holding. A long poll or an event stream is a transfer and counts as work. The stream
thread logs `websocket:` lines: `stream I to HOST: connecting`, `connected in N ms`,
`first data N ms after connecting, B B`, and `ended after S s: WHY, B in over R reads, Q B queued, T B
sent over N sends, ...`. While a stream is open it also logs one line for each every 10 s with the bytes queued, sent and
received, the time since data last arrived, the longest gap between two passes of the thread's loop and
how many passes it made.

A stream is read until it has nothing more each time `select` wakes it, up to 64 reads, so data the
TLS library holds where `select` can't see it doesn't wait for the next packet. With OpenSSL's
defaults it holds none: `webtest/tls-record-drain-test.py` sends a login-sized reply in three records
and 48000 bytes in one send, and a read per wakeup gets all of it (OpenSSL 1.1.1 and 3.6, LibreSSL).
The loop is a guard, and a login reply that goes unanswered isn't explained by it.

The first 12 sends and reads of a stream each log a line, `+T ms sent B B` or `+T ms read B B`, with
the time since the connect finished. The 10 s and end lines also have `read waits` and `send waits`
(reads and sends that found the socket not ready) and `engine thread took up to N ms`, the longest a
read waited for the engine thread to pick it up. A read that waited 500 ms or more logs `data waited
N ms for the engine thread`, three times for a stream at most.

A load that finishes, fails or gets canceled hands its slot to the waiting load with the highest
priority, and of those the one that has waited longest, whatever its host, as long as that host is
under its own 8. A new load with a higher priority than Low starts the waiting loads at its priority
or above right away. A host's first Low load, an image say, starts on its own as it arrives, when
there's a slot and nothing with a higher priority could take it, and the rest wait for the
scheduler's timer, so a script later in the page isn't held behind every host's images. Sync XHR
goes straight to curl without the scheduler, and loads that aren't HTTP (data:, blob:, file:) keep
WebKit's own rules, so neither takes a slot. curl gets 2 connections past the 8 for sync XHR, the 2
the stock browser holds back for it. A sync XHR blocks the engine thread, and curl pauses each
transfer after its headers until the engine thread takes them, so 8 paused transfers on all of
curl's connections would hold it until it timed out. Pings, beacons and CSP reports skip the
scheduler too and take from the same 2, so two of those still open can hold a sync XHR.
`LoadBudget.h` is plain C++ and `media/test/load-budget-test.cpp` checks it on the Mac, in `make
media-unit-test`.

A fifth WebSocket fails right away: the page gets an error event, the socket goes to CLOSED, the
page's console says how many are open already and the system log gets a `websocket:` line. A slot
frees when its socket closes.

The player's `media/CurlFetcher.cpp` has its own curl handles and none of these limits, since its
streams aren't page loads. Pages' 10 connections, 4 WebSockets and the player's one or two stay
under the 24 sockets in "Console facts".

With `WEBKIT_LOAD_TIMING=1` the system log gets a line every 10 s:

    loads: peak 8 running of 8, 3 running and 12 waiting now, sockets peak 11, 7 open

The peaks are the most at once in those 10 s. The sockets are every one the engine set up, pages',
WebSockets' and the player's.

When loads ended in those 10 s a second line adds them up by kind, with the time in milliseconds
from joining the host's queue to the end:

    loads: summary: 143 ended (2 failed, 5 canceled, 31 from the disk cache), 2.1 MB; page 1: 20 KB, 410 ms, max 410, queue 0, held 35; script 12: 900 KB, 3400 ms, max 640, queue 2100, held 120, 1 failed

Each kind lists its loads, bytes, the sum of their times, the longest, the sum of what they waited
for their host's queue, and the sum of what curl held the transfer for the engine thread (the
response waiting to be taken, then the finish). Kinds with no loads are left out, and `failed`
after a kind is only there when one did. Together with the `load:` lines it says which kind of
resource a page's time went to.

The same switch adds a line every 10 s about the engine thread's own passes, one `Biscotti::iterate()` each,
since a load's response and finish wait for the pass that takes them:

    engine: passes: 290 in 10.0 s, busy 62%, longest 2310 ms, 3 over 250 ms, 1 over 1 s, longest away 61 ms

Busy is the share of the window spent inside passes, and away is the time between one pass and the next, the
app's own loop. A load whose `response held` or `finish held` is long sits in a window with a long pass: the
transfer was done and the page's script, layout or another task had the thread.

`WEBKIT_SCRIPT_TIMING=1` gives each script the page evaluates a line in the system log when it
finishes:

    script: external 184220 B, parsed at 41.3 ms, done at 58.9 ms, https://www.twitch.tv/app.js

The kind is `external` for a script with its own file and `inline` otherwise. The URL has its query
and fragment cut off, and a `data:` URL shows as `data:`. The times run from the moment WebCore
hands the script to JavaScriptCore: "parsed at" is when its bytecode is ready, and "done at" is
when it has run to the end, the functions it called included. A script that never gets bytecode, a
JSON one or one with a syntax error, says `no parse`. One script can start another (document.write
with an inline script in it), and the outer one's numbers include the inner one. The first
script to finish after 10 s have passed also prints

    scripts: 37 in 10 s, 812340 B, parse 210 ms, whole 480 ms

with the count, bytes and times of every script since the last such line. A page with no scripts
finishing prints none. Module scripts, workers and timer callbacks aren't counted, and neither
is the wait for the network. It is off unless the variable is set.

### Network link

The engine connects the app to the network once at startup and then watches the link only when
something fails. A page load curl failed, or the error page an app shows for one, asks whether the
link is up. When it's down the console gets asked to connect without the engine waiting for it, at
most once every 10 s, and the app's log gets

    network: link down, connecting

and the first check after that finds it up again logs

    network: link up, 192.168.1.20

LitefinU, RedditU and TwitchU then say "No network connection." on their error page in place of the
"couldn't start" text, and log `load: error page, no network`. Biscotti Web shows the stock
browser's text for it, "An Internet connection is required to access websites.", with the error
number it would have had, and its `error page` line ends in `, no network`.

A media request (a playlist, segment, init or key of an HLS stream, or a range of a file) that gets
no answer or a 5xx gets tried again. `media/Retry.h` has the rule:

| failed tries | next wait with that much buffered | without |
|---|---|---|
| 1 | 0.5 s | 0.5 s |
| 2 | 2 s | 0.5 s |
| 3 | 5 s | none, the request has failed |

"Buffered" is what the player holds that hasn't played, so a Wi-Fi drop shorter than the buffer
passes without a stall, and a stream that's just starting keeps its three quick tries. A live
playlist reload keeps its two tries with nothing buffered. A 4xx isn't tried again. An HLS fetch
also has a ceiling on its body and on its whole time, on top of the 5 s stall limit: 16 MiB and
60 s for a playlist or an init segment, 64 MiB and 300 s for a segment, 1 KiB and 30 s for a key.
One that goes past either counts as no answer. Each retry logs a `retry:` line, like

    retry: segment try 3 in 2.0 s, 8.3 s buffered

After the last try, a request nothing answered checks the link: with it down, the stream's thread
calls `ACConnect` and waits for it, then logs the `network:` lines above. When the link came back
the request gets one more try (`retry: segment once more, the network link came back`), and when it
didn't the stream fails as before, with `network: link down, ACConnect failed with <code>`.

`WEBKIT_LINK_CHECK=0` in `env.txt` turns the link check off: no connects, no `network:` lines after
startup, and the apps' usual error text. The backoff stays. `make media-unit-test` checks the rule
and the retry after the link comes back on the Mac (`hls-test --tags`); `make media-test` checks the
file reads in `range-fetch-test`.

## HTTP/2

WebCore's curl offers HTTP/2 in ALPN and uses it wherever the server picks it. `WEBKIT_HTTP2=0` (or `off`) in
`env.txt` turns it off: WebCore then asks curl for HTTP/1.1 on every request, and ALPN offers
http/1.1 alone. The system log says which of the two switches are on when curl starts:

    curl: HTTP/2 on, Safari's TLS hello on

The player's own fetcher in
`media/CurlFetcher.cpp` always asks for HTTP/1.1, and so do WebSockets.

curl gets HTTP/2 from nghttp2 1.72.0, which `deps/build.sh` builds static and library only, ahead
of curl. Two patches make a connection open the way Safari 26.6.1's does:

- `deps/curl/http2.patch`: SETTINGS with ENABLE_PUSH 0, MAX_CONCURRENT_STREAMS 100,
  INITIAL_WINDOW_SIZE 2097152 and NO_RFC7540_PRIORITIES 1, in that order, then a connection
  WINDOW_UPDATE of 10420225 for a 10 MiB window. Every stream gets 2 MiB from the start, so no
  stream WINDOW_UPDATE follows a request, and a request's priority is weight 256 on stream 0, not
  exclusive, unless something sets one.
- `deps/nghttp2/priority.patch`: nghttp2 1.72 drops the priority a request is submitted with. This
  puts one that isn't the default into the request's HEADERS. nghttp2 sends no PRIORITY frames.

curl already sends the pseudo-headers in Safari's order: :method, :scheme, :authority, :path. The
other headers and their order are whatever WebCore sets.

`tlstest/fetch.c` fetches a URL through libcurl with `TlsHelloShape.h` in curl's SSL_CTX callback
and HTTP/2, and `--report` prints the fingerprints from a tls.peet.ws /api/all answer.
`tlstest/h2local.sh` runs it against nghttpd on localhost: a GET, a POST with a body, and eight
transfers at once that have to share one connection. It takes the tlstest OpenSSL, plus nghttp2
built with its patch and `--enable-app` for nghttpd (which wants libev), and curl 8.24.0 built with
its patch against both:

    patch -F 0 -d nghttp2-1.72.0 -p1 < deps/nghttp2/priority.patch
    ./configure --prefix=<dir> --disable-shared --enable-app    # in nghttp2-1.72.0
    make install
    patch -F 0 -d curl-8.24.0 -p1 < deps/curl/http2.patch
    CPPFLAGS=-I<dir>/include LDFLAGS=-L<dir>/lib ./configure --prefix=<dir> --disable-shared \
        --with-openssl=<dir> --with-nghttp2=<dir> \
        --without-libpsl --without-brotli --without-zstd --without-libidn2    # in curl-8.24.0
    make -C lib install && make -C include install
    cc -Iport/Source/WebCore/platform/wiiu -I<dir>/include -o fetch tlstest/fetch.c \
        <dir>/lib/libcurl.a <dir>/lib/libnghttp2.a <dir>/lib/libssl.a <dir>/lib/libcrypto.a -lz \
        -framework CoreFoundation -framework CoreServices -framework SystemConfiguration
    tlstest/h2local.sh ./fetch <dir>/bin/nghttpd

What I got on the Mac:

| check | result |
|---|---|
| JA4 | t13d2014h2_a09f3c656075_e42f34c56612, Safari's |
| Akamai fingerprint | 2:0;3:100;4:2097152;9:1\|10420225\|0\|m,s,a,p, hash c52879e43202aeb92740be6e8c86ea96, Safari's |
| request HEADERS | END_STREAM, END_HEADERS and PRIORITY, weight 256 on stream 0, not exclusive, Safari's |
| h2local.sh | GET, POST and eight streams on one connection pass |
| 1 MiB POST | echoed back whole over HTTP/2 through nghttpx, and eight at once on one connection |
| a server without TLS 1.3, on localhost | TLS 1.2, ECDHE-ECDSA-AES128-GCM-SHA256 on the P-256 leaf; h2 where offered, HTTP/1.1 where not |
| Twitch | GraphQL POSTs, usher and the media playlist over HTTP/2 on TLS 1.3; segments over HTTP/1.1, the CDN's pick |

The row without TLS 1.3 is `openssl s_server` with http/1.1 alone, and nghttpx with h2, both at TLS
1.1 and 1.2 with P-256 and RSA leaves. A hello that offers TLS 1.3 first lands on 1.2 there. POSTs
stay on HTTP/2 like every other request, since none of these needed webkitty's mode that keeps them
on HTTP/1.1.

It costs memory and it has limits:

- curl's buffers for a connection are 16 KB chunks from a pool of its own: one to send, as many to
  receive as the socket delivers faster than nghttp2 takes them, and up to 4 for a request body.
  The pool keeps up to 640 spares (10 MiB), but never more than were in use at once. nghttp2's
  session and its two 4 KB header tables come on top.
- curl pauses a transfer after its headers until the engine thread takes them. Over HTTP/1.1 a
  paused transfer stops reading its socket. Over HTTP/2 each stream got its 2 MiB window up front,
  so up to 2 MiB can still arrive and wait in curl for the engine thread, and 8 paused loads can hold
  16 MiB at worst. curl hands nghttp2 the data as it comes, so the connection window stays open and
  a paused stream doesn't hold up the others.
- WebKitLegacy runs 8 loads at once across every host, or `WEBKIT_MAX_REQUESTS_TOTAL`, before it
  knows the protocol. Every load to a host shares one HTTP/2 connection, so there the scheduler's 8
  is what limits transfers, not curl's connection limits. HTTP/2 only ever opens fewer sockets than
  HTTP/1.1, so the 20-connection cap and the socket setup stay as they are.
- `WEBKIT_HTTP2=0` selects HTTP/1.1. After `make fetch`, `make deps` checks the pins and patches
  through `deps/inputs.sh` and rebuilds the libraries if they changed.

None of it has run on the console yet.

## TLS edges

Three things that make a site fail here and not in a browser. Each has a switch in `env.txt`, on
unless it says 0 or off, and the system log says which are on when curl starts:

    curl: AIA intermediates on, HSTS on

| switch | what it does |
|---|---|
| `WEBKIT_TLS_AIA` | fetches a server's missing intermediate certificate |
| `WEBKIT_HSTS` | keeps curl's HSTS cache in a file |
| `WEBKIT_MIXED_UPGRADE` | upgrades an http image, audio or video on an https page |

**Missing intermediates.** A server that sends only its own certificate fails with `unable to get
local issuer certificate` (20). Browsers fetch the issuer from the certificate's Authority
Information Access extension. `platform/wiiu/TlsAiaWiiU.cpp` hooks the SSL_CTX's certificate
verification. When the first verification fails with 20, and only then, it fetches the first http
`caIssuers` URL of the certificate that has no issuer and verifies a second time with what came
back among the untrusted certificates. The chain still has to end at a root in the bundle, so a
fetched certificate is checked like any intermediate: its signature, that it's a CA, its dates and
the rest. The original error stays when it doesn't. The fetch is http only, takes DER, PEM or a
PKCS#7 bundle, stops at 64 KiB or 5 seconds, follows at most two redirects and only to http, and
goes up to three hops: when the fetched certificate's own issuer is missing too, it fetches that
one's `caIssuers` URL the same way. Let's Encrypt's current chain needs the second, since the
intermediate's issuer is a root that's only in the bundle as a cross-signed copy served from AIA. A fetched certificate is kept in memory by URL, and a URL that failed is left alone
for five minutes, since every request to that host would wait out the timeout otherwise. The fetch
blocks curl's thread while it runs. The log says what happened:

    tls: fetched intermediate for incomplete-chain.badssl.com
    tls: no intermediate for example.test from http://ca.example/i.der: timed out
    tls: chain for example.test still has no root after 3 fetches

**HSTS.** libcurl's own cache, shared by every request handle. WebSocket streams don't use it. A host that sends
Strict-Transport-Security over a verified https connection gets its http requests made as https
until the entry expires, so a site that redirects every visit saves the round trip and a stripped
redirect can't send the request out in the clear. The page's URL stays http, since curl does the
upgrade below it, and an upgraded request goes over HTTP/1.1 on TLS. There's no preload list. `platform/wiiu/HstsStoreWiiU.cpp` loads
`hsts.txt` from the data folder when the first request starts, and saves it through the SD card
writer when a host is added or an expiry moves by a day, so a request costs no file write and nothing
touches the card on the engine thread. The file holds the newest 512 hosts.
Deleting site data empties it. curl keeps its own list until the app closes, but those hosts stay out of the file
unless they send the header again.

**Mixed content.** WebCore upgrades an http image, audio or video on an https page the way Safari
does, with the page's `UpgradeMixedContentEnabled` setting, which the port now sets itself from
`WEBKIT_MIXED_UPGRADE`. Scripts, stylesheets and frames stay blocked. With the switch off an http
image on an https page is blocked, as it was before. The first ten upgrades and every 25th after
are logged:

    tls: upgraded mixed image #1 to https for example.test

The TLS probe runs the first two against local servers: it mints a root, an intermediate and
leaves with openssl, serves a leaf alone over TLS, serves the intermediate over http, and runs
`tlsedges/client.cpp`, which sets up libcurl the way CurlContext does. It covers what loads (DER,
PEM, PKCS#7, one redirect, a cache hit) and what has to fail: a chain to a root outside the bundle,
a look-alike intermediate with another key, one that isn't a CA, garbage, over 64 KiB, slower than 5
seconds, a redirect to a file, an https AIA URL, a self-signed leaf, a wrong host name. The first case also runs
with the switch off, and fails. For HSTS it learns a host over https, restarts from the file,
and checks the http request goes out as https, that the same request fails with the switch off, and
that the file keeps 512 hosts. `TLSEDGES_PROXY` sends the client's own requests through a proxy, to run it against a real host. Needs libcurl and OpenSSL with headers, openssl and python3, and on
the Mac MacPorts' with `/opt/local/bin` first on PATH.
