# Test apps: browsertest, tlstest and redditprobe

## redditprobe

What Reddit's public feeds, comment trees and video playlists look like to the engine's network
stack, run on the console. It needs no input: it runs by itself in about 3 minutes, draws the
progress and then a summary on the TV and the GamePad, and waits for HOME. It uses libcurl the way
the engine does: Safari's TLS hello, HTTP/2, the engine's User-Agent, the page-socket setup and
the CA bundle, with no cookie jar, no sign-in and no token. `sd:/wiiu/redditprobe/env.txt`
(read only, one `KEY=VALUE` to a line) can set `WEBKIT_TLS_HELLO=off` or `WEBKIT_HTTP2=0` for a
run.

Each request starts at least 1.5 s after the one before ended, there are at most 80, and the
first 429 ends the run after logging `retry-after` and the `x-ratelimit-*` headers. The steps:

- feeds: `hot.json` of r/videos and r/pics, the `.rss` of r/wiiu, `hot.json` of r/AskReddit and
  `top.json` of r/pics
- video, for up to 3 Reddit-hosted videos from the feeds (never `over_18` or spoiler posts): the
  HLS master, the first video playlist and every audio playlist, the DASH MPD, and the first
  64 KiB of the fallback file, of the first video and audio segments and of the MPD's files
- comments: a text post and a video post with `limit=500`, then one `more` stub through
  `/api/morechildren.json` and through the parent comment's permalink
- images: the preview sizes of a gallery post and an image post, and the first 4 KiB of a preview
  and of the source
- cors: `OPTIONS` with `Origin: http://localhost` against the `.json`, a playlist and a segment,
  and a GET with that Origin against each of those and an image

Everything is written under `sd:/wiiu/redditprobe/` and nowhere else on the card. `results.txt`
starts with one verdict line per question (HLS segment type, separate audio rendition, DASH files
fragmented, CORS for `.json`, playlists, segments and images, anonymous `morechildren`, rate-limit
headers) and then has one line per request. `urls.txt` has the playable URLs found. `raw/` has
each body, cut at 2 MiB, as `NN-step.ext`, and its headers as `NN-step.hdr` with `Set-Cookie`,
`Authorization`, Reddit's session ids and anything token-looking taken out.

    make redditprobe
    sd:/wiiu/apps/redditprobe.wuhb
    sd:/wiiu/redditprobe/results.txt
    make redditprobe-test    the JSON, playlist, segment, header, cookie, RSS, morechildren and scrubber checks, on the Mac

The Mac test runs `Analysis.cpp` over fixtures written from the formats, none of them captured:
a listing with a video, a gallery, a text post and a crosspost, a comment tree with
`replies` as a listing, `""`, null and missing and three `more` stubs, an HLS master with an audio
group and one without, TS and fMP4 media playlists, an MPD with a `SegmentTemplate`, segment
bytes, and headers carrying cookies and tokens.

### redditprobe2

Which request headers and cookies make Reddit's `.json` feeds answer, and what its `.rss` feeds and
their rate limit look like. It is the same code built as its own app (`make redditprobe` builds
both), runs by itself in about 4 minutes, takes no input, and writes under `sd:/wiiu/redditprobe2/` with the same
`env.txt`, `results.txt` and `raw/` layout. Each request starts at least 1.5 s after the one before
ended, there are at most 60, and the first 429 ends the run.

- variants: `hot.json?limit=5` of r/wiiu and r/videos, each sent as the first run sent it (A), with
  the headers WebCore sends for a top-level load (B: the document Accept, Sec-Fetch-Dest document,
  Mode navigate, Site none), with the headers a page's `fetch` sends (C: Accept `*/*`, Referer,
  Origin, Sec-Fetch-Mode cors), with Accept `application/json` alone (G), and B with
  Upgrade-Insecure-Requests and Cache-Control max-age=0 (H, r/wiiu only). Then one load of
  `https://www.reddit.com/` to collect cookies, and B with those cookies (D) and with a Referer as
  well (E). Last, `old.reddit.com` and `r/wiiu/.json` and `r/wiiu/new/.json`, each as B and as B with
  cookies and a Referer (F)
