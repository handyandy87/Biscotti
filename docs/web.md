# The web platform

## window.wiiu

A page whose origin the app names in `View::setPlayer` or `View::setBridgeOrigins` gets
`window.wiiu`, and no other page does, except that a View with a videoplayer driver gives every page a
`window.wiiu` with `videoplayer` alone (see below). Besides the player (below) and discovery (when
the app allows it) it has:

| member | what |
|---|---|
| `version` | `{major, minor, patch}`, and `String(wiiu.version)` is `"1.27.0"` |
| `capabilities` | what this build and the app give the page, frozen |
| `has(name)` | whether capabilities has name on, with a dot for a member of a group: `has("player.seek")` |
| `foreground` | false while the page is hidden, which the app does with `Tab::setVisible(false)` when ProcUI releases the foreground for the HOME menu |
| `exit()` | asks the app to leave for the Wii U Menu, through `ViewClient::exitRequested`; only there when the app sets that |
| `app` | the app around the page, as a TV app framework gives it; see window.wiiu.app below |
| `cookies` | `clearHost(host)`, `signInAllowed()` and `sealed`, for a page that signs in on another site and has to sign out of it; only there when the app calls `View::setCookieControl(true)` (`sdk/window-wiiu.md`) |
| `chat` | the app's own chat screen on the GamePad; see window.wiiu.chat below |
| `trailer` | YouTube trailers the app resolves for the page's own `<video>`; see window.wiiu.trailer below |

A page also gets a `wiiuforeground` event on `window` each time `document.hidden` changes, with
`detail.foreground`, after `visibilitychange`. `window.close()` isn't the exit: WebKit lets a script
close only a window it opened or one with a single history entry.

`BridgeVersion.h` holds the number. major goes up when a member goes away, or takes, does or
answers something different, so a page written for the last one could break. minor goes up when
something's added that a page can check for: a member, an event, a state, a capability name. patch
goes up for a fix to how something already there behaves, with nothing a page reads changed in
shape. The parts after the one that goes up go back to 0. 1.0.0 is the player as it's described
below without `ad`, plus these three. 1.1.0 adds `player.ad`, its "ad" event and the `player.ads`
capability. 1.2.0 adds `window.wiiu.discovery` and the `discovery` capability. 1.3.0 adds `foreground`, the
`wiiuforeground` event, `exit()` and the `exit` capability. 1.4.0 adds `window.wiiu.connect` and the `connect`
capability. 1.5.0 adds `window.wiiu.sound` and the `sound` capability. 1.6.0 takes `connect` to its own
version 2: `like()`, `devices` and `liked` come in and `volume()` goes. Only the pages an app names as its own
get `connect`, so this one counts as minor. 1.7.0 adds `window.wiiu.idle`
and the `idle` capability. 1.8.0 adds `window.wiiu.videoplayer`, the `wiiu_videoplayer_end`
event and the `videoplayer` capability. 1.9.0 adds `window.wiiu.input`, the `input` capability, and a
target, a channel and `speakers()` on `window.wiiu.sound`, which is version 2. 1.10.0 adds `window.wiiu.gamepad`, `gamepad.sticks` and `gamepad.events`.
1.11.0 takes `connect` to version 4: the catalog, playContext and addToQueue commands, the queue, transfer,
sleep timer and pairing code commands, and the "elsewhere", "sleep" and "pairingCode" events. 1.12.0 adds `player.reconnecting`. 1.13.0 adds `player.caption`,
its "caption" event and the `player.captions` capability. 1.14.0 adds `window.wiiu.app`, its
`wiiususpend` and `wiiuresume` events and the `app` capability. 1.15.0 adds `window.wiiu.cookies` and the
`cookies` capability. 1.16.0 adds `window.wiiu.chat`, its `wiiuchatcompose` event and the `chat`
capability. 1.17.0 takes `chat` to version 2 with `messages()`. 1.18.0 takes it to version 3 with
`emotes()`, and chat version 4 adds `avatar` to `update()` and version 5 adds `title` and `uptime` to `update()` and `badgeUrls` to `messages()`, neither moving `window.wiiu` off 1.18.0.
1.19.0 adds `window.wiiu.wake` and the `wake` capability. 1.20.0 adds `window.wiiu.trailer`, its
`wiiutrailer` event and the `trailer` capability. 1.21.0 takes `connect` to version 5 with the
"commandFailed" event. 1.22.0 adds the `playbackRate` capability. 1.23.0 adds the `matroska`
capability. 1.24.0 adds `window.wiiu.community` and the `community` capability. 1.25.0 takes
`community` to version 2 with `open` and the extras on `post`. 1.26.0 takes it to version 3 with
`thumbnail`, `bodyMemo`, `stamps`, `feeling` and `searchKeys` on `post`. 1.27.0 takes it to version 4
with `pending` and the `wiiucommunitypending` event.

