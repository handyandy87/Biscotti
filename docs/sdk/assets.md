# Assets

## Policy

No Nintendo-owned file is packed into an app's `.wuhb`, committed to a repo an app ships from, or
shipped in an SDK package. That covers the console browser's layouts, textures, fonts, models,
sounds and message packs, and anything derived from them that is a copy of the file.

The files the Wii U look needs are on the console. An app reads them from the console at run
time, by name, and draws without a file that isn't there.

## The reference kits

`reference/` holds files that came off the console and the tools and specs made from them. It stays
in this repo, outside `wiiu/`, so `scripts/export` can't reach it, and it is not copied into any
public Biscotti repo or SDK package. `scripts/check-publishable`, which every export runs, refuses a
file named or headed like one of the console's formats, and a copy of anything under
`reference/*/vendor` or `reference/*/preview` under any name. `reference/browser-ui/ELEMENTS.md` and
`reference/browser-player-ui/ELEMENTS.md` describe the layouts and controls the kits cover.

## What the code does today

Biscotti Web packs none of those files by default. `BISCOTTI_WEB_PACK_NINTENDO_ASSETS`, off unless a
build turns it on, copies layout textures, `Skin.dat`, `UserCss.dat`, `error.html`, a favicon, a
sound pack cut from `wiiu_surf.bfsar` and `AudioOnly.gtx` from `reference/` into the `.wuhb`. A
build with it on doesn't meet the policy and isn't for release.

## Native assets loader

`webkit/present/NativeAssets.h` reads them at run time. `docs/display.md` under "Native assets"
has the log lines and the details.

- `load(config)` once at start, then `open(name)`. What neither source has comes back null, and
  the app draws without it.
- The source is one value: the console's browser title, a packed folder, or the title first and the
  packed folder for any family the title didn't give.
- `families` picks the families to read. The rest aren't read from either source. `layouts`,
  `sounds`, `miiFiles` and `fontFiles` narrow a family to the names given.
- The title side tries the browser title for each region in turn (US, EU, JP) on its own FS
  client, with a bounded buffer and a cap on every file, and closes the client when loading is done.
- The `.oma` file table, SARC and the `wiiu_surf.bfsar` sound events are read with bounds on every
  size taken from the file.
- `useCache` and `freshCache` keep the title's assets between starts. The key is the title id, the
  size of each title file read and the request. No cache is handed back when a title file that's
  there didn't read or didn't decode. The app reads and writes the cache file.
- The `NativeAssets` object owns every asset it loaded. A pointer from `open` stays good until the
  next `load` or until the object goes away.
- `NATIVE_ASSETS` and `NATIVE_ASSETS_PACKED` in `env.txt` choose the source and the packed folder.
- `webkit/assetstest/` is the console app that loads every family and logs each one's source,
  count, bytes and time.

## What an app may ship

An app may ship files it made or has the right to ship: its own images, sounds, fonts, shaders and
pages. Whether the engine reads the CJK and system fonts from the console is unverified in the code.