- feeds: the `.rss` of r/wiiu, its `top/.rss?t=day`, the comment feed of a post from the first feed,
  `/search.rss?q=wii+u` and `.rss?limit=100`. A feed whose headers say no requests are left waits for
  the reset before the next one, as long as that fits in the run
- rate: `/r/wiiu/.rss` four times, then 2 s, 12 s and 45 s after the one before ended

Cookies are kept in memory for the run. The log has their names and flags, never a value, and no
file has a `Set-Cookie` or `Cookie` value. `results.txt` starts with three lines: which variants
returned a JSON listing, how many feeds answered and whether their entries carry post text and
media links, and the rate-limit readings. Then each request has a line with its status, size,
whether the body starts with `{`, the `Set-Cookie` names, `x-ratelimit-*`, `retry-after`, `server` and
the request headers curl sent. `raw/` keeps the bodies that answered (cut at 2 MiB) and the
scrubbed headers of every request.

    sd:/wiiu/apps/redditprobe2.wuhb
    sd:/wiiu/redditprobe2/results.txt

### redditprobe3

What RedditU's fetcher meets after its seed visit, step by step, and what the video and image hosts answer to
different headers. Same code as the other two, its own app (`make redditprobe` builds all three), about a
minute, no input. It writes under `sd:/wiiu/redditprobe3/` with the same `env.txt`, `results.txt` and `raw/`
layout. Each request starts at least 1.5 s after the one before ended, there are at most 80, and the first 429
ends the run.

- seed: one load of `https://old.reddit.com/`, whose cookies the in-memory jar keeps. The body is not saved
- listings: `r/wiiu/.json`, `r/wiiu/new/.json` and `top/.json?t=day`, each as a page load with the cookies and
  a Referer
- thread: the comments of a post with 50 to 1,500 comments, then its first `more` stub through
  `/api/morechildren.json` as a GET with `api_type`, `link_id` and `children`, as a GET without `api_type`,
  as a form POST, and as a GET without `link_id`. Then the anonymous `/api/me.json`, to see whether a modhash
  is there
- video: the HLS master of a Reddit-hosted video with no Referer (bare), with a Referer, as a cross-origin
  fetch (Referer and Origin) and as a document load. Then the first video and audio playlists, the first
  segments (the video one bare and with Origin) and the progressive MP4. The log says whether audio is a
  separate rendition
- images: `i.redd.it` and `preview.redd.it` with and without the Reddit Referer, the preview with its signature
  taken off, and the smallest preview

Cookies stay in memory. The log has their names, never a value, and signed query values are cut down to their
names. `results.txt` starts with eight verdict lines, one per step, and "not run" for a step that didn't.

    sd:/wiiu/apps/redditprobe3.wuhb
    sd:/wiiu/redditprobe3/results.txt

## browsertest

Checks of what a browser gets from the engine, run on the console. It loads one test page after
another from its content folder, drives each through the engine's API, and logs every check as PASS
or FAIL to `sd:/wiiu/browsertest/results.txt` and the system log. What a page painted goes to
`sd:/wiiu/browsertest/shots/<test>-<name>.png` where a check wants it looked at. Both screens show
the log. results.txt closes before the summary line goes out, and the engine shuts down right after
it. When the main loop or the engine stops for three seconds, a watchdog puts every thread's state
and call stack in the system log and `sd:/wiiu/browsertest/watchdog.txt`.

    sd:/wiiu/apps/browsertest.wuhb

`sd:/wiiu/browsertest/env.txt` sets environment variables before the engine starts, for the engine's
switches, the way webtest's does. One `KEY=VALUE` to a line, split at the first `=`, so a value can
hold more. Blank lines and lines starting with `#` are skipped, and so is a line with no `=`. A line
here replaces a variable the app already set. The log names each key it set and never the value.
This one turns Safari's TLS hello and HTTP/2 off for a run:

    WEBKIT_TLS_HELLO=off
    WEBKIT_HTTP2=0

