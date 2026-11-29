# TemplateNativeApp

A native app for the Wii U, on the Biscotti core. It's C++ with no browser in it: it draws "Hello"
on the TV and the GamePad, and A on any controller changes the color behind it.

## Installing

Download `TemplateNativeApp.wuhb` from this repo's Releases page and copy it to `sd:/wiiu/apps/`.
It starts from the Wii U Menu under Aroma.

## Using it

A on the GamePad, a Wii Remote or a Pro Controller changes the color. HOME opens the HOME Menu, and
the app picks up where it was when you come back.

The app keeps its files in `sd:/wiiu/templatenativeapp/`:

- `log.txt` has this run's log, and `log.prev.txt` the one before.
- `env.txt` takes one `NAME=value` a line, read at start after the one the app ships with:
  - `LOG_LEVEL=info` drops the debug lines.

## If something is wrong

TemplateNativeApp needs Aroma and the app copied to `sd:/wiiu/apps/`.

- **What to send.** `sd:/wiiu/templatenativeapp/log.txt` from the run that went wrong, `log.prev.txt`
  next to it if you started the app again since, and `env.txt` if you made one. Say what you did
  before it went wrong and which version you have.

## Building

devkitPPC, wut, CMake and Ninja. The Dockerfile pins the toolchain. The Biscotti core is in the
folder `BISCOTTI` in the Makefile names, which is `biscotti/`, a git submodule, in a clone of this
repo. Fetch it, build the libraries the core links, then the app:

```bash
git submodule update --init
make deps
make
```

`make deps` fetches and cross-builds cairo and the rest once, into `biscotti/build/deps-wiiu`. Point
`DEPS_PREFIX` somewhere else to use a copy you already have. `make syntax` checks `src/` against
devkitPPC with nothing built.

The link checks the ELF the way the console's loader would and deletes it when the loader would
refuse it or it has any WebKit in it, so a `TemplateNativeApp.wuhb` next to the Makefile is one that
passed.

## Built with AI assistance

The code and docs here were done with AI help. That doesn't mean I did nothing and let it
vibecode the whole thing unchecked. I directed, reviewed and tested everything in here. This
wasn't thrown together without planning, thought or care.

If you'd rather not run software built that way, that's fair. I'd sooner you knew before you
install anything.
