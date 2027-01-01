# Network for native apps

`media/BiscottiNet.h`, namespace `Biscotti::Net`, is how a native app checks the network, waits for
it, sets up its own sockets, makes an HTTP GET and finds servers on the local network. It sits on
the classes the player already uses: `CurlFetcher` for the GET, the socket setup in
`SocketSetupWiiU.h`, and `Discovery` for the UDP probe. No curl type or header is part of it.

It's Provisional, as [stability](stability.md) explains: it can change in any 0.x minor. It comes
with the `net` component (see [native apps](native.md)):

```cmake
add_biscotti_core(myapp COMPONENTS app net)
```

## The link

```cpp
#include "BiscottiNet.h"

auto link = Biscotti::Net::link();          // link.up, link.address in host byte order
unsigned waited = 0;
if (!Biscotti::Net::waitUp(15000, &waited)) {
    // still down after 15 s
}
```

`waitUp()` polls every 50 ms. On the console it asks Cafe OS to connect first when the link is
down, since wut starts that at launch and doesn't wait for it. `formatAddress()` gives the dotted
quad. On the Mac `link()` is the first interface that's up and isn't loopback.

## Sockets

An app that opens its own TCP sockets calls `tuneSocket(fd)` before `connect()`:

```cpp
int fd = socket(AF_INET, SOCK_STREAM, 0);
int rcvbuf = Biscotti::Net::tuneSocket(fd);   // the receive buffer the system reports after
// ... connect, read ...
Biscotti::Net::closeSocket(fd);
```

On the console a socket gets 8 KB to receive into, and TCP brings in no more than that a round
trip. `tuneSocket()` sets SO_WINSCALE and SO_TCPSACK, then SO_RCVBUF 128 KB, and reads the result
back. The window scale option goes out on the SYN, so it has to be before `connect()`. A size the
library refuses is stepped down, and the size that took caps later sockets.

- `NET_TUNE=0` in `env.txt`, or `setTuning(false)`, leaves the socket on the system's buffer. That's
  the switch for comparing throughput.
- The first socket logs a line like `net: socket tuning on, SO_WINSCALE took, SO_TCPSACK took,
  SO_RCVBUF 131072 took, receive buffer 131072`, and another line only when how it goes changes.
- Close with `closeSocket()`: it keeps the open count right, and `openSockets()` reads it. The
  count is the console's; on the Mac it stays 0.

### The socket budget

A process gets about 32 sockets, and wut's `poll` and `select` refuse any past the 32nd. The
engine logs `sockets: <n> open, the most so far` each time the count passes its old high. What uses
them in this API:

- `tuneSocket()` counts one until `closeSocket()`.
- A `get()` that opens a connection leaves it idle on its thread's handle when it returns (see
  Connections and the pool), so an idle connection holds a socket. Each thread's handle keeps up to
  six idle connections, and the calls running at once each hold one more.
- A `discover()` run uses one UDP socket for the run. It isn't in the count.
- A player's fetcher and an HLS stream keep sockets open between requests. An app with both leaves
  room for them.

The 128 KB buffers come from the socket library's default pool. 256 KB needs the player's own
pool (`PLAYER_SOCKET_MEMORY`, see the env switches), which `tuneSocket()` takes when it's set.

## GET

```cpp
Biscotti::Net::GetOptions options;
options.headers = { "Accept: application/json" };
options.timeoutSeconds = 30;
std::atomic<bool> cancel { false };       // another thread sets it to stop the call

auto result = Biscotti::Net::get("http://192.168.1.20:8096/System/Info/Public", options, cancel);
if (result.ok()) {
    // result.status, result.body, result.bytes
}
```

- It follows up to five redirects, accepts gzip and brotli, and uses HTTP/1.1.
- `onBody` gets each piece as it arrives in place of `result.body`, and returning false stops the
  call with the error `stopped by the body callback`. `onHeader` gets each header line of the
  answer without its line end.
- `connectSeconds` (10), `stallSeconds` (15, no bytes at all), `timeoutSeconds` (0, none) and
  `maxBody` (0, none) bound a call. A call that hits one has its status and an `error`, so `ok()`
  is false, and `body` is empty.
- `cancel` is checked about once a second while a transfer is waiting for bytes, so a stop takes up
  to a second to land. `result.cancelled` says it did.
- `https` needs `caFile`, a PEM bundle. libcurl has none of its own on the console. The player's is
  `/vol/content/ca-bundle.crt` in an app that ships one in its content folder.
