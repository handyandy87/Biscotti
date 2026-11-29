# Versions and support

## Numbers

- **Biscotti** is at 0.2.0, tagged `0.x.y`. The number is `BISCOTTI_VERSION` in `BiscottiVersion.h`,
  and the engine logs it as `biscotti: 0.2.0, window.wiiu 1.27.0` at the start of `initialize()`.
  See [stability](stability.md).
- **`window.wiiu`** has its own semver in `BridgeVersion.h`, since pages check it. A new member
  or capability is a minor, a change to an existing member's shape is a major, and a fix is a patch.
  Each capability that has a shape of its own (`sound`, `input`, `idle`, `app`, `chat`, `discovery`,
  `connect`, `videoplayer`, `wake`) carries a `version` field, so a page can check one without reading the
  bridge's.
- The [feature probe](features.md) and [js-runtime](js-runtime.md) are versioned with the engine
  pin, the WebKit build the engine is made from. A pin bump can change a row.

## What each mark promises

Every declaration is public, provisional or internal. The marks are in the headers and
[stability](stability.md) is written from them.

| mark | promise |
|---|---|
| public | Stays as it is through a minor release. At 0.x a change comes with the next minor and a line in that release's notes. From 1.0 it takes a major. |
| provisional | For apps, and its shape can change in any release. |
| internal | The engine's own. Not for apps, and it changes when the engine needs it to. |

A `window.wiiu` capability gets a mark too, and a page reads its version from `capabilities`.
Stable is the public mark, and the bridge's own semver rules above are what a stable member keeps.

| capability | mark |
|---|---|
| `version`, `capabilities`, `has`, `foreground`, `exit` | stable |
| `player` | stable |
| `keyboard`, `gamepad` (touch, buttons, sticks), `storage`, `mappedHosts`, `video`, `mediaSource`, `webAudio`, `compositing` | stable |
| `app`, `chat`, `trailer`, `sound`, `input`, `idle`, `discovery`, `connect`, `videoplayer`, `wake`, `gamepad.events`, `cookies`, `community` | provisional |

Nothing on the bridge is marked internal. A member that isn't in [window-wiiu](window-wiiu.md) or
[window-wiiu.d.ts](window-wiiu.d.ts) isn't for pages.

## Deprecation

- **Public**: a public declaration gets `BISCOTTI_DEPRECATED("use X")` in front of it, from
  `BiscottiVersion.h`, and a line in that release's notes. It stays for that whole minor and can go
  in the next one at the earliest. The compiler warns where an app uses it, and
  [stability](stability.md) lists it under Deprecated.
- **Provisional**: can change or go in any release, with a line in that release's notes.
  `BISCOTTI_DEPRECATED` first is optional.
- **Internal**: changes with no note.
- **`window.wiiu`**: a member follows the bridge's semver above. Taking one away or changing its
  shape is a major of the bridge, with a line in the notes.

## Binary compatibility

Native headers carry no binary ABI promise at 0.x. An app builds Biscotti from source with its own
toolchain, so nothing links against a prebuilt library of a different version. A header that moves
or changes name says so in the release notes. `Biscotti.h` leaves the internal header out unless
`BISCOTTI_WITH_INTERNAL` is defined, so an app sees what it depends on.

## License

Biscotti is GPL-3.0 for 0.1. This page records that, and [licensing](licensing.md) says what each
component asks of an app.

## Support

Biscotti is as is, GPL-3.0. 0.x can break between minors. I read issues when I can. There is no chat
server. Native samples are checked in Cemu and on one console. A report carries `log.txt` and, for a
web app, the `biscotti-features` output from the console run.
