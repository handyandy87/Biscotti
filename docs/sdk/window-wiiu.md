# window.wiiu

`window.wiiu` is the object the engine gives a page so it can ask what the app and the build
offer, and so it can drive the app's player. A page sees it only when its origin is named in
`View::setPlayer` or `View::setBridgeOrigins`. Other pages get no `window.wiiu`. The origin
is compared as the string `securityOrigin().toString()`, and `file://` counts only for a page under
`/vol/content` or a folder the app trusted with `Biscotti::trustLocalFolder`. The object is made again for every new
window object in the main frame (`port/Source/WebKitLegacy/wiiu/Biscotti.cpp`).

`wiiu` itself is a read-only, non-deletable property of the global object. Each member on it is
read-only and non-deletable (`port/Source/WebKitLegacy/wiiu/Bridge.cpp`). The version, the
capabilities object and `has` are defined by a script that runs before the page's own scripts
(`port/Source/WebKitLegacy/wiiu/BridgeCapabilities.h`).

Sources: `port/Source/WebKitLegacy/wiiu/Bridge.cpp`, `Bridge.h`, `BridgeVersion.h`,
`BridgeCapabilities.h` and `PlayerBinding.cpp`, all in that folder, and the setup in `Biscotti.cpp`.

## Version

`window.wiiu.version` is a frozen object `{major, minor, patch}`. `String(window.wiiu.version)` is
`"1.27.0"` (`port/Source/WebKitLegacy/wiiu/BridgeVersion.h`). The engine has a version of its own,
`BISCOTTI_VERSION`, which moves apart from this one; see [stability](stability.md).

`BridgeVersion.h` bumps the number by hand with these rules:

- major goes up when a member goes away, or takes, does or answers something different, so a page
  written for the last one could break.
- minor goes up when something is added that a page can check for: a member, an event, a state, a
  capability name.
- patch goes up for a fix to how something already there behaves, with nothing a page reads
  changed in shape.
- The parts after the one that goes up go back to 0.

## Capability query

`window.wiiu.has(name)` returns a boolean. `name` is turned into a string and split at dots. Each
part must be an own property of a non-array object, starting at `window.wiiu.capabilities`. A part
that is missing gives `false`, so an unknown name is `false`. The final value gives `true` when it
is a flag that is on, a group object, or an array with at least one entry. An empty array and a
`false` flag give `false`. Examples: `has("player.seek")`, and `has("playbackRate")` for a
`<video>` that plays at a rate other than 1
(`port/Source/WebKitLegacy/wiiu/BridgeCapabilities.h`).

`has()` calls `String`, `split`, `Array.isArray` and `hasOwnProperty` on each call, so a page that
replaces those changes its own answers.