| capability | what |
|---|---|
| `player` | false without `window.wiiu.player`, otherwise what `Player::features()` says: |
| `player.live`, `player.vod` | it plays live streams, and on-demand ones (VODs, EVENT playlists, files) |
| `player.seek` | `seek()` moves an on-demand stream |
| `player.quality` | `qualities` lists the variants and `setQuality()` picks one |
| `player.ads` | `ad` says when a stitched ad plays, and "ad" goes to `onevent` when it changes |
| `player.captions` | `caption` has the stream's 608 captions, and "caption" goes to `onevent` when it changes |
| `keyboard` | the app brings up a keyboard when a text field takes focus (`ViewClient::textFieldFocused`) |
| `gamepad` | false unless the app hands the page one of these (`View::setInput`): |
| `gamepad.touch`, `gamepad.buttons` | the GamePad's touches as pointer events, its buttons as keys |
| `gamepad.sticks` | the sticks scroll the page or send keys, from the app's table |
| `gamepad.events` | `window.wiiu.gamepad` is there |
| `storage` | false with none of these: |
| `storage.cookies`, `storage.localStorage`, `storage.indexedDB` | on in this build and turned on for the page |
| `storage.persistent` | kept across starts, in the app's data folder; false when the cookie jar fell back to memory, asked as each page loads |
| `mappedHosts` | the hosts the app sent elsewhere with `mapHost`, `[]` for none |
| `video`, `mediaSource`, `webAudio` | `<video>`, Media Source Extensions and Web Audio, in the build but playing nothing yet (see Media elements and Web Audio) |
| `playbackRate` | false when `<video>` and `<audio>` play every rate at 1, otherwise `{min, max}`: the slowest and fastest `playbackRate` the app's players play, 0.5 and 2. A media's own cap can be lower, and the element reads the rate it plays back |
| `compositing` | the page draws on the GPU, CSS animations and transitions included |
| `discovery` | false without `window.wiiu.discovery`, otherwise `{version, protocols, ports}`: the service's own version, `["udp", "udp-json"]`, and the ports the app lets the page probe |
| `exit` | the app answers `exit()` |
| `connect` | false without `window.wiiu.connect`, otherwise `{version, commands}`: the object's own version and the command names it takes |
| `sound` | false without `window.wiiu.sound`, otherwise `{version, names}`: the object's own version and the sound names `play()` takes |
| `input` | false without `window.wiiu.input`, otherwise `{version, rumble, speaker, patterns}`: the object's own version, whether a remote that rumbles and one with a speaker were connected as the page loaded, and the pattern names `rumble()` takes |
| `idle` | false without `window.wiiu.idle`, otherwise `{version}`: the object's own version |
| `chat` | false without `window.wiiu.chat`, otherwise `{version}` |
| `wake` | false without `window.wiiu.wake`, otherwise `{version}` |
| `trailer` | false without `window.wiiu.trailer`, otherwise `{version}` |
| `community` | false without `window.wiiu.community`, otherwise `{version}` |
| `app` | false without `window.wiiu.app`, otherwise `{version, exit, address, keys}`: the object's own version, whether `app.exit()` is there, whether `app.address` reads the console's, and `true` for the key map |
| `videoplayer` | false without `window.wiiu.videoplayer`, otherwise `{version}`: the object's own version |
| `cookies` | false without `window.wiiu.cookies`, otherwise `{version, sealed}`: the object's own version and whether the cookie jar is sealed (`WEBKIT_COOKIE_JAR_SEAL=1` and on the card). `storage.cookies` is apart from it |

`has()` is true for a flag that's on, a group that's there and a list with something in it, and
false for a name it doesn't know, so a page written for a newer engine can ask about a capability
an older one never heard of:

    if (window.wiiu && window.wiiu.has && window.wiiu.has("player.seek"))
        showSeekBar();

Every value comes from what's there when the page's window gets made: the build's `ENABLE_`
flags, WebCore's settings for the page, the player the app gave the View, and what the app told
it. The engine puts one line in the system log for each page that gets it,
`window.wiiu 1.27.0 for <origin>: <capabilities as JSON>`. `WEBKIT_BRIDGE_CAPABILITIES=0` in the
environment leaves version, capabilities and has() out, so `window.wiiu` has only the player, and
a page without the player gets no `window.wiiu`.
`make bridge-test` checks the JSON on the Mac, `make lifecycle-test` runs the foreground and exit
script against a stand-in page, `make app-test` does the same for `window.wiiu.app`, `make chat-bridge-test` for `window.wiiu.chat`, `make wake-bridge-test` for `window.wiiu.wake`, `make community-bridge-test` for `window.wiiu.community`, `make videomode-test` runs the videoplayer script against a stand-in
for the app's native function, and browsertest's bridge and lifecycle checks read all of it from a
page on the console.

### window.wiiu.sound

The console browser's UI sounds, for a page whose app plays them (`View::setSounds`). An app with
the sounds off, or with no browser archive to read them from, doesn't set it and the page gets
`"sound": false`.

| member | what |
|---|---|
| `names` | the names `play()` takes, frozen |
| `play(name)` | plays one, true when it started; false for a name it doesn't know, while muted, during the HOME release or inside the same sound's short rest |
| `play(name, {target, channel})` | the same, to `target` `"tv"`, `"remote"` or `"both"`, and `channel` 0 to 3 or left out for the remote holding the pointer; with no remote speaker on, the TV plays it instead, and an app with no remote speakers plays `"tv"` only |
| `speakers()` | the channels whose remote speaker is on now, like `[0, 2]`, frozen |
| `mute(on)` | `mute()` or `mute(true)` stops the app's own tap and key sounds for this page, `mute(false)` lets them play again; the next page starts unmuted |

The names are `touchOn`, `cancel`, `decide`, `button`, `select`, `enter`, `back`, `scrollTick`,
`scrollEnd`, `error`, `check`, `finish`, `favoriteSet`, `favoriteUnset`, `next`, `previous`,
`tab`, `close`, `waiting`, `keyboardOpen`, `keyboardOk` and `keyboardCancel`; [ui-sounds.md](ui-sounds.md)
has the event behind each one and when to use it. `touchOn` has no event, so it plays nothing. A page that draws a control the
engine can't see as one, like a canvas button, plays `decide` itself, and a page with sounds of its
own calls `mute()`. `make bridge-test` checks the script's shape on the Mac and browsertest's sound
check plays through it on the console.

A page's first `"remote"` or `"both"` turns the speakers on, which takes a moment, so that first
sound can still come from the TV. `PageSounds` routes these through `AppSounds::play(name, route)`.