`make browsertest-env-test` runs the parser's test on the Mac.

Each part of the engine has its checks in a file of its own under `browsertest/checks`, which says
what it checks and registers them to run in order, and the ones that need the network run last. The
test pages are in `browsertest/tests`. A page reports back through the console, and where an element
sits with a `rect` line from `common.js`.

## tlstest

The engine's TLS ClientHello carries what Safari 26.6.1's does on macOS, unless `env.txt` has
`WEBKIT_TLS_HELLO=off` (or `0`). `port/Source/WebCore/platform/wiiu/TlsHelloShape.h` does it to each new SSL context
in curl's SSL_CTX callback: Safari's 20 cipher suites in its order, the three 3DES ones included,
X25519, P-256, P-384 and P-521 with a key share for X25519 only, Safari's signature algorithms with
0805 twice and SHA-1 last, status_request, signed_certificate_timestamp, zlib certificate
compression, padding when the hello would be 256 to 511 bytes, and no encrypt_then_mac or
post_handshake_auth. SHA-1 is only offered: a server that signs with it still gets refused. With
the switch off the hello is the engine's own. The 3DES suites and compress_certificate
need OpenSSL built with `enable-weak-ssl-ciphers` and `zlib`, which deps/build.sh does.

`tlstest/` checks the hello on the Mac, no console needed. `hello.c` sets up a context the way curl
8.22 does, applies the same header with `--safari` and connects. `listen.py` takes the connection on
127.0.0.1 and keeps the raw hello. `ja4.py` prints its ciphers and extensions, compares each field
with Safari's and works out the JA4, and `ja4.py --raw <JA4_r>` gives the JA4 of a raw string.
`run.sh` does all of it: the engine's hello and the shaped one, each to a short and a 251-character
server name, then the shaped one with h2 in ALPN. It needs a native build of the same OpenSSL with
the same two options:

    ./Configure darwin64-arm64-cc no-shared no-tests enable-weak-ssl-ciphers zlib --prefix=<dir>
    make build_libs install_dev
    tlstest/run.sh <dir>

| hello | JA4 |
|---|---|
| engine's own, `WEBKIT_TLS_HELLO=off` | t13d1712h1_5b57614c22b0_29b0efe7d30e |
| shaped, short name, padded | t13d2014h1_a09f3c656075_e42f34c56612 |
| shaped, long name | t13d2013h1_a09f3c656075_7f0f34a4126d |
| shaped, h2 offered, the default | t13d2014h2_a09f3c656075_e42f34c56612 |

The first is the JA4 the console's own hello gets. Safari's to a short name is
t13d2014h2_a09f3c656075_e42f34c56612. With `WEBKIT_HTTP2=0` ALPN offers http/1.1 alone and the
first part says h1. What still differs, none of it seen by JA4: no GREASE anywhere,
OpenSSL's own extension order, ec_point_formats offering 0, 1 and 2 where Safari offers 0, and
supported_versions with TLS 1.3 and 1.2 only, since the engine's floor stays at 1.2 where Safari
also offers 1.1 and 1.0. OpenSSL has no public call for the first three.

`tlstest/trim-check.sh` (`make openssl-trim-test`) builds that OpenSSL twice, as deps/build.sh
configures it and again with `deps/openssl-cuts.txt`, runs `run.sh` on both and fails unless the
shaped hellos read the same and all three match Safari's JA4. Then the cut build's shaped hello
has to finish a verified TLS 1.2 and 1.3 handshake with an RSA and an ECDSA `openssl s_server` on
127.0.0.1. The cuts change the engine's own hello only: the ffdhe groups and the DSA and ML-DSA
signature algorithms go, which is the JA4 in the table.