- `connectMs`, `tlsMs`, `firstByteMs` and `totalMs` are from the start of the call; `tlsMs` is 0 for http. `receiveBuffer` is what
  the connection's socket reports.

### Connections and the pool

Each thread's `get()` calls keep their connections on that thread's handle, and a connection a call
leaves idle is the next call's on the same thread. `result.newConnection` says which a call got, and
a reused connection has `connectMs` and `tlsMs` of 0. The pool holds the TLS sessions every thread
shares, so a new connection to a host resumes a session another thread made. A thread's handle that sits idle for 30
seconds is dropped; connections the host closes in the meantime are dropped too.

- `NET_POOL=0` in `env.txt`, or `Media::CurlFetcher::setPoolEnabled(false)`, stops the threads
  sharing TLS sessions, so every new connection makes a full handshake. It's the switch for comparing handshakes.
- Another fetcher takes part in the pool by setting `Media::CurlFetcher::Options::pool`. The
  player's fetchers don't.

### The console's proxy

`consoleProxy()` in `ConsoleProxy.h` returns what the console's network settings say: `enabled`,
`host` and `port`, read once on the first call. `usable()` is true with it on and a host and a
port set, and `url()` is `http://host:port` or empty. Only the host and port are read; the settings'
user name and password aren't used. On the Mac it's off, and `setConsoleProxySource()` gives a
test something else.