`window.wiiu.capabilities` is the same data as a deeply frozen object. The values are read when
the page's window object is made. The engine logs one line per page, `window.wiiu <version> for
<origin>: <capabilities as JSON>`.

Setting `WEBKIT_BRIDGE_CAPABILITIES=0` in the environment leaves out `version`, `capabilities` and
`has`. Then `window.wiiu` has only `player` and `videoplayer`, for a page that gets them, and a page
with neither gets no `window.wiiu` (`port/Source/WebKitLegacy/wiiu/Biscotti.cpp`). If the script throws, the page keeps `window.wiiu`
and its player and the engine logs the error (`Bridge.cpp`).

| name | value | on when |
|---|---|---|
| `player` | `false`, or a group | The page has `window.wiiu.player`. The group is below. |
| `player.live` | boolean | The app's `Player::features()` says live. |
| `player.vod` | boolean | `features()` says vod. |
| `player.seek` | boolean | `features()` says seek. |
| `player.quality` | boolean | `features()` says quality. |
| `player.ads` | boolean | `features()` says ads. |
| `player.captions` | boolean | `features()` says captions. |
| `keyboard` | boolean | The app set `textFieldFocused` in its `ViewClient`. |
| `gamepad` | `false`, or a group | The app gave the View an input with touch or buttons (`View::setInput`). |
| `gamepad.touch` | boolean | `Input::touch` is set. |
| `gamepad.buttons` | boolean | `Input::buttons` is set. |
| `gamepad.sticks` | boolean | `Input::sticks` is set. |
| `gamepad.events` | boolean | The page has `window.wiiu.gamepad`. |
| `storage` | `false`, or a group | Cookies, local storage or IndexedDB is on. |
| `storage.cookies` | boolean | The page's cookie jar has cookies enabled. |
| `storage.localStorage` | boolean | WebCore's `localStorageEnabled` setting. |
| `storage.indexedDB` | boolean | WebCore's `indexedDBAPIEnabled` setting. |
| `storage.persistent` | boolean | `cookiesKeptOnDisk()` is true, asked as the window object is made. |
| `mappedHosts` | array of strings | The hosts the app sent elsewhere with `mapHost`, in the order given. `[]` for none. |
| `video` | boolean | The build has `ENABLE(VIDEO)`. |
| `playbackRate` | `false`, or a group | The build has `ENABLE(VIDEO)` and the app's element players play a `playbackRate` other than 1: the app passed their range to `setElementPlayers`, and `PLAYER_RATE=0` isn't set. Since 1.22.0. |
| `playbackRate.min` | number | The slowest rate they play, 0.5. |
| `playbackRate.max` | number | The fastest rate they play, 2. A media's own cap can be lower; the element then reads the rate it plays back as `playbackRate`, with a `ratechange`. |
| `mediaSource` | boolean | The build has `ENABLE(MEDIA_SOURCE)` and the page's setting is on. |
| `matroska` | boolean | The build has `ENABLE(VIDEO)` and the app's FFmpeg set has the Matroska demuxer, so a `.mkv` file plays. Since 1.23.0. |
| `webAudio` | boolean | The build has `ENABLE(WEB_AUDIO)` and the page's setting is on. |
| `compositing` | boolean | The page draws on the GPU. |
| `exit` | boolean | The app set `ViewClient::exitRequested`, so `exit()` and `app.exit()` are there. |
| `app` | `false`, or a group | The page has `window.wiiu.app`, unless `WEBKIT_APP=0`. |
| `app.version` | number | `window.wiiu.app`'s own version, 1. |
| `app.exit` | boolean | `app.exit()` is there. |
| `app.address` | boolean | `app.address` reads the console's address, unless `WEBKIT_APP_ADDRESS=0`. |
| `app.keys` | boolean | Always `true`: `app.keys` holds the TV key map. |
| `chat` | `false`, or a group | The page has `window.wiiu.chat`: the app set `ViewClient::chatStart` and `chatUpdate`. |
| `chat.version` | number | `window.wiiu.chat`'s own version, 6. |
| `wake` | `false`, or a group | The page has `window.wiiu.wake`: the app called `View::setWake(true)`, unless `WEBKIT_WAKE=0`. |
| `wake.version` | number | `window.wiiu.wake`'s own version, 1. |
| `trailer` | `false`, or a group | The page has `window.wiiu.trailer`: the app set `ViewClient::trailer`. |
| `trailer.version` | number | `window.wiiu.trailer`'s own version, 1. |
| `community` | `false`, or a group | The page has `window.wiiu.community`: the app called `View::setCommunity` with a Config that names a title id, an access key and a community, unless `WEBKIT_COMMUNITY=0`. |
| `community.version` | number | `window.wiiu.community`'s own version, 4. |

Every flag is off until its condition holds. The keys under `player` are always `live`, `vod`,
`seek`, `quality`, `ads`, in that order. A `Player` that does not override `features()` reports
all five off (`port/Source/WebKitLegacy/wiiu/Biscotti.h`, `Player::Features`). The source is
`Biscotti.cpp` and the JSON writer is `BridgeCapabilities.h`.

## Members

### Core

| member | kind | behavior | present | source |
|---|---|---|---|---|
| `version` | property, object | `{major, minor, patch}`, frozen, with a `toString()` that gives `"major.minor.patch"`. | Unless `WEBKIT_BRIDGE_CAPABILITIES=0`. | `BridgeCapabilities.h` |
| `capabilities` | property, object | The frozen capability data above. | Unless `WEBKIT_BRIDGE_CAPABILITIES=0`. | `BridgeCapabilities.h` |
| `has(name)` | method | Returns a boolean, as described under Capability query. | Unless `WEBKIT_BRIDGE_CAPABILITIES=0`. | `BridgeCapabilities.h` |
| `player` | property, object | The player object below. | Only when the origin is named in `View::setPlayer` and the View has a player. | `Bridge.cpp` |
| `cookies` | property, object | The cookies object below. | Only on pages that get `window.wiiu` when the app calls `View::setCookieControl(true)`. | `CookieBridge.h`, `Bridge.cpp` `installCookies` |

| `app` | property, object | The app object below. | Unless `WEBKIT_APP=0` or `WEBKIT_BRIDGE_CAPABILITIES=0`. | `AppBridge.h` `appScript` |
| `chat` | property, object | The chat object below. | Only when the app set `ViewClient::chatStart` and `chatUpdate`. | `ChatBridge.h` `chatScript` |
| `wake` | property, object | The wake object below. | Only when the app called `View::setWake(true)` and not `WEBKIT_WAKE=0`. | `WakeBridge.h` `wakeScript` |
| `trailer` | property, object | The trailer object below. | Only when the app set `ViewClient::trailer`. | `TrailerBridge.h` `trailerScript` |
| `community` | property, object | The community object below. | Only when the app called `View::setCommunity` with a usable Config and not `WEBKIT_COMMUNITY=0`. | `CommunityBridge.h` `communityScript` |
| `sound` | property, object | The sound object below. | Only when the app called `View::setSounds`. | `Bridge.cpp` |
| `input` | property, object | The input object below. | Only when the app handed the View its remotes with `View::setRemotes`. | `Bridge.cpp` |
| `idle` | property, object | The idle object below. | Only when the app called `View::setIdle` and not `WEBKIT_IDLE=0`. | `IdleBridge.h` |
| `discovery` | property, object | The discovery object below. | Only when the app named ports with `View::setDiscovery` and not `WEBKIT_DISCOVERY=0`. | `Bridge.cpp` |
| `connect` | property, object | The connect object below. | Only when the app called `View::setConnect` and not `WEBKIT_CONNECT=0`. | `Bridge.cpp` |
| `videoplayer` | property, object | The videoplayer object below. | Only when the app called `View::setVideoMode` and not `WEBKIT_VIDEOPLAYER=0`; it also goes to pages that get nothing else. | `Bridge.cpp` |
| `gamepad` | property, object | The gamepad object below. | Only when the app handed the page its input with `View::setInput` and not `WEBKIT_GAMEPAD=0`. | `GamePadBinding.cpp` |

No capability gates `version`, `capabilities` or `has`. The `player` member is not gated by a
capability name. `capabilities.player` only reports it.

### App

`window.wiiu.app` is a sealed object; only `onsuspend` and `onresume` can be set
(`port/Source/WebKitLegacy/wiiu/AppBridge.h`, installed by `installApp` in `Bridge.cpp`).

| member | kind | behavior |
|---|---|---|
| `version` | property, number | 1. |
| `state` | getter, string | `"running"`, or `"suspended"` while the page is hidden for the HOME menu. |
| `onsuspend` | read and write, function or null | Called on `app` when the page goes hidden. Starts `null`. |
| `onresume` | read and write, function or null | Called on `app` when the page comes back. Starts `null`. |
| `exit()` | method | Calls `ViewClient::exitRequested`, as `window.wiiu.exit()` does. Missing when the app didn't set it. |
| `address` | getter, string | The console's IPv4 address as dotted text, read on each access. `""` with no link or under `WEBKIT_APP_ADDRESS=0`. |
| `keys` | property, object | Frozen `{name: keyCode}`: `MediaPlayPause` 415, `MediaRewind` 412, `MediaFastForward` 417, `ColorF0Red` 403, `ColorF1Green` 404, `ColorF2Yellow` 405, `ColorF3Blue` 406, `Info` 457, `ChannelUp` 427, `ChannelDown` 428. |

`state`, the handlers and the events follow `visibilitychange`, as `foreground` does. Which button
sends which key is the app's table; see [the web platform page](../web.md).
### Cookies

Version 1, in `capabilities.cookies.version`. Frozen. For an app whose page signs in on another site
inside the engine and has to sign out of it (RedditU). The page can't delete HttpOnly cookies itself.

| member | kind | behavior | source |
|---|---|---|---|
| `version` | property, number | `1`. | `CookieBridge.h` |
| `sealed` | property, boolean | Whether the app's cookie jar is sealed: `WEBKIT_COOKIE_JAR_SEAL=1` and the jar is on the card. | `Biscotti.cpp`, `CookieJarSealWiiU.h` |
| `clearHost(host)` | method, number | Deletes every cookie of `host` and its subdomains, HttpOnly ones too, their local storage, and their memory and disk cache entries, in one call. Returns how many cookies went. `-1` when `host` isn't a string of letters, digits, dots and hyphens with two labels or more (no scheme, port, path or address); nothing is deleted then. The log line has counts only. | `BiscottiBrowsing.cpp` `deleteHostData` |
| `signInAllowed()` | method, boolean | `false` while `WEBKIT_CURL_VERBOSE` is set, since curl's account of each request would put a sign-in in the log. | `BiscottiBrowsing.cpp` `signInAllowed` |

IndexedDB and session storage aren't touched by `clearHost`.

### Player

`window.wiiu.player` is an object of class `WiiUPlayer`. Calls go straight to the app's
`Biscotti::Player`. After a call the getters read the player's status again, so a page reading back
right after a call sees its effect. A page that has left, or a View that is gone, leaves a dead
object: getters answer the idle values noted below and calls do nothing.
The members below are all defined in `PlayerBinding.cpp`. None of them is gated by a capability
name. A player that cannot do something still has the member. The capabilities say whether it
does anything.

Methods:

| signature | returns | behavior | source |
|---|---|---|---|
| `attach(element)` | undefined | The video shows in the element's content box. Ignored when there is no argument, the argument is not a DOM element, or the element is in another frame. | `PlayerBinding.cpp` |
| `detach()` | undefined | Takes the video off the page, if this page's element holds it. | `PlayerBinding.cpp` |
| `load(url, startTime)` | undefined | Loads the URL as a string. `startTime` is seconds, default 0, negative values become 0. An empty URL loads nothing. | `PlayerBinding.cpp` |
| `unload()` | undefined | Unloads the player. | `PlayerBinding.cpp` |
| `play()` | undefined | Plays. | `PlayerBinding.cpp` |
| `pause()` | undefined | Pauses. | `PlayerBinding.cpp` |
| `seek(seconds)` | undefined | Seeks. Ignored when the argument is missing, not a number, or negative. | `PlayerBinding.cpp` |
| `setQuality(index)` | undefined | Picks a variant by index in `qualities`. A negative or missing index means -1, the player picks. | `PlayerBinding.cpp` |

Read-only properties, updated from the player's status:

| name | type | value | dead object | source |
|---|---|---|---|---|
| `state` | string | `idle`, `loading`, `ready`, `playing`, `paused`, `buffering`, `ended` or `error`. | `"idle"` | `PlayerBinding.cpp` |
| `paused` | boolean | Whether the player is paused. | `true` | `PlayerBinding.cpp` |
| `currentTime` | number | Position in seconds. | `0` | `PlayerBinding.cpp` |
| `duration` | number | Length in seconds. | `0` | `PlayerBinding.cpp` |
| `buffered` | array | `[[start, end], ...]`, a new array on each read. | `[]` | `PlayerBinding.cpp` |
| `qualities` | array | `[{name, bandwidth, width, height, frameRate}]`, a new array on each read. | `[]` | `PlayerBinding.cpp` |
| `quality` | number | The index playing. | `-1` | `PlayerBinding.cpp` |
| `autoQuality` | boolean | Whether the player picks. | `true` | `PlayerBinding.cpp` |
| `videoWidth` | number | Pixels. | `0` | `PlayerBinding.cpp` |
| `videoHeight` | number | Pixels. | `0` | `PlayerBinding.cpp` |
| `error` | object or null | `{status, url, body, message}` while `state` is `error`, `null` otherwise. | `null` | `PlayerBinding.cpp` |
| `ad` | object or null | `{rollType, podPosition, podLength, duration, startTime}` while an ad is active, `null` otherwise. `rollType` is lowercased. | `null` | `PlayerBinding.cpp` |
| `reconnecting` | boolean | True while the player is getting a dropped stream back. | `false` | `PlayerBinding.cpp` |
| `caption` | object or null | `{text, startTime}` while a caption is up, `null` otherwise. | `null` | `PlayerBinding.cpp` |

Read and write properties (not deletable):

| name | type | behavior | dead object | source |
|---|---|---|---|---|
| `volume` | number | Setting passes a value clamped to 0 through 1 to the player. A NaN is ignored. | `1` | `PlayerBinding.cpp` |
| `muted` | boolean | Setting passes the value as a boolean to the player. | `false` | `PlayerBinding.cpp` |
| `onevent` | function | Plain property the page sets. Called with the event name. | not applicable | `PlayerBinding.cpp` |

`onevent` is not defined by the engine, so it does not exist until the page assigns it. A value
that is not a function is skipped. An exception thrown by the handler is logged and does not
propagate.

When the page's window is replaced, the player unloads, the video hole goes, and the old page's
object stops answering (`PlayerBinding.cpp`). The player object is made for each main frame
window object.

### Sound

`window.wiiu.sound` plays the console browser's UI sounds.

| member | kind | behavior |
|---|---|---|
| `names` | property, array | The sound names `play()` takes, frozen. |
| `play(name, options)` | method | Plays one and returns true when it started. `options` is `{target, channel}`, `target` being `"tv"`, `"remote"` or `"both"` and `channel` 0 to 3. False for an unknown name, while muted, during the HOME release or inside the same sound's short rest. |
| `speakers()` | method | The channels whose remote speaker is on, frozen. |
| `mute(on)` | method | `mute()` or `mute(true)` stops the app's own tap and key sounds for this page, `mute(false)` lets them play again. |

### Input

`window.wiiu.input` reads the Wii Remotes and Pro Controllers and rumbles them.

| member | kind | behavior |
|---|---|---|
| `remotes()` | method | The remotes connected now, frozen, each `{channel, kind, battery, charging, rumble, speaker}`. `kind` is `"remote"`, `"nunchuk"`, `"classic"` or `"pro"`; `battery` is 0 to 4 or `null`. |
| `rumble({channel, pattern})` | method | Plays one of `patterns` on a remote. True when the motor took it. |
| `rumble({channel, on, off, count})` | method | `count` pulses of `on` then `off` milliseconds. The on time stops at 200 ms, the off time at 500 ms and the count at 4. |
| `patterns` | property, array | `"hover"`, `"select"`, `"connect"` and `"error"`, frozen. |

`channel` is 0 to 3, or left out for the remote holding the pointer.

### Idle

`window.wiiu.idle` is a sealed object; only `onchange` can be set.

| member | kind | behavior |
|---|---|---|
| `version` | property, number | 1. |
| `state` | getter, string | `"active"`, or `"screensaver"` while the screensaver is up. |
| `keepAwake(on)` | method | `keepAwake()` or `keepAwake(true)` holds the screensaver off, `keepAwake(false)` lets go. |
| `setCard(card)` | method | `{title, artist, album, artUrl}` for the screensaver's card. A missing field is `""`, the text is cut to 256 characters and `artUrl` to 1024. |
| `onchange` | read and write, function or null | Called with the new state when the screensaver comes on or goes. Each change also goes to `window` as a `wiiuidle` event. |

### Discovery

`window.wiiu.discovery` sends the page's UDP broadcast probe and hands back the answers.

| member | kind | behavior |
|---|---|---|
| `version` | property, number | 1. |
| `start(options)` | method | Stops a run that's going and starts one. `options` is `{protocol, port, probe, timeoutMs, intervalMs}`. True when it started, false when refused. |
| `stop()` | method | Ends the run with no event. |
| `running` | getter, boolean | True from `start()` until the "done" or "error" event goes out, or `stop()`. |
| `nextStartSeconds` | getter, number | Seconds until another start is available, rounded up. 0 when available now, -1 when the budget cannot refill. |
| `onevent(type, detail)` | read and write, function | Called with `"answer"`, `"done"` or `"error"`. |

`protocol` is `"udp"` or `"udp-json"`, and `port` has to be one the app named. A page gets six
starts, with one start restored every 20 seconds up to that limit. `BISCOTTI_DISCOVERY_STARTS=fixed`
in `env.txt` selects 16 starts per load with no refill.

### Connect

`window.wiiu.connect` drives the app's Connect player.

| member | kind | behavior |
|---|---|---|
| `version` | property, number | 4. |
| `snapshot` | getter, object | The driver's state now, a copy on each read. |
| `play()`, `pause()`, `next()`, `previous()`, `forgetAccount()` | methods | No argument. Each returns a boolean. |
| `seek(ms)` | method | 0 to 86400000. |
| `shuffle(on)`, `repeat(mode)` | methods | `mode` is `"off"`, `"context"` or `"track"`. |
| `like(uri, on)` | method | Puts a track, album, artist or show in the library or takes it out. |
| `playContext(context, track)`, `addToQueue(track)`, `playNext(uri)`, `playQueued(uid)`, `removeFromQueue(uid)`, `moveInQueue(uid, places)`, `clearQueue()` | methods | The queue and what plays. |
| `transfer(deviceId)`, `sleepTimer(minutes)`, `pairWithCode(on)` | methods | Moving playback, the sleep timer and pairing. |
| `retryNow()`, `video(on)` | methods | Send `retryNow` and `video` to the driver. `video()` with no argument means on. |
| `catalog(kind, args)` | method | Asks for a catalog page and returns a number. |
| `onevent(type, detail)` | read and write, function | Called for each event the driver sends. |

A page with it can forget the account the app is signed in to, so the app names only its own pages
as bridge origins.

### Video player

`window.wiiu.videoplayer` is the Wii U browser's video mode, for a page written for it.

| member | kind | behavior |
|---|---|---|
| `viewMode` | read and write, 0 or 1 | 1 while the full-screen player has the video on the TV alone with the page on the GamePad. Setting 0 or 1 asks the player for those screens; anything else is ignored. |
| `end()` | method | Asks the player to close and returns true, or false when the page has no player. |

The page also hears `wiiu_videoplayer_end` on the `<video>` element when its player closes.

### Gamepad

`window.wiiu.gamepad` reads the GamePad's buttons and sticks.

| member | kind | behavior |
|---|---|---|
| `buttons` | getter, object | `{name: boolean}` for A, B, X, Y, Left, Right, Up, Down, L, R, ZL, ZR, Plus, Minus, LeftStickPress and RightStickPress. |
| `pressed` | getter, number | The pressed buttons as a bit mask. |
| `sticks` | getter, object | `{left: {x, y}, right: {x, y}}`. |
| `onbuttondown`, `onbuttonup`, `onstick` | read and write, function or null | Called with `{type, button, pressed, sticks}`. |
| `addEventListener(type, listener)`, `removeEventListener(type, listener)` | methods | `type` is `"buttondown"`, `"buttonup"` or `"stick"`. |
| `setMapping(name, action)` | method | Maps a button to an action. True when taken. |
| `releaseKeys(toApp)` | method | Lets go of the keys the GamePad is holding down. True when it reached the app. |

## Events

There is one callback, `window.wiiu.player.onevent(type)`, where `type` is a string. The engine
polls the player's status every 100 ms and calls `onevent` for what changed since the last call.
Events go out only from the poll, never from inside a page's call
(`PlayerBinding.cpp`).

| type | fires when | source |
|---|---|---|
| `state` | `state`, `paused` or `reconnecting` changed. | `PlayerBinding.cpp` |
| `quality` | `quality`, `autoQuality` or the `qualities` list changed. | `PlayerBinding.cpp` |
| `volume` | `volume` or `muted` changed. | `PlayerBinding.cpp` |
| `time` | `currentTime` changed, and at least 250 ms passed since the last `time`, or `state` fired in the same poll. | `PlayerBinding.cpp` |
| `ad` | The ad status changed (any of the fields in `ad`, or active turning on or off). | `PlayerBinding.cpp` |
| `caption` | A caption came up, changed or went away. | `PlayerBinding.cpp` |

When several fire in one poll, the order is `state`, `quality`, `volume`, `time`, `ad`, `caption`.

### Wake

`window.wiiu.wake` is a frozen object (`port/Source/WebKitLegacy/wiiu/WakeBridge.h`, installed by
`installWake` in `Bridge.cpp`), for an app that wakes a sleeping server over Wake-on-LAN. Since 1.19.0.

| member | kind | behavior |
|---|---|---|
| `version` | property, number | 1. |
| `network()` | method | `{address, netmask, broadcast}` as dotted quads for the console's own network, or `null` while it isn't connected. |
| `send(o)` | method | Sends `o.packet`, a magic packet as 204 hex digits, in one UDP datagram to `o.address` on port `o.port`. Answers `{ok, reason}`. |

`address` has to be the subnet's broadcast address or `255.255.255.255`, and `port` 7 or 9. The
engine checks again in `Wake.h` and answers `reason` `"packet"`, `"port"`, `"address"`, `"rate"`
(10 sends in any 60 s), `"network"` (not connected) or `"socket"`. It never sends to the console's
own address.

### Community

`window.wiiu.community` is a frozen object (`port/Source/WebKitLegacy/wiiu/CommunityBridge.h`,
installed by `installCommunity` in `Bridge.cpp`), for an app that opens the console's own Miiverse
post screen with a post filled in, or the Miiverse portal on a community. Since 1.24.0; `open`, the
extras and version 2 since 1.25.0; `thumbnail`, `bodyMemo`, `stamps`, `feeling`, `searchKeys` and version 3 since 1.26.0; `pending`, its event
and version 4 since 1.27.0.

| member | kind | behavior |
|---|---|---|
| `version` | property, number | 4. |
| `revival` | property, string | `"roseverse"`, `"juxt"` or `"protaverse"` once the engine has found which Miiverse the console's library points at, `""` until then and when there is none. A library with Protarium's `disc.protarium.lol`, `disc.protarium.online` or both is `"protaverse"`. |
| `name` | property, string | The app's name for its community on that revival, `""` with no revival. |
| `pending` | getter, boolean | True from a `post` or `open` the engine took until its screen has the foreground, the call is answered or 20 s pass, false otherwise. |
| `post(o)` | method, Promise | `o` is `{text, topic, searchKey, spoiler}` plus any extras below. Opens the post screen with those filled in and resolves `{ok, result, reason, retryMs, field, passed, unsupported}`. It never rejects. |
| `open(o)` | method, Promise | `o` is left out or `{communityId, postId, unproven}`. Opens the Miiverse portal on the community and resolves the same way, with `"opened"` where `post` has `"posted"`. It never rejects. |

`result` is `"posted"`, `"cancelled"`, `"refused"` or `"failed"`, and `ok` is true only for
`"posted"`. `reason` is empty for posted and cancelled. A refusal's `reason` is `"text"`, `"topic"`
or `"searchKey"` (not a string, not well-formed text, or over 200, 50 and 50 UTF-16 units),
`"busy"` (a post screen or portal is already out, from any page in the app, or 32 answers are
still on their way to the page), `"gap"` (under 60 s
since the last post that reached the post screen, whatever came back, and `retryMs` says how long
is left), `"revival"` (no revival on the console), `"community"` (the app's Config
has no community for the revival there) or `"spoiler"` (the console's Miiverse library can't set the
spoiler flag, so a spoiler isn't posted at all). A failure's `reason` is `"library"`, `"init"`, `"screen"`
or `"thread"`. `open` answers `"opened"`, and `ok` is true only for that; it waits for no gap and
starts none, but only one post screen or portal is open at a time.

Opening the post screen only sends the switch to it. The Promise resolves once the app has the
foreground back and the post screen's answer is there. `"posted"` means that answer is a result of
0 with the new post's id. The post screen gives a cancel and almost every failure the same result,
so any other answer is `"failed"` with `"screen"`, and starts the gap like a post. `"cancelled"`
only comes from a call made while the app is in the background or exiting, which never reaches the
post screen. A failure before the switch, like a refusal, starts no gap.

`pending` covers the time the console can look stuck before the screen shows: the library's
setup, a PNG picture's conversion and the switch. It turns true inside the call, so the page can read
it right after `post()` or `open()` returns, and false once the app releases the foreground for the
screen, the answer arrives, or 20 s pass with the call still out, whichever is first. A refused call
never raises it, and one made in the background doesn't either. It's read from the engine at each get,
so a page loaded while a call is going reads true. Each change goes to `window` as a
`wiiucommunitypending` `CustomEvent` with `detail` `{pending}`, from the engine's 100 ms poll and never
from inside a page's call. A call that's taken and over before the next poll still sends `true`,
then `false`. Show a notice of the page's own while it's true; see [Long calls](#long-calls).

The 200 unit text limit is the engine's own. The console's library takes up to 255 once the engine
raises its maximum from 100, which it does before it sets the text, and it rejects a longer text,
topic or search key instead of cutting it. The engine checks every setter's answer before the post
screen opens: one that fails, or one the post needs that the library doesn't have, refuses the post
with the field it sets (`"text"`, `"topic"`, `"searchKey"`, `"community"`, `"spoiler"`, or
`"unsupported"` for the library's work buffer), and nothing opens.

Two work buffers, with different rules. `UploadPostDataByPostAppParam::SetWork` takes exactly
0x100000 bytes, answers 0xC1106580 for any other size, and builds the stamps' archive in it, so it
comes before any stamp. `InitializeParam::SetWork` takes at least 0x10000 bytes, not null, and the
buffer stays the library's until `Finalize`.

Extras are the fields beyond the text. Each is optional, and the script checks each one before it
crosses to the engine and the engine checks it again.

| field | for | type | cap | console proof |
|---|---|---|---|---|
| `communityId` | `post`, `open` | integer, 1 to 4294967294 | | Proven for `open`: `StartPortalApp` opened community 43 on Protaverse. A post sets it with the `SetCommunityId` call it always makes. Without it, the app's Config's community for the revival there. |
| `appData` | `post` | `Uint8Array` or `ArrayBuffer` | 1024 bytes | Unproven. `SetAppData`; 1024 is `nn::olv::APP_DATA_MAX_SIZE`. |
| `externalUrl` | `post` | string of printable ASCII, no spaces | 255 characters | Unproven. `SetExternalUrl`, whose field holds 256 bytes with its NUL. |
| `externalImage` | `post` | a JPEG at 800x450, 400x240 or 320x240, or an 800x450 PNG, as `Uint8Array` or `ArrayBuffer`; a PNG may also be a `data:image/png;base64,` URL, which `canvas.toDataURL('image/png')` gives | JPEG 512 KiB, PNG 2 MiB | Unproven. `SetExternalImageData` answered success on the console before and after `Initialize`, but no post has gone with one, so whether the screen shows it is open. The page checks the JPEG's start marker or the PNG's signature, the engine the frame or `IHDR` size too, which has to be one of the three JPEG sizes or the PNG's 800x450. A JPEG has to be baseline or progressive, 8-bit, gray or 3-component color; CMYK, 12-bit and other frame types are refused as `field`. The engine reads the headers only, so a JPEG whose data doesn't decode still gets through. The encoder's own JPEG goes through the same check before it's used. A PNG is decoded and flattened over opaque black, then encoded by the engine's own baseline encoder as 8-bit YCbCr 4:2:0 at quality 85, 75 and so on down to 25, the first that comes in under 200 KiB; the post is refused as `field` when none does. The conversion runs on the post's own thread and logs `community: post: image converted png -> jpeg N bytes q=Q in N ms`. |
| `thumbnail` | `post` | JPEG as `Uint8Array`, `Uint8ClampedArray` or `ArrayBuffer`, with `externalImage` | 128 KiB | Unproven. The Post App takes 171x96 with an 800x450 main, 171x103 with 400x240 and 171x128 with 320x240; main and thumbnail together at most 512 KiB. The script checks the size and the start marker; the engine checks the frame size against the picture's and refuses a thumbnail with no `externalImage` as `field` `thumbnail`. A thumbnail over 128 KiB, or one that takes the pair past 512 KiB, is `thumbnail` too. A PNG picture takes a 171x96 thumbnail, and the pair's byte total is checked after the PNG is converted. |
| `bodyMemo` | `post` | exactly 320x120x4 bytes of top-down RGBA, as `Uint8Array`, `Uint8ClampedArray` (`ImageData.data`) or `ArrayBuffer`; a view's own offset and length are used | 153,600 bytes | Unproven. The engine wraps the pixels as the 18-byte-header TGA the library takes; no encoder in the engine. Refused as `field`, named `bodyMemo`, together with nonempty `text`, and on `open`. |
| `stamps` | `post` | array of `{side, rgba}`, `side` 100 or 200, `rgba` exactly `side*side*4` bytes of top-down RGBA | 1 to 100 stamps, 256 KiB of pixels in all | Unproven. A palette offered to the Post App, with either body. |
| `feeling` | `post` | integer 0 to 5 | | Unproven, an explicit 0 too. The value names aren't known. |
| `searchKeys` | `post` | array of 1 to 5 strings, each 1 to 50 UTF-16 units, well-formed, no NUL, filling slots 0 up | 5 keys | Unproven. Refused as `field` together with a nonempty `searchKey`. |
| `postId` | `open` | letters, digits, `-` and `_` | 22 characters | Unproven. `SetPostId` on the portal's parameter. A post refuses it as `"field"`, as it does `externalBinary`, which the post screen takes as an archive the library builds. |

The engine sets the extras after the text, topic, search keys and spoiler flag, in this order:
`feeling`, `externalUrl`, `appData`, the picture, `bodyMemo`, then each stamp, and opens the post
screen only when every one of them answered a success. A picture with a `thumbnail` goes through
the four-argument `SetExternalImageData` and never as the picture alone, so a library without that
one refuses `"unsupported"` named `thumbnail`; a failing pair names `externalImage`.

A field with no console proof is refused with `reason` `"unproven"` unless `o.unproven` sets it to
`true`, for example `{text, appData: bytes, unproven: {appData: true}}`. Each flag is off by
default, so a console run can turn one on at a time. A name `o` or `o.unproven` has that isn't
one of these, a field the call doesn't take, a value of the wrong type, an empty one, one past its
cap, a JPEG that isn't one of the three sizes, or a URL or post id with other characters is refused with
`"field"`. An extra the console's library has no setter for, or whose setter answers a failure, is
refused with `"unsupported"`: the post isn't sent without it. In each case `field` names the field.
An extra whose getter throws answers `"field"` with `field` `"extras"`, and `open` with something
other than an object answers it with `"options"`.
On an answer from the library, `passed` lists the extras it was handed and `unsupported` the ones
it refused, both frozen arrays of names.

The app has to link `nn_olv.rpl` as a launch import for a post or the portal to reach a revival:
a revival's start-up patch covers the libraries the loader brought in before `main`. A revival
can also hook a library loaded later, but that isn't reliable, and a library the engine acquires
late can keep Nintendo's host. An app that posts calls
`biscotti_olv_import(<target>)` from `olv-import/olv-import.cmake` in its CMake (TwitchU, RedditU,
Spotify ConnectU and LitefinU do), and `-DBISCOTTI_OLV_IMPORT=OFF` builds it without the import. An app that
doesn't post leaves it out, since an import the loader can't resolve stops an app from launching.
The engine logs `nn_olv: from the launch import` when it has one and `nn_olv: loaded late, the
revival patch may not cover it` when it doesn't, once per run.

The post screen runs on a thread of its own, so the page keeps running while it's open. The page
never sees a title id, an access key or a token, and the post screen is where a
post gets written and confirmed. The engine keeps a copy of the app jump it was started with, which
carries a community id, a post id and app data, and no member of `community` reads it. The app gives `View::setCommunity` its title id and access key,
which have to be the ones in its own meta.xml, and a community id per revival. The engine takes
none of them from anywhere else but the `WEBKIT_COMMUNITY_*` variables, so an app that gave none has no `community`. `WEBKIT_COMMUNITY_BACKEND=fake`
answers every post without reaching a Miiverse, and `null` finds no revival.

HOME's Miiverse button and nn_olv take the running title's id and its meta.xml `olv_accesskey`
from the system, never from the app, and an app with no nn_olv import at all still gets the button.
An app that wants its build to say which pair it expects calls
`biscotti_community_title(<target> TITLE_ID <16 hex digits> ACCESS_KEY <8 hex digits>)` from
`olv-import/olv-import.cmake`. It's off unless an app calls it. The target gets the pair as
`BISCOTTI_COMMUNITY_TITLE_ID` and `BISCOTTI_COMMUNITY_ACCESS_KEY`, and the build folder gets
`<target>-olv-title.xml` with the two meta.xml fields. `ownTitle()` then reads the running title
back and its log note says whether it matches; the Config still takes the running pair, since
that's what the library uses. Nothing else in the meta, no flag or permission mask, comes from it.

A screenshot from the HOME overlay also needs screen capture permission: the Miiverse applet only
takes a screen's last frame with that screen's bit set, and only when GX2 kept one.
`CommunityPlatform.h`'s `setCapturePermission(calls, both)` sets or clears both screens, the
`CapturePermission { tv, gamepad }` overload each on its own, and both read the state back and
return it. A setter's return is whether both were set before, not a status.

#### The homebrew community

`present/HomebrewCommunity.h` has the Miiverse homebrew community on each revival, and
`homebrewCommunityConfig(titleId, accessKey, note, get, appKey)` makes the Config for it. `appKey` is the app's short key (`twitchtv`, `connect`, `reddit`, `litefinu`); left out, it is the generic rows only. `ownTitle()` reads the running
title's id and the access key in its own meta.xml. TwitchU, RedditU, Spotify ConnectU and LitefinU give that
Config to the View with their page's bridge. LitefinU only posts, from a details page's Share to
Miiverse button. The others each have a Miiverse community row (Starshot's Settings, RedditU's
Menu, ConnectU's Settings) that calls `open()` with no arguments:

```js
var c = window.wiiu && window.wiiu.community;
if (c) c.open().then(function (a) { /* a.result, a.reason */ });
```

The engine finds the revival from the host in nn_olv and opens the table's community there. Each
revival's id can be replaced in env.txt without a new build, for opening and for posting:
`WEBKIT_COMMUNITY_ID_PROTAVERSE`, `WEBKIT_COMMUNITY_ID_JUXT` and `WEBKIT_COMMUNITY_ID_ROSEVERSE`, a
decimal number from 1 to 4294967294. Anything else is ignored and the table's id stays. Every app
reads its own env.txt and passes the values through `homebrewCommunityConfig`, and logs one
`community: ids` line at start with each revival's id and its source: `app table`, `table` or `env.txt`. Neither
that line nor the log shows a key or the value of a switch that was not valid.

| revival | community id | web page | opened | posted |
|---|---|---|---|---|
| Protaverse | 16, the general community | `communities/16` | yes | no |
| Juxt | 800 | `titles/1572001959412633600/` | no | yes |
| Roseverse | 139 | `titles/6021275601512021567/6021275601512021569` | no | yes |

The rows above are the generic homebrew community, the default for every app. An app gets its own row
in `kHomebrewAppCommunities` only when a community unique to it exists on a revival, and a row with
id 0 is skipped. The app's row for the console's revival wins over the generic one, and an env.txt
value wins over both.

| app | revival | community id | opened | posted |
|---|---|---|---|---|
| TwitchU (`twitchtv`) | Protaverse | 146 | no | no |

The page's `community.name` is the app row's name, `TwitchU` for that row, and also when env.txt replaced its id. Every generic row, and an app with no row for the revival, says `Homebrew`.

A web page's number isn't the console's community id and isn't converted into one: Juxt keeps a
separate 32-bit id for the console, and Rosé's numbers don't fit 32 bits. A revival with no known id
answers `"refused"` with `"community"`, and the apps say "This revival's homebrew community id is not
known yet." Nintendo's host, no host, an unknown one or more than one answer `"revival"` ("No
Miiverse revival found on this console."), and nothing falls back to Protaverse's 16. A meta.xml with
no access key leaves `community` out, and so the row, unless `WEBKIT_COMMUNITY_ACCESS_KEY` gives one.

### Chat

`window.wiiu.chat` is a frozen object (`port/Source/WebKitLegacy/wiiu/ChatBridge.h`, installed by
`installChat` in `Bridge.cpp`), for an app that draws its own chat screen on the GamePad.

| member | kind | behavior |
|---|---|---|
| `version` | property, number | 6. |
| `start()` | method, boolean | Calls `ViewClient::chatStart`: `true` when the app put its chat screen up on the GamePad, `false` when it didn't (no GamePad), and the page carries on as it would without it. |
| `update(info)` | method | Hands `ViewClient::chatUpdate` `{channel, login, game, title, tags, viewers, uptime, live, avatar}` as JSON, or `"null"` for `null`. Strings are cut to 64, 32, 128 and 140 (title) characters, tags to the first three non-empty strings of 32, viewers to a whole number or -1, uptime to a whole number of seconds up to 8640000 or -1, live to `true` only, avatar to an `https://` URL of up to 256 printable characters with no spaces or double quotes, else empty. Other fields are dropped. avatar is version 4, title and uptime version 5. |
| `messages(list)` | method | Hands `ViewClient::chatMessages` the first 30 objects of an array as a JSON array of `{id, login, display, color, badges, badgeUrls, text, emotes, first, reply, deleted, action}`, when it has any. Strings are cut to 64 (id), 25 (login), 64 (display) and 500 (text) characters, color to `#rrggbb` or empty, badges to the first four non-empty strings of 24, badgeUrls to the first six strings that are `https://static-cdn.jtvnw.net/` URLs of up to 256 printable characters with no space, double quote or backslash (one that doesn't fit is left out, never cut), emotes to 64 `{start, end, id}` with whole-number code point indexes (end included) and an id of up to 64, reply to `{display, text}` with text cut to 120, or `null`. first, deleted and action are `true` only. `deleted` with an id takes that message away, with only a login all of that user's, with neither every message. Other fields are dropped. Version 2, badgeUrls version 5. |
| `emotes(o)` | method | Hands `ViewClient::chatEmotes` `{list, emotes, reason}` as JSON, when `list` is `"global"` or `"channel"`, else not at all. emotes is the first 1000 `{id, name, set, owner, type}` objects with a string id and name, the strings cut to 64 (type 16, missing ones empty), reason cut to 120. An empty emotes with a reason is passed on, so the app hears a failure. Version 3. |
| `notice(text)` | method | Hands `ViewClient::chatNotice` the string, cut to 160 characters with control characters made spaces, as plain text. An empty string is passed on, so the app can take a notice away. Anything but a string calls nothing. Version 6. |

The app sends `wiiuchatcompose` to `window` (a plain `CustomEvent`) when it wants the page's chat
box focused, so its keyboard can come up for it.

### Trailer

`window.wiiu.trailer` is a frozen object (`port/Source/WebKitLegacy/wiiu/TrailerBridge.h`, installed
by `installTrailer` in `Bridge.cpp`), for an app that resolves YouTube trailers for the page's own
`<video>`. Since 1.20.0.

| member | kind | behavior |
|---|---|---|
| `version` | property, number | 1. |
| `resolve(id)` | method, number | Hands `ViewClient::trailer` `{op: "resolve", request, videoId, why: ""}` and answers the request number, counting from 1, when id is 11 of `A-Z a-z 0-9 - _`. Anything else answers 0 and sends nothing. |
| `step(n, why)` | method, boolean | Hands `ViewClient::trailer` `{op: "step", request: n, videoId: "", why}` with why cut to 120 characters (empty when it isn't a string), and answers `true`, when n is the latest request. `false` and nothing sent otherwise. |
| `cancel(n)` | method | Hands `ViewClient::trailer` `{op: "cancel", request: n, videoId: "", why: ""}` for a request number it handed out. |

The app answers with `wiiutrailer` on `window` (a plain `CustomEvent`), `detail` one of:

| type | fields |
|---|---|
| `"play"` | `request`, `src` (the URL for `<video>`), `kind` (`"mp4"` or `"hls"`), `itag` (`"136+140"`, `"18"`), `client`, `title`, `length` in seconds, `steps` |
| `"error"` | `request`, `message` (the words to show), `refused` (`true` when the video won't play here at all, so the page doesn't ask again) |

`window.wiiu.app` sends two events to `window`, each after its handler, and still when the handler
throws:

| type | fires when | source |
|---|---|---|
| `wiiususpend` | The page went hidden, after `app.onsuspend`. | `AppBridge.h` `appScript` |
| `wiiuresume` | The page came back, after `app.onresume`. | `AppBridge.h` `appScript` |

## Long calls

A bridge call that can hold the page or the screen for more than about half a second has to expose
a pending state, the way `community.pending` does, or say here why it doesn't. While it's pending a
page shows a notice in its own style, so the console never looks frozen. Read the state right after
the call and again on its change, and take the notice down when it goes false or the call answers,
whichever is first.

What the code shows today, with nothing measured on a console:

| call | what can take long | pending state |
|---|---|---|
| `community.post(o)` | The Miiverse library's setup, a PNG picture's conversion to JPEG on the community thread, and the switch to the post screen. | `community.pending` and `wiiucommunitypending`. |
| `community.open(o)` | The library's setup and the switch to the portal. | The same. |
| `discovery.start(options)` | The probe, its socket and the answers run on their own thread; a start joins the run before it, up to about 50 ms (`Discovery.cpp`). | `discovery.running`. |
| Focusing a text field | The first keyboard: `nn::swkbd::Create` and its file system client run on the frame thread before a frame is drawn (`present/Screen.cpp` `makeKeyboard`). | None. It isn't a bridge call. An app calls `Screen::prepareKeyboard()` at start to make the keyboard before the page needs it. |
| `player.load`, `unload`, `seek`, `setQuality` | They run on the engine thread and join the player's probe, file or stream threads (`Router.cpp`, `FfmpegBackend.cpp`, `StreamPlayer.cpp`). How long a join waits isn't known. | None yet. The `state` event reports what the player does after. |
| `cookies.clearHost(host)` | It runs on the engine thread and takes the host's entries out of the disk cache (`CurlCacheManager::removeEntriesCoveredBy`). How long that takes isn't known. | None yet. |

`sound.play` loads nothing: the app loads every sound once at start. The other calls copy, queue or
send and return.

## Calling before the service exists

The code has no queue or error for an early call. A page whose origin is not named gets no
`window.wiiu`, so `window.wiiu` is `undefined`. A page whose origin is only in
`View::setBridgeOrigins` has no `window.wiiu.player`, so `window.wiiu.player` is `undefined`. A
page that checks `window.wiiu && window.wiiu.has && window.wiiu.has("player")` is safe in every
case, except that `has` is also missing under `WEBKIT_BRIDGE_CAPABILITIES=0`.

TypeScript declarations for every object on `window.wiiu` are in
[window-wiiu.d.ts](window-wiiu.d.ts). `check-wiiu-dts.py` compares them with the bridge's version,
capability names, key map, sound names and rumble patterns, and CI runs it.

See also [the web platform page](../web.md) and [the media page](../media.md).