### window.wiiu.input

The Wii Remotes and Pro Controllers, for a page whose app hands the View its remotes
(`View::setRemotes`, with `PageRemotes<WiimoteInput>` from present/PageRemotes.h).

| member | what |
|---|---|
| `remotes()` | the remotes connected now, each `{channel, kind, battery, charging, rumble, speaker}`, frozen; `kind` is `"remote"`, `"nunchuk"`, `"classic"` or `"pro"`, `battery` 0 to 4 or null, `speaker` whether it has one the app can play to |
| `rumble({channel, pattern})` | one of `patterns` on a remote, true when the motor took it |
| `rumble({channel, on, off, count})` | `count` pulses (default 1) of `on` then `off` milliseconds |
| `patterns` | `"hover"`, `"select"`, `"connect"` and `"error"`, frozen |

`channel` is 0 to 3, or left out for the remote holding the pointer. Every pulse goes through
WiimoteRumble's gate, so `on` stops at 200 ms, `off` at 500 ms and `count` at 4, and the motors stop
at HOME. `has("input.rumble")` says a remote that rumbles was there as the page loaded; `remotes()`
asks again each call. `make bridge-test` runs the script against stand-ins on the Mac.

    if (window.wiiu && window.wiiu.has && window.wiiu.has("input.rumble"))
        window.wiiu.input.rumble({ pattern: "select" });
### window.wiiu.idle

The app's screensaver, for a page whose app has one (`View::setIdle`). Without it the page gets
`"idle": false`.

| member | what |
|---|---|
| `version` | 1 |
| `state` | `"active"`, or `"screensaver"` while the screensaver is up |
| `keepAwake(on)` | `keepAwake()` or `keepAwake(true)` holds the screensaver off, `keepAwake(false)` lets go |
| `setCard(card)` | `{title, artist, album, artUrl}` for the card the app's screensaver shows; a missing field is `""`, the text is cut to 256 characters and `artUrl` to 1024 |
| `onchange` | the page's function, called with the new state when the screensaver comes on or goes |

The object is sealed and only `onchange` can be set. Each change also goes to `window` as a
`wiiuidle` event with `detail.state`, after `onchange`, and it still goes when `onchange` throws.

The app's idle manager caps a hold at 30 minutes past when the screensaver would have come on, and
a hold never ends a screensaver that's already up. A new card never wakes the screen: while the
screensaver is up it fades over to the new one in place. `WEBKIT_IDLE=0` in the environment leaves
`window.wiiu.idle` out whatever the app says. `make bridge-test` runs the script against a
stand-in page on the Mac.

### window.wiiu.app

The app around the page: suspend and resume, exit, the console's address and the TV key map, in the
shape a webOS or Tizen page looks for them. Every page that gets `window.wiiu` has it.

| member | what |
|---|---|
| `version` | 1 |
| `state` | `"running"`, or `"suspended"` while the HOME menu has the app |
| `onsuspend` | the page's function, called as the HOME menu takes the app |
| `onresume` | the page's function, called when the app comes back from it |
| `exit()` | the same call as `window.wiiu.exit()`; only there when the app takes it |
| `address` | the console's IPv4 address as dotted text, read each time, for LAN features; `""` with no link |
| `keys` | `{name: keyCode}` for the keys below, frozen |

The object is sealed and only `onsuspend` and `onresume` can be set. Suspend and resume follow
`visibilitychange`, which the app fires with `Tab::setVisible` on ProcUI's release and acquire, the
same as `foreground`. Each also goes to `window` as a `wiiususpend` or `wiiuresume` event after the
handler, and still goes when the handler throws. The engine thread takes the release from a queue,
so a page's suspend can come once the HOME menu is up, or right before its resume on the way back.
Save what matters as it changes, not in `onsuspend`. A page that loads while the app is hidden
starts `"suspended"` and gets only the resume.

`exit()` does what `window.wiiu.exit()` does: the app hears it through `ViewClient::exitRequested`
and leaves for the Wii U Menu from its own loop. B on a page is Escape, as it always was; the app
decides what Back does, and nothing here changes that.

The key map is what the GamePad and the remotes can send, with the codes webOS and Tizen TVs use:

| key | keyCode | GamePad, framework default |
|---|---|---|
| `MediaPlayPause` | 415 | none, + is ContextMenu |
| `MediaRewind` | 412 | none, L is PageUp |
| `MediaFastForward` | 417 | none, R is PageDown |
| `ColorF0Red` | 403 | X |
| `ColorF1Green` | 404 | Y |
| `ColorF2Yellow` | 405 | left stick press |
| `ColorF3Blue` | 406 | right stick press |
| `Info` | 457 | - |
| `ChannelUp` | 427 | none |
| `ChannelDown` | 428 | none |

Apps move these: TwitchU and Litefin put the media keys on +, L and R, and Litefin the channel keys
on ZR and ZL. A remote's buttons stand for GamePad buttons (+ and -, and on the Classic and Pro
Controller X, Y and the Pro's stick presses), so they send what those send in that app.

The app's table decides which button sends which key (`present/GamePadControls.h`, and the remote's
buttons go through the GamePad's), and a page can move them with `window.wiiu.gamepad.setMapping`.
The color, info and channel keys come as engine keys, real `keydown` and `keyup` events with `key`
and `keyCode` set; `GAMEPAD_TV_KEYS=0` in env.txt sends them as script-made `KeyboardEvent`s on the
focused element instead, as before. `WEBKIT_APP=0` in the environment leaves `window.wiiu.app` out,
and `WEBKIT_APP_ADDRESS=0` leaves `address` as `""`. `make app-test` runs the script against a
stand-in page on the Mac and checks the key map against the GamePad's table.

