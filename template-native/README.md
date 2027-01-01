# TemplateNativeApp

A native app for the Wii U, on the Biscotti core. It's C++ with no browser in it.

## What it does

- Draws "Hello" on the TV and the GamePad.
- Changes the color behind it from any controller.

## What you need

- A Wii U running Aroma.

## Install

1. Download `TemplateNativeApp.wuhb` from this repo's Releases page.
2. Copy it to `sd:/wiiu/apps/`.
3. Open it from the Wii U Menu.

## Controls

| Input | What it does |
|---|---|
| A | Changes the color |
| HOME | Opens the HOME Menu |

## If something goes wrong

The app keeps its files in `sd:/wiiu/templatenativeapp/`.

- **Log.** `log.txt` has this run and `log.prev.txt` the one before. Send both, and say what you did
  before it went wrong and which version you have.
- **Less in the log.** `LOG_LEVEL=info` on a line in `env.txt` drops the debug lines.

## More

- [Building](docs/building.md)

## Built with AI assistance

The code and docs here were done with AI help. That doesn't mean I did nothing and let it
vibecode the whole thing unchecked. I directed, reviewed and tested everything in here. This
wasn't thrown together without planning, thought or care.

If you'd rather not run software built that way, that's fair. I'd sooner you knew before you
install anything.

## License

GPL-3.0 (`LICENSE`). `NOTICE` lists what the app links and where it came from.
