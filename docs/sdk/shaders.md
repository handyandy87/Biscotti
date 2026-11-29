# Shaders

An app that draws with GX2 itself needs shaders in GX2's format. The console has no GLSL compiler,
so they are compiled on the build machine. `wiiu/mk/shaders.mk` is a make include that does it
for any app: GLSL in, a GFD file and a C header out, rebuilt when a source changes.

## How the engine does it

The engine's GL layer (`GLESWiiU.cpp`) finds shaders by hash. `glshaders/build.py` writes out the
GLSL that WebKit's TextureMapper would build at run time, compiles every program with CafeGLSL
and packs them into one cache, "GLSC", keyed by the FNV-1a hash of the two sources. A program
the cache doesn't hold is logged by name and not drawn. The screen's own shaders in
`present/shaders/` are compiled by `make shaders` in `webkit/` to headers that are committed. Both
use the same compiler, [CafeGLSL](licensing.md#cafeglsl), pinned by version and checksum.

`shaders.mk` is the same compile step with no cache and no hash, for an app whose shaders are its
own files.

## Using it

Put each pair in a folder as `NAME.vert` and `NAME.frag`, GLSL ES 1.00 (GLES 2) as the samples in
`wiiu/mk/test/shaders/` are. In the app's Makefile, after the `plugin.mk` or `module.mk` line:

    SHADERS := flat textured tint
    include $(WIIU)/mk/shaders.mk

Variables, all with defaults:

| Variable | Default | Meaning |
|---|---|---|
| `SHADERS` | none | Names of the pairs. |
| `SHADER_DIR` | `$(TOPDIR)/shaders` | Where the GLSL is. |
| `SHADER_OUT` | `$(TOPDIR)/$(BUILD)/shaders` | Where `NAME.gsh` and `NAME_gsh.h` go. |
| `SHADER_UNIFORM_MODE` | `register` | `register`, `block` or `auto`. See below. |
| `GLSLC` | unset | The whole compiler command, if set. |
| `CAFEGLSL_DIR` | `~/.cache/cafeglsl/cafeglsl-1.0.0-rc1-<host>` | A folder holding `bin/glslcompiler`. |

`make shaders` builds them alone. In an app's build the objects wait for the headers, so a plain
`make` does it. Two outputs per name:

- `NAME_gsh.h` holds the file as `static const unsigned char NAME_gsh[]`, 64-byte aligned.
  Include it as `shaders/NAME_gsh.h` (the build folder is on the include path) and load it:
  `WHBGfxLoadGFDShaderGroup(&group, 0, NAME_gsh)`.
- `NAME.gsh` is the same file, for packing into a `.wuhb` content folder and reading at run time.

`wiiu/mk/test/shadersample.c` loads the three test pairs and sets their attributes by the names
in the GLSL (`WHBGfxInitShaderAttribute`).

## Things the shaders need to know

- **Uniform mode.** A pair is compiled together so both stages agree. `register` puts uniforms in
  registers, set with `GX2SetVertexUniformReg` and `GX2SetPixelUniformReg`, and fails the build if
  a shader needs a block. `block` and `auto` use uniform blocks where needed, and then the app
  calls `GX2SetShaderMode(GX2_SHADER_MODE_UNIFORM_BLOCK)`. The compiler prints which mode it
  used.
- **Clip space is flipped against GL.** GL has a framebuffer's first row at the bottom of clip
  space and GX2 has it at the top. The engine's build adds `gl_Position.y = -gl_Position.y` to
  its vertex shaders. `shaders.mk` doesn't touch the source, so an app either does the flip in its
  vertex shaders or sends the geometry the other way up.
- **Versions.** The test shaders are GLSL ES 1.00. The screen's shaders are `#version 450`, which
  the compiler takes as well.

## Getting the compiler

The rule looks for `GLSLC` first, then `CAFEGLSL_DIR/bin/glslcompiler`. If that isn't there and
the machine runs macOS on arm64 or x86_64, or Linux on x86_64, it downloads the pinned host release
and checks its SHA-256. Other hosts set `CAFEGLSL_DIR` or `GLSLC` to a CafeGLSL 1.0.0-rc1 build.
The macOS binary needs zstd from Homebrew or MacPorts.

The compiler runs on the build machine only. The license is recorded in [licensing](licensing.md).

A public repo made by `scripts/export` doesn't get `shaders.mk` or the compiler yet, and its CI
image has no CafeGLSL. An app that ships from one commits the generated headers, as the screen
does, and builds from those.

## Testing

`wiiu/mk/test/shaders-test.sh` checks the rule:

- With a stand-in compiler that logs its calls: the first build compiles three pairs, a second
  compiles none, editing one source recompiles only that pair and rewrites its header, and
  touching the header script rewrites headers without compiling.
- With a real CafeGLSL, if one is in `CAFEGLSL_DIR`: the three pairs compile to files that start
  with `Gfx2`, an edited shader gives different bytes, a broken shader fails the build and leaves
  no output, and the sample compiles against the headers with devkitPPC.

None of it runs on a console or in Cemu. That a shader draws the right pixels is not tested.
