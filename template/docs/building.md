# Building

You need devkitPPC, wut and what the engine's README lists. The Dockerfile pins the toolchain. The
engine is the folder `BISCOTTI` in the Makefile names. When that's the `biscotti/` submodule, fetch
it first:

```bash
git submodule update --init
```

Then build:

```bash
make
```

The first `make` fetches and builds the engine, which takes a long time. After that:

| Command | What it does |
|---|---|
| `make app` | Rebuilds the app alone. |
| `make syntax` | Checks `src/` against devkitPPC with no engine build. |
| `make page-check` | Checks the page's scripts with node. |

The link checks the ELF the way the console's loader would and deletes one it would refuse, so a
`TemplateWebApp.wuhb` next to the Makefile is one that passed.

The page is in `data/web/`, and the engine is the folder `BISCOTTI` in the Makefile names.
