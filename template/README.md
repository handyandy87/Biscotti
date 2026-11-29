# TemplateWebApp

A web app for the Wii U, on the Biscotti engine. The page in `data/web/` fills the TV, the GamePad
mirrors it and takes touches and buttons, and the system keyboard comes up for text fields.

The page shows what the engine has (a feature probe), `window.wiiu`, where the app keeps its files
on the SD card, and a button that writes a line to the log.

## Installing

Download `TemplateWebApp.wuhb` from this repo's Releases page and copy it to `sd:/wiiu/apps/`. It
starts from the Wii U Menu under Aroma.

## Using it

The app keeps its files in `sd:/wiiu/templatewebapp/`:

- `log.txt` has this run's log, and `log.prev.txt` the one before. The page's `console.log` lines
  go there too.
- `env.txt` takes one `NAME=value` a line, read at start after the one the app ships with:
  - `WEBAPP_GAMEPAD=off` leaves the GamePad dark.
  - `WEBAPP_BRIDGE=off` keeps `window.wiiu` off the page.
  - `WEBAPP_FOREGROUND=off` keeps the HOME Menu from marking the page hidden.
  - `LOG_LEVEL=info` drops the debug lines.
- `start.txt` with an address on its first line loads that page in place of the packed one, for a
  page served from a computer while it's being written. That page gets no `window.wiiu`.
- `data/` holds the engine's cookies, web storage and disk cache.

The D-pad sends arrow keys, A Enter and B Escape, both sticks scroll, and a tap on the GamePad
clicks the page. On an error page, A tries again and B goes back to the Wii U Menu.

## If something is wrong

TemplateWebApp needs Aroma and the app copied to `sd:/wiiu/apps/`. The first start writes the
engine's fonts into `sd:/wiiu/templatewebapp/data/`, so it takes longer than the ones after it.

- **Reset.** Close the app, then delete `sd:/wiiu/templatewebapp/data/`. It holds caches, cookies,
  web storage and fonts, and the app makes it again on the next start.
- **What to send.** `sd:/wiiu/templatewebapp/log.txt` from the run that went wrong, `log.prev.txt`
  next to it if you started the app again since, and `env.txt` if you made one. Say what you did
  before it went wrong and which version you have. Read through `log.txt` before you post it.
- **Never share** `data/`, since it holds cookies, or the whole folder zipped.

## Building

devkitPPC, wut and the engine's own needs, which its README lists. The Dockerfile pins the
toolchain. The engine is the folder `BISCOTTI` in the Makefile names, which is `biscotti/`, a git
submodule, in a clone of this repo. Fetch it, then build:

```bash
git submodule update --init
make
```

The first `make` fetches and builds the engine, which takes a long time. After that, `make app`
rebuilds the app alone. `make syntax` checks `src/` against devkitPPC with no engine build, and
`make page-check` checks the page's scripts with node.

The link checks the ELF the way the console's loader would and deletes it when the loader would
refuse it, so a `TemplateWebApp.wuhb` next to the Makefile is one that passed.

## Built with AI assistance

The code and docs here were done with AI help. That doesn't mean I did nothing and let it
vibecode the whole thing unchecked. I directed, reviewed and tested everything in here. This
wasn't thrown together without planning, thought or care.

If you'd rather not run software built that way, that's fair. I'd sooner you knew before you
install anything.