### window.wiiu.chat

For an app that draws its own chat screen on the GamePad, the TwitchU app's, while the TV keeps the
page. The app sets `ViewClient::chatStart` and `chatUpdate`; without both the page has no
`window.wiiu.chat`. `start()` asks for the chat screen and answers `true` when the app put it up,
`false` with no GamePad, when the page does what it does without it. `update(info)` hands the app
`{channel, login, game, title, tags, viewers, uptime, live, avatar}` for the screen's top (avatar from version 4, title and uptime from version 5),
trimmed in the script, and
`update(null)` once the page leaves the channel. The app sends `wiiuchatcompose` to `window` when its
Send bar is tapped with no field focused, and the page focuses its chat box, whose keyboard the app
then brings up. `emotes(o)`, from version 3, hands the app `{list, emotes, reason}` for the emote
grid, `list` being "global" or "channel", and an empty `emotes` with a reason says a list failed.
`make chat-bridge-test` runs the script against a stand-in page on the Mac.

### window.wiiu.wake

Wakes a sleeping machine on the console's network, like a Jellyfin server, with a Wake-on-LAN
magic packet. A page can't send UDP, so the engine sends the datagram the page prepared. The page
gets it when the app calls `View::setWake(true)`; as a View starts, it's not there.
`WEBKIT_WAKE=0` in the environment leaves it out whatever the app says.

| member | what |
|---|---|
| `version` | 1 |
| `network()` | the console's `{address, netmask, broadcast}`, or null while it isn't connected |
| `send({address, port, packet})` | sends the packet, answers `{ok, reason}` |

`packet` is 6 bytes of 0xFF and then the machine's MAC 16 times, as 204 hex digits. The engine
sends nothing else: not another length, not another payload. `port` is 7 or 9, and `address` the
subnet's broadcast address or `255.255.255.255`. It sends 10 in any 60 s at most, never to the
console's own address, and not while the network is down. `reason` is `""` when it went, else
`"packet"`, `"port"`, `"address"`, `"rate"`, `"network"` or `"socket"`. The log line is
`wake: sent 102 bytes to 192.168.1.255:9, 1 of 10 this minute`, with no MAC in it.
`make wake-test` checks the packet bytes, the refusals and the limit on the Mac, and
`make wake-bridge-test` runs the page's script against a stand-in for the engine's calls.

### window.wiiu.community

Opens the console's own Miiverse post screen with a post filled in, or its portal on a community, on a
revival's server (Roseverse, Juxt or Protaverse). A page can't reach the post screen, so the engine opens it on a thread of its
own and the page's Promise settles when the user posts or backs out. The page gets it when the app
calls `View::setCommunity` with a title id, an access key and a community id for at least one
revival; as a View starts, it's not there. `WEBKIT_COMMUNITY=0` in the environment leaves it out
whatever the app says.

| member | what |
|---|---|
| `version` | 2 |
| `revival` | `"roseverse"`, `"juxt"`, `"protaverse"` or `""` until the engine has found which one the console points at; either of Protarium's hosts, `disc.protarium.lol` or `disc.protarium.online`, is `"protaverse"` |
| `name` | the app's name for its community there, `""` with none |
| `post({text, topic, searchKey, spoiler, ...extras})` | a Promise that always resolves `{ok, result, reason, retryMs, field, passed, unsupported}` |
| `open({communityId, postId, unproven})` | the portal on the community, the same answer with `"opened"` for `"posted"` |

