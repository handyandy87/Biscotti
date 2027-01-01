# TemplateWebApp

A web app for the Wii U, on the Biscotti engine. Its page fills the TV, and the GamePad mirrors it.

## What it does

- Shows what the engine has, from a feature probe.
- Shows what `window.wiiu` offers and where the app keeps its files.
- Writes a line to the log from a button.

## What you need

- A Wii U running Aroma.

## Install

1. Download `TemplateWebApp.wuhb` from this repo's Releases page.
2. Copy it to `sd:/wiiu/apps/`.
3. Open it from the Wii U Menu. The first start takes longer than the ones after it.

## Controls

| Input | What it does |
|---|---|
| Touch | Clicks the page |
| D-pad, A, B | Arrow keys, Enter, Escape |
| Sticks | Scroll |

On an error page, A tries again and B goes back to the Wii U Menu.

## If something goes wrong

The app keeps its files in `sd:/wiiu/templatewebapp/`.

- **Log.** `log.txt` has this run and `log.prev.txt` the one before. Read through it before you
  post it.
- **Reset.** Close the app and delete `data/`. The app makes it again on the next start.
- **Never share** `data/`, or the whole folder zipped. It holds cookies.

## More

- [Settings](docs/settings.md)
- [Building](docs/building.md)

## Built with AI assistance

The code and docs here were done with AI help. That doesn't mean I did nothing and let it
vibecode the whole thing unchecked. I directed, reviewed and tested everything in here. This
wasn't thrown together without planning, thought or care.

If you'd rather not run software built that way, that's fair. I'd sooner you knew before you
install anything.

## License

GPL-3.0 (`LICENSE`). `NOTICE` lists what the app links and where it came from.