A `get()` with no `GetOptions::proxy` goes through the console's proxy when it's usable, and
`result.proxy` says so. Addresses on this machine and the local network (`localhost`, 127/8, 10/8,
172.16/12, 192.168/16, 169.254/16 and `.local` names) go direct, since the proxy has no route to
them. A `proxy` the caller set wins, and `Media::CurlFetcher::Options::consoleProxy = false` leaves
the console's out for one fetcher. `Media::CurlFetcher` follows the same rule, so an app's own
fetchers (Biscotti Web's search suggestions, site icons and ad lists) follow the console's proxy
without setting anything. The engine's own page loads aren't part of this.

- `NET_PROXY=0` in `env.txt`, or `Media::CurlFetcher::setConsoleProxyEnabled(false)`, sends every
  request direct.

## Redirects

`Media::CurlFetcher` follows up to five redirects. A redirect to another scheme, host or port drops
the request's own headers (`Options::headers`) except the plain ones: `Accept`, `Accept-Language`,
`Accept-Encoding`, `User-Agent`, `Range`, `Cache-Control` and `Pragma`. A token header such as
`X-Emby-Token` never reaches the second host. A redirect that stays on the same origin keeps the
list, and once a chain has left the origin the list stays trimmed. A log line says when it happened.

- `NET_REDIRECT_HEADERS=0` in `env.txt`, or `Media::CurlFetcher::setRedirectHeadersTrimmed(false)`,
  sends the whole list on every hop again.

## Discovery

```cpp
Biscotti::Discovery::Request request;
request.port = 7359;
request.probe = "who is Jellyfin?";
request.timeoutMs = 3000;
auto result = Biscotti::Net::discover(request, cancel);
for (auto& found : result.found) {
    // found.address, found.port, found.data, found.elapsedMs
}
```

It sends the probe to 255.255.255.255 and the subnet's broadcast address from one socket, every
`intervalMs` until `timeoutMs`, and returns each answer once. It blocks the calling thread, so an
app with a frame loop runs it on a thread. See `Discovery.h` for the limits: a probe up to 256
bytes, an answer up to 1024, 32 answers, timeouts from 500 ms to 15 s. `error` is `network` when
the link is down, `socket`, or `timeout` when nothing answered.

## Trusting a private root

`Biscotti::initialize` reads every `*.pem` file directly in `<data folder>/trust/` and passes each
one to `Biscotti::addTrustRoots`, so a server with a certificate from a private CA, or a self-signed
one, loads once the root is in the folder. For an app the data folder is `sd:/wiiu/<app>/data`, so a
file goes in `sd:/wiiu/<app>/data/trust/`. The rules:

- The name ends in `.pem`, in any case. A name that starts with a dot, a folder, and anything in a
  folder below don't count.
- A file holds one or more PEM certificates, and every one has to parse. A file that doesn't, has
  none, or is over 1 MiB gets one `trust: skipped` line and is left out; the others still go in.
- Files are read in name order, 32 at most.
- The engine's own roots stay. The folder's roots go in beside them in the profile's `trust-roots.crt`.
- No folder is the normal case and logs nothing but the step line.
- `BISCOTTI_TRUST_DIR=0` in `env.txt` leaves the folder unread.

A root is for HTTPS from every View and from `trustRootsFile()` users, so only put in one you trust.

## Languages

The engine's page loads send `Accept-Language` from one list, and `navigator.language` and
`navigator.languages` read the first tag of the same list, so a page and its server see the same
pick. `Biscotti::setLanguages(tags)` in `BiscottiBrowsing.h` sets it, the most wanted first. An app
that never calls it sends `Accept-Language: en-US`: the list comes from the C library's locale.
newlib starts every app at `C.UTF-8`, and the engine cuts the name at `.` and maps `C` to `en-US`.
Call it after `Biscotti::initialize` and
before the first load.

A server can refuse a tag it doesn't know, or answer it badly without saying so. Twitch's GraphQL,
measured: a list that holds one tag it doesn't know (`C`, `xx`, `xx, en`, `en-US, en, xx`) gets
empty shelf titles back, and so does a request with no header or an empty one. Real tags get
localized titles and recommendations. So an app that targets one site:

- sends tags from a fixed table of ones that site is known to take, picked by the console's
  language and region, and never builds a tag from raw settings,
- falls back to `en-US, en` for every language and region the table doesn't have, an unread
  setting included,
- logs the list it set once at start, so a log shows what the server got.

TwitchU's table, in `wiiu/TwitchU/src/Languages.h`, is the worked example. Every tag in it came back
with localized titles when I measured it against the site:

| Console region | Language | Tags |
|---|---|---|
| US | English | `en-US, en` |
| US | Spanish | `es-MX, es` |
| US | Portuguese | `pt-BR, pt` |
| US | French | `fr-CA, fr` |
| JP | Japanese | `ja-JP, ja` |
| EU | English | `en-GB, en` |
| EU | French, German, Spanish, Italian, Dutch, Portuguese, Russian, Chinese, Korean | the plain tag alone (`fr`, `de`, ...) |
| anything else | | `en-US, en` |

Biscotti Web is the other pattern, a browser that has no one site to match: `acceptLanguages` in
`wiiu/BiscottiWeb/src/Settings.cpp` sends language and region (`en-US, en`, `ja-JP, ja`) for US and JP
consoles and the plain language elsewhere, from the console's own settings.

## Log lines

| Line | Means |
|---|---|
| `net: link up in <ms> ms, <address>` | `waitUp()` found the link up |
| `net: link still down after <ms> ms` | `waitUp()` timed out |
| `net: socket tuning on, <what each option did>, receive buffer <bytes>` | `tuneSocket()`; on a pass the buffer reads 128 KB or more |
| `net: get socket tuning on, <options>, receive buffer <bytes>` | the first new connection `get()` made, and when it changes |
| `net: discover <step>` | a discovery run's own steps |
| `trust: <n> root(s) from <file>, with the engine's in <path>` | a file in `trust/` went in |
| `trust: skipped <file>: <why>` | a file in `trust/` didn't, and the others carried on |
| `trust...` then `<n> of <m> files in <folder>` | the launch step: how many of the `.pem` files went in, or `no <folder>` |
| `net: pool on, fetchers share TLS sessions` | the first request through the pool |
| `net: console proxy <url> applied to fetches that set none` | the first request that went through the console's proxy |

Addresses are logged. Headers, bodies and URLs are not.

## netdemo

`samples/netdemo` waits for the network, then makes one GET if `NETDEMO_URL` is in its `env.txt`
and sends one probe if `NETDEMO_DISCOVER_PORT` is. It logs:

```
netdemo: net up in <ms>
netdemo: get <status> <bytes> <ms>
netdemo: rcvbuf <bytes>
netdemo: tuning on, <what each option did>
netdemo: rate <n> KB/s
netdemo: pass
```

`get` is the status, the body bytes and the milliseconds. With no `NETDEMO_URL` it logs `netdemo:
no NETDEMO_URL, network state only` and passes. Both screens go green on a pass, red on a fail.
Run it with `NET_TUNE=0` and `NET_TUNE` unset against the same URL to compare the `rate` lines.

## What only the console shows

- How long the network takes to come up from a cold launch.
- A GET against a host on the LAN and the receive buffer the library reports.
- Throughput with the tuning on and off.
- How many sockets a real app has open at once.
- Whether reused connections and the pool's resumed TLS sessions hold up on the console's TLS.
- A request through a real proxy from the console's own network settings.