`result` is `"posted"`, `"cancelled"`, `"refused"` or `"failed"`. A refusal is `"text"`, `"topic"`
or `"searchKey"` (over 200, 50 and 50 UTF-16 units, or not well-formed), `"busy"` (one post or portal
at a time in the app), `"gap"` (60 s after every post that reached the post screen, and `retryMs` is
the wait left), `"revival"`, `"community"` or `"spoiler"` (the
library can't set the spoiler flag), and for an extra `"field"`, `"unproven"` or `"unsupported"`
with `field` naming it. A failure is
`"library"`, `"init"`, `"screen"` or `"thread"`. `"posted"` needs the post screen to come back with
a result of 0 and the new post's id; it can't tell a cancel from most failures, so any other answer
is `"screen"`. The extras, their caps and which have console proof
are in the SDK's [window.wiiu](sdk/window-wiiu.md#community) page. There is no default title id, access key or
community: the app gives them to `View::setCommunity` or the environment does
(`WEBKIT_COMMUNITY_TITLE_ID` and `WEBKIT_COMMUNITY_ACCESS_KEY` in hex;
`WEBKIT_COMMUNITY_ID_ROSEVERSE`, `WEBKIT_COMMUNITY_ID_JUXT` and `WEBKIT_COMMUNITY_ID_PROTAVERSE` in
decimal; `WEBKIT_COMMUNITY_NAME_ROSEVERSE`, `WEBKIT_COMMUNITY_NAME_JUXT` and
`WEBKIT_COMMUNITY_NAME_PROTAVERSE` as text). The access key has to be the one in the app's own meta.xml, and the engine reads
that back and refuses when they differ. The page never sees a title id, an access key or a token, and nothing reads,
logs or stores a token or an account value. The log lines say the result, the revival and the
text length, never the text.

`WEBKIT_COMMUNITY_BACKEND=fake` answers every post without reaching a Miiverse, after 1.5 s, and
`null` finds no revival. `WEBKIT_COMMUNITY_FAKE_RESULT` picks the fake's answer: `posted`, `cancelled`
(the post screen comes back with the result a cancel and most failures share, so the page reads
`"failed"` with `"screen"`) or `failed` (the switch to the post screen fails). The Miiverse library backend runs on the console only; its log lines start
`community: olv (console only):`. `make community-test` checks the rules against a fake backend on
the Mac, `make community-bridge-test` runs the page's script against a stand-in for the engine's
calls, and `make community-host-test` runs it in JavaScriptCore.

### window.wiiu.trailer

For an app that plays a title's YouTube trailer in the page's own `<video>`, the LitefinU app's.
The app sets `ViewClient::trailer`; without it the page has no `window.wiiu.trailer`.
`resolve(id)` takes an 11 character video id and answers a request number, 0 for anything else.
The app resolves the id itself and answers with a `wiiutrailer` event on `window`, `detail`
`{request, type, ...}`: type `"play"` with `src` for the `<video>`, `kind` (`"mp4"` or `"hls"`),
`itag`, `client`, `title`, `length` and `steps`, or type `"error"` with `message` and `refused`.
`step(n, why)` says the source of request `n` didn't start, and the app answers the next one down
the same way, or the same one with new urls when its urls are about to expire. It answers false
for a request that isn't the page's latest. `cancel(n)` lets the app forget a request. The script
hands the app `{op, request, videoId, why}` as JSON and nothing else, with `why` cut to 120
characters. `make trailer-bridge-test` runs the script against a stand-in page on the Mac.

### window.wiiu.discovery

Finds servers on the LAN that answer a UDP broadcast, like Jellyfin's `Who is JellyfinServer?` on
port 7359. A page can't send UDP, so the engine sends the page's probe for it and hands back what
answers. The page gets it when the app names the ports it may probe with `View::setDiscovery`;
with none, as a View starts, it's not there. `WEBKIT_DISCOVERY=0` in the environment leaves it out
whatever the app says.

| member | what |
|---|---|
| `version` | 1, the service's own version, which goes up when what `start()` takes or the events carry changes |
| `start(options)` | stops a run that's going and starts one; true when it started, false when refused |
| `stop()` | ends the run with no event |
| `running` | from `start()` until its "done" or "error" goes out, or `stop()` |
| `nextStartSeconds` | 0 when `start()` can take a run now, else the whole seconds until it can; -1 when no start will come back |
| `onevent(type, detail)` | the page's own function, called for each event |

`options` is `{protocol, port, probe, timeoutMs, intervalMs}`:

- `protocol`: `"udp"` reports any answer that's text, `"udp-json"` only answers that are one JSON
  value. Default `"udp"`.
- `port`: one of the app's ports. Anything else is refused.
- `probe`: the string to send, as UTF-8, 1 to 256 bytes.
- `timeoutMs`: how long the run lasts, 500 to 15000, default 3000.
- `intervalMs`: how often the probe goes again, 250 up to `timeoutMs`, default 1000. 0 sends it once.

The starts are a bucket of 6 that fills one every 20 seconds, kept across page loads, so a page that
looks again a while later can and one that loops on `start()` is held to the refill rate.
`BISCOTTI_DISCOVERY_STARTS=fixed` in `env.txt` brings back the old budget of 16 starts counted again
at each load. The console log says how many starts there are at launch and why a start was refused.

| event | detail |
|---|---|
| "answer" | `{address, port, data}`: the sender as a dotted quad, its port, and what it said as a string |
| "done" | `{answers, dropped}` when the time's up or 32 answers came, at least one of them reported |
| "error" | `{error, dropped}`, error being "network" (not connected, or it went away), "socket" (none to be had) or "timeout" (no answer) |

Each run ends with one "done" or one "error". An answer comes once for each sender and text, so
the same server heard on both broadcast addresses, or again after each probe, is one answer. An
answer over 1024 bytes, one that isn't UTF-8 text, or one that isn't JSON under `"udp-json"` is
dropped and counted in `dropped`.

    if (window.wiiu && window.wiiu.has && window.wiiu.has("discovery")) {
        window.wiiu.discovery.onevent = function (type, detail) {
            if (type == "answer")
                addServer(JSON.parse(detail.data));
        };
        window.wiiu.discovery.start({ protocol: "udp-json", port: 7359, probe: "Who is JellyfinServer?" });
    }

The probe goes to 255.255.255.255 and the console's subnet broadcast address and nowhere else,
from one socket on a thread of the service's own that is closed when the run ends. It doesn't do
mDNS, listen on a port, or send to a single host. The ports are the app's call so a page can't
probe the LAN for anything the app didn't mean it to find. The engine thread never waits on it:
events go to the page from a 100 ms timer. Each step goes to the system log as
`window.wiiu.discovery: ...`: the probe and where it went, each answer with its time, anything
dropped, and how the run ended.

A native app can use `Biscotti::Discovery::Service` from `Discovery.h` directly: the same `start()`,
`stop()` and `takeEvents()`, called from one thread. `make discovery-test` runs the service against
a fake socket and a loopback responder on the Mac, and `make discoverytest` builds a console app
that looks for Jellyfin servers for 15 s (`discoverytest/probe.py` is the same probe from a Mac).

### window.wiiu.connect

The app's Connect player, for a page that is its screen. The page gets it when the app gives the
View a driver with `View::setConnect` (a `Biscotti::Connect::Driver`, from `ConnectModel.h`); with
none, as a View starts, it's not there. `WEBKIT_CONNECT=0` in the environment leaves it out whatever
the app says. A page with it can forget the account the app is signed in to, so the app names only
its own pages as bridge origins.

| member | what |
|---|---|
| `version` | 6, which goes up when a command or an event changes shape |
| `snapshot` | the driver's state now, a copy each time it's read |
| `play()`, `pause()`, `next()`, `previous()`, `forgetAccount()` | no argument |
| `seek(ms)` | 0 to 86400000 |
| `shuffle(on)` | a boolean |
| `repeat(mode)` | `"off"`, `"context"` or `"track"` |
| `like(uri, on)` | a track, album, artist or show uri and a boolean, which puts it in the library or takes it out |
| `playContext(context, track)` | a context uri and a track uri, or "" for the top: plays it on this console |
| `addToQueue(track)` | a track uri, false while nothing plays here |
| `playNext(uri)` | a track or episode uri, put first in the queue |
| `removeFromQueue(uid)`, `playQueued(uid)` | a queue entry's `uid`: takes it out, or plays it now |
| `moveInQueue(uid, places)` | a `uid` and a whole number, -80 to 80 and not 0; up is negative |
| `clearQueue()` | takes out every entry added to the queue, and leaves the context's |
| `transfer(deviceId)` | plays on that device from where this one is, or with no argument or "" brings playback back here |
| `sleepTimer(minutes)` | 1 to 180 pauses after that long, -1 at the end of the playing track, 0 turns it off |
| `pairWithCode(on)` | true or no argument starts the code sign-in for a phone that can't see the console, false stops it |
| `setSetting(name, value)` | `"quality"` with 96, 160 or 320, or `"normalize"` or `"lyrics"` with 0 or 1. False when the app's env.txt sets that one. Quality and loudness apply from the next track, lyrics at once |
| `catalog(kind, args)` | a request id above 0, or 0 when refused; the answer comes as a "catalog" event |
| `onevent(type, detail)` | the page's own function, called for each event |

A command answers true when the driver took it. An argument out of range is refused before the
driver sees it and the log says why. `snapshot` is `{state, pairingText, track, positionMs, queue,
shuffle, repeat, error, devices, liked, queueAt, elsewhere, sleep, pairingCode, deviceName,
retryInMs, settings, account, loginSaveFailed, playback}`, with `pairingText`,
`track`, `error`, `elsewhere` and `pairingCode` null when there's nothing to say. `deviceName` is what
phones list the console as, and `retryInMs` the wait before the next try to reach the service, 0 when
none is pending. `playback` is `state` without "reconnecting", what's playing under the chip. `track` is `{id,
title, artist, album, artUrl, durationMs, uid, provider, kind, show, description}`: `kind` is "track"
or "episode", `show` an episode's show, and `description` an episode's notes as text, on the playing
one only. `queue` is a list of them around the playing one, which is at `queueAt` (-1 when it isn't
there); after it, `provider` "queue" marks what was added to the queue and "context" the album's or
playlist's own. `devices` is a list of `{id, name, kind, active, volume}`, the account's other
devices, with `volume` 0 to 100 or null when the device has none. `elsewhere` is `{deviceId,
deviceName, deviceKind, track, paused}` while another device plays. `sleep` is `{mode, endsInMs,
minutes}`, mode "off", "timer" or "track". `settings` is `{quality, normalize, lyrics, soundsForced, locked}`, with `locked` the names env.txt sets and `soundsForced` true when UI_SOUNDS=1 turns the sounds on; `account` is the signed-in account's user name, empty when nobody is signed in. `loginSaveFailed` is true when persistent login is on and that account's login couldn't be stored, so the next start needs the phone again; it goes false when nobody is signed in. `pairingCode` is `{code, url, link, expiresInMs, status}`
while the code sign-in runs. `liked` is an object with each liked uri as a key. This console has no
volume: the TV or the GamePad sets it.

`catalog` takes a kind and an object: "liked", "albums", "artists", "shows" and "playlists" with
`{offset}`, "playlist" and "show" with `{uri, offset}`, "album", "artist" and "radio" with `{uri}`,
"search" with `{query, offset}` (1 to 100 characters once trimmed) and "browse" with nothing. A uri
is `spotify:` and up to 256 characters, an offset 0 to 100000. The answer's `data` is null unless
`ok`; `error` is text the page can show, and `unavailable` is true when the service doesn't give that
to an app like this one. The shapes of `data` per kind are in the app's DESIGN.md. Version 2 had
`like(id, on)` for tracks only, and no catalog, playContext or addToQueue. Version 3 had no queue
editing, transfer, sleep timer or pairing code. Version 4 had no "commandFailed".

| event | detail |
|---|---|
| "state" | `{state}`, a name the app picks |
| "pairing" | `{text}` |
| "track" | `{track}` |
| "position" | `{positionMs, durationMs}` |
| "queue" | `{queue, at}` |
| "mode" | `{shuffle, repeat}` |
| "error" | `{error, retryInMs}`, error null when it cleared |
| "devices" | `{devices}` |
| "liked" | `{liked}` |
| "elsewhere" | `{elsewhere}` |
| "sleep" | `{sleep}` |
| "pairingCode" | `{pairingCode}` |
| "account" | `{account, loginSaveFailed}` |
| "catalog" | `{id, kind, ok, status, error, unavailable, data}` |
| "lyricsState" | `{trackId, state}`: loading, ready, none or error, for the playing track |
| "lyrics" | `{trackId, sync, synced, provider, language, rtl, lines: [{t, text}]}`, before its "ready" |
| "likeDone" | `{uri, liked}`: a like the page sent took; each like answers once, with this or "commandFailed" |
| "commandFailed" | `{command, reason, uri}`: a command that returned true and then failed; reason is not-playable, no-device, offline, unknown or not-saved (a setting that wasn't written); uri only for a like |

Events go to the page from a 100 ms timer on the engine thread, in the order the driver made them,
never from inside a command. A page that loads gets its first picture from `snapshot`, not from
events made before it. `make connect-test` in `wiiu/SpotifyConnectU/` checks the JSON on the Mac against a fake
driver.

### window.wiiu.videoplayer

The Wii U browser's video mode, for a page written for it. The page gets it when the app gives the
View a driver with `View::setVideoMode` (a `Biscotti::VideoMode::Driver`, from `VideoMode.h`); with
none, as a View starts, it's not there. Unlike the rest of `window.wiiu` it goes to a page of any
origin, which then has a `window.wiiu` with nothing else on it, no `version` or `capabilities`; on a
page that gets the rest of the bridge it's one more member and the `videoplayer` capability is on.
`WEBKIT_VIDEOPLAYER=0` in the environment leaves it out whatever the app says.

| member | what |
|---|---|
| `viewMode` | 1 while the full-screen player has this page's video on the TV alone with the page on the GamePad, otherwise 0, so 0 with no player. Setting 0 or 1 asks the player for those screens, as its Display button does; the value read back is the one just set. Anything that isn't 0 or 1 once converted to an integer is ignored, and so is any set with no player |
| `end()` | asks the player to close and returns true, or returns false when this page has no player; the video is back in the page, paused |

The page also hears `wiiu_videoplayer_end` on the `<video>` element when its player closes, for
whatever reason: Close or B, `end()`, HOME taking the foreground, another video starting, or a switch
to another tab, which sends it to the page left behind. A closed tab or a removed element hears
nothing. It doesn't bubble and can be canceled, a plain `Event`, and by the time the
handler runs `viewMode` reads 0 and `end()` returns false. A video that plays to its end doesn't
send it; the player stays up showing the finished notice until it's closed. Nothing here throws
for a script, whatever it calls or sets and whatever state the player is in.

The calls come in inside the page's script, so the driver only notes them and the app's loop acts on
them. `Tab::videoPlayerEnded(id)` is the app's side of the event, which it calls as its player
closes, and it logs `media: wiiu_videoplayer_end to element <id>`. Biscotti Web also logs `media:
the page set wiiu.videoplayer.viewMode to <n>` and closes its player with the reason `the page
called wiiu.videoplayer.end()`.

### window.wiiu.gamepad

The GamePad's buttons and sticks as the app reads them, and a way for the page to take them over.
Every app that drives its View from `GamePadPage` (present/GamePadPage.h) hands it on.
`WEBKIT_GAMEPAD=0` in the environment leaves it out.

| member | what |
|---|---|
| `buttons` | a copy of each button's name to whether it's held: A, B, X, Y, Left, Right, Up, Down, L, R, ZL, ZR, Plus, Minus, LeftStickPress, RightStickPress. HOME isn't one |
| `pressed` | the VPAD bits held, as a number |
| `sticks` | a copy of `{left: {x, y}, right: {x, y}}`, -1 to 1, right and up positive, before the dead zone |
| `onbuttondown`, `onbuttonup`, `onstick` | the page's own functions, null when not set |
| `addEventListener(type, listener)`, `removeEventListener(type, listener)` | for "buttondown", "buttonup" and "stick" |
| `setMapping(name, action)` | gives a button or stick something else to do on this page; true when taken |
| `releaseKeys(toApp)` | `releaseKeys(false)` stops the keys and scrolling, so the page does it all from the events; `releaseKeys()` hands them back |

Each event is `{type, button, pressed, sticks}`, with `button` null for "stick". A button goes out
as it goes down and up, before its key. "stick" goes out when a stick moves by 1/64 or more, or to or
from the middle. A listener that throws doesn't stop the others.

`setMapping` takes a button name and a key name from the table below (`"Enter"`, `"PageDown"`,
`"ColorF0Red"`) or `"none"`, or `"LeftStick"` or `"RightStick"` and one of `"scroll"`, `"arrows"`,
`"pagekeys"`, `"none"`. HOME can't be mapped. A new page starts from the app's table again.

The default table, which an app changes with rows of its own:

| button | key | keyCode |
|---|---|---|
| D-pad | ArrowUp, ArrowDown, ArrowLeft, ArrowRight, again after 400 ms and every 80 ms | 38, 40, 37, 39 |
| A | Enter | 13 |
| B | Escape | 27 |
| X | ColorF0Red | 403 |
| Y | ColorF1Green | 404 |
| left stick press | ColorF2Yellow | 405 |
| right stick press | ColorF3Blue | 406 |
| L, R | PageUp, PageDown | 33, 34 |
| ZL, ZR | Home, End | 36, 35 |
| + | ContextMenu | 93 |
| - | Info | 457 |
| HOME | the HOME Menu, never the page | |
| left and right stick | scroll the page | |

A stick scrolls once a frame: past the dead zone (0.15) the push is rescaled to 0 to 1 and raised to
the curve (1.5), times up to 16 px. Held all the way for 40 frames it speeds up 1.25 times every 15
frames, to 4 times at most, the way the console's browser scrolls. A stick set to arrows sends
the arrow keys with the D-pad's repeat, and one set to pagekeys sends PageUp and PageDown.

| switch | what |
|---|---|
| `GAMEPAD_KEYS=0` | no keys from the buttons; the events still go out |
| `GAMEPAD_STICKS=0` | the sticks scroll and send nothing; the events still go out |
| `GAMEPAD_STICK_DEADZONE=<0-0.9>` | the dead zone, 0.15 if not set |
| `GAMEPAD_STICK_CURVE=<0.2-5>` | the curve, 1.5 if not set, 1 for straight |
| `GAMEPAD_STICK_SCROLL_MAX=<1-200>` | px a frame all the way over, 16 if not set |
| `WEBKIT_GAMEPAD=0` | no `window.wiiu.gamepad` |

Each app logs a line as it starts with what it's using. `make gamepad-controls-test` runs the table,
dead zone, curve, rate, repeat, overrides and takeover on the Mac, and `make gamepad-script-test`
runs the page side under node.

## Safari's web features

The engine says it is Safari, and WebCore leaves several features that Safari ships off until a port
turns them on. Every page gets these on:

- `navigator.permissions`. A query for any permission answers `denied`, since the console has no
  prompt. It never rejects.
- `navigator.storage` and `estimate()`. `usage` is 0 and `quota` is the free space on the data
  folder's volume, from statvfs and then FSA on the folder and each parent up to the volume root.
  FSA can take 10 s to count a big SD card, and every other call on the card waits behind it, so
  the query runs on the SD card writer and the engine keeps the answer for the run. A page gets the
  kept answer at once; one that's 10 minutes old starts a new query for the next page. The first
  page to ask waits for the writer's next pass, up to 15 s while a video plays. A query that found
  nothing answers 0 and isn't tried again for a minute. The log says `web: storage quota N bytes free
  on <folder>, T ms on the writer`, with 0 when nothing answered, and the writer's 10 s lines count it
  as `quota`. `persisted()` and `persist()` answer false, and `getDirectory()` rejects with
  NotSupportedError.
- `CompressionStream` and `DecompressionStream`.
- `loading="lazy"` on images, which wait until they are near the viewport.
- `navigator.userActivation`.

`WEBKIT_WEB_PARITY=0` (or `off`) in `env.txt` leaves all of them off, and the first page logs
`web: parity switches on|off`. `browsertest/tests/parity.html` prints each feature and the result of a
first call, and the `parity` check in browsertest fails when a switch is off. `make
browsertest-parity-test` checks the parsing and the table on the Mac.

## MediaCapabilities and requestIdleCallback

Both are built into WebCore and were off by setting. Each has its own switch, on by default, and the
first page logs `web: mediaCapabilities on|off, requestIdleCallback on|off`.

- `navigator.mediaCapabilities.decodingInfo()` (`WEBKIT_MEDIA_CAPABILITIES=0` turns it off). With no
  media engine factory WebCore answers `supported: false` to everything, so `MediaPlayerPrivateWiiU`
  installs one. `supported` is the `canPlayType` and `isTypeSupported` table (H.264 Baseline, Main and
  High up to level 4.2, AAC, MP3 and AC-3 where the app's FFmpeg has them, HLS for a file, MPEG-2 in
  program and transport streams) plus a size cap: H.264 fits when a picture has no more bytes than a
  1920x1088 one in the decoder's block, so 720x1280 passes and 1080x1920 doesn't, and MPEG-2 takes up
  to 1920x1088. For H.264 `smooth` is true up to 70
  million pixels a second, so 1080p30 and 720p60 pass and 1080p60 doesn't. MPEG-2, which FFmpeg decodes
  on the CPU, is smooth up to 720x576 at 25 fps. `powerEfficient` is true when the video is H.264,
  which the console's decoder does. Audio with no video is smooth and power efficient whenever it's
  supported. Opus, FLAC and Vorbis in a file answer like `canPlayType`: supported with
  `PLAYER_AUDIO_FORMATS=1` in an app whose FFmpeg has the decoder, unsupported otherwise and for a
  MediaSource. VP8, VP9, AV1 and HEVC are unsupported.
  `encodingInfo()` has no factory and reports unsupported.
  The first sixteen answers log `media: capabilities for a file 1920x1080 at 30 fps: supported yes,
  smooth yes, power efficient yes`. `make media-unit-test` runs `capabilities-answer-test` on the Mac.
- `requestIdleCallback` (`WEBKIT_IDLE_CALLBACK=0` turns it off). WebCore runs the callbacks from the
  page's own event loop: a zero-delay timer after the request, then after the next timer or rendering
  update, with a deadline of 50 ms from the idle period's start or the next scheduled work, whichever
  comes first. A `timeout` option fires the callback late with `didTimeout` true. Nothing in the port
  drives it.

## Variable fonts, color-scheme and OffscreenCanvas

ENABLE_VARIATION_FONTS and ENABLE_DARK_MODE_CSS are on in `OptionsWiiU.cmake`, the way GTK and WPE
have them. Code area, against a build with both off: webtest +34.9 KB, TwitchTV +36.1 KB, Biscotti
Web +35.0 KB.

- Variable fonts: a web font with an `fvar` table gets its `font-weight`, `font-stretch` and
  `font-variation-settings` applied through FreeType's GX support. Google Fonts sends one variable
  file for a whole weight range. 18 KB of the total.
- `color-scheme` and the `supported-color-schemes` meta. The page stays light unless the app calls
  `setDarkModeEnabled`. 16 KB of the total.

ENABLE_OFFSCREEN_CANVAS and ENABLE_OFFSCREEN_CANVAS_IN_WORKERS are off. Both together add 108 to 114
KB (webtest +112.7 KB, TwitchTV +114.0 KB, Biscotti Web +108.8 KB). With variable fonts and
color-scheme on, that is past what webtest (0.08 MiB) and Biscotti Web (0.09 MiB) have left under
their budgets, so it needs that much freed somewhere first. The page-side setters are already in
`WebPage.cpp`: with the flags on, `WEBKIT_OFFSCREEN_CANVAS=0` in `env.txt` leaves it out of pages,
and the first page logs `web: OffscreenCanvas on|off`.

`browsertest/tests/webflags.html` draws a variable font at three weights and counts the bar's
pixels, asks for `color-scheme`, and draws on an OffscreenCanvas and transfers it to a visible one.
The `webflags` check in browsertest fails when variable fonts or color-scheme are off, and checks the
OffscreenCanvas draw whenever the page has one. `browsertest/fonts/make-variable-font.py` writes
`variable.ttf` for it.
