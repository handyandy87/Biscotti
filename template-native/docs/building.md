# Building

You need devkitPPC, wut, CMake and Ninja. The Dockerfile pins the toolchain. The Biscotti core
is the folder `BISCOTTI` in the Makefile names. When that's the `biscotti/` submodule, fetch it first:

```bash
git submodule update --init
```

Then build the libraries it links, and the app:

```bash
make deps
make
```

`make deps` fetches and cross-builds cairo and the rest once, into the core's `build/deps-wiiu`.
Point `DEPS_PREFIX` somewhere else to use a copy you already have. `make syntax` checks `src/` against
devkitPPC with nothing built.

The link checks the ELF the way the console's loader would. It deletes one the loader would refuse
or one with any WebKit in it, so a `TemplateNativeApp.wuhb` next to the Makefile is one that passed.

