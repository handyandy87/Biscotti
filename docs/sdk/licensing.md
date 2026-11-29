# Licensing

What each part of Biscotti is licensed under, and what that means for an app that links it. The
license files are `LICENSE` (GPL-3.0) and `NOTICE` in `webkit/`, and the texts in `wiiu/licenses/`.
Each app's own `NOTICE` lists the third-party components that app links, with versions.

## Biscotti

Biscotti's own code is GPL-3.0: the Wii U embedding in `port/`, `present/`, `media/`, `deps/compat/`
and the test apps in `webkit/`. An app that links it is a combined work and is GPL-3.0 too.

Files that came from somewhere else keep their own headers, and those apply to them. The port
files and `webkitty.patch` are changes to WebKit. The build scripts that make the static libraries
are part of the source.

## GPL-3.0 code in the media layer

`media/moonlight/decode.c` and `present.c` are from moonlight-wiiu by GaryOderNichts, which is
GPL-3.0 and is a port of Moonlight Embedded (Copyright (C) 2015-2019 Iwan Timmer, GPL-3.0 or later
as its headers say). moonlight-wiiu's own files carry no copyright line. Every app but jsctest links
them. A program that links them is conveyed under GPL-3.0 with its source. They stay in the tree,
credited in each app's NOTICE, and there's no plan to replace them: Biscotti and every app on it are
GPL-3.0, which is what they need.

## Third-party components

All of these link statically.

| Component | License | What it asks of an app |
|---|---|---|
| WebKit (WebCore, WebKitLegacy, JavaScriptCore, WTF) | LGPL 2 and 2.1, BSD-style; per-file headers apply | A user must be able to relink with a changed library, so the object files or the build scripts ship. Whether every file is "or later" is unverified. |
| FFmpeg | LGPL 2.1 or later, built without `--enable-gpl`, `--enable-version3` and `--enable-nonfree` | The same relink rule. The sets of codecs are in `deps/ffmpeg-sets.txt`. Patent status of the codecs is not covered here. |
| cairo | LGPL 2.1 or MPL 1.1, used under LGPL 2.1 | The same relink rule. |
| ICU | Unicode license | Attribution. |
| OpenSSL | Apache-2.0 | The license text and a notice. |
| curl | curl license | Attribution. |
| nghttp2, libpsl, brotli, woff2, pixman, libxml2 | MIT | Attribution. |
| FreeType | FreeType License or GPL 2 or later, one of the two (see below); the apps use the FreeType License | A credit line in the documentation. |
| HarfBuzz, Fontconfig | MIT-style | Attribution. |
| libpng | PNG Reference Library License 2 | Attribution. |
| libjpeg-turbo | IJG and BSD 3-clause | The credit "based in part on the work of the Independent JPEG Group". |
| libwebp | BSD 3-clause | Attribution. |
| ABPFilterParser (the ad filter, from webkitty's MorphOS embedding) | MPL 2.0, which lets it be combined with GPL code | The license text, and its source files available, which they are, unchanged, in the webkitty checkout. |
| moonlight-wiiu and Moonlight Embedded (`media/moonlight`) | GPL-3.0 | The app is GPL-3.0 with its source, and the copyright and license named. |
| zlib (devkitPro ppc-zlib) | zlib license | Keep the notice in source; an acknowledgment in documentation is appreciated, not required. Text read from the installed package, see below. |
| SQLite | Public domain | None. |
| Litefin web files (LitefinU) | MPL-2.0 with Exhibit B, "Incompatible With Secondary Licenses"; its package.json names GPL-2.0, the app follows the LICENSE file | Shipped as separate files next to Litefin's LICENSE, loaded at run time, not combined with GPL-3.0 code. The app's patches to them stay MPL-2.0 with source in the repo. |
| dlmalloc | Public domain | None. |
| wut | zlib license | Keep the notice in source. Verified, see below. |
| newlib | Per-file: BSD-style (Red Hat, Berkeley and others) | Keep each file's notice; the binary-form clause asks for the notice in documentation. Verified for the file's text, unverified for which files an app links. |
| libgcc, libstdc++ | GPL-3.0 or later with the GCC Runtime Library Exception 3.1 | None beyond the exception's conditions. Verified for the libstdc++ headers and the exception; unverified for the installed libgcc archive. |
| Mozilla CA bundle in `fetch.sh` | MPL 2.0, per the page curl publishes it on; the file carries no license text | Verified for the page's statement, unverified for the text's source. |
| CafeGLSL, the build-time shader compiler | MIT, text read from the release (see below) | Build machine only. Nothing of it links into an app. Verified for the license; unknown for the output. |

## Data an app downloads

Biscotti Web's Block Ads downloads EasyList, and EasyPrivacy with Also Block Trackers, from
easylist.to to the SD card. The lists aren't in the app. They're dual licensed under GPL-3.0 or
later and CC BY-SA 3.0 Unported or later, and "The EasyList authors (https://easylist.to/)" is the
credit their license page asks for. Biscotti Web names them, their authors and both licenses in its
NOTICE (the About page), credits them under Also Block Trackers in Settings, and keeps each list's
own header, which links its license, in the copy it saves. Taking out the element hiding rules is a
change to the list, which both licenses allow; the copy stays on the console and isn't passed on.

## FreeType, the toolchain runtimes and the CA bundle

What the texts say, read on 2026-10-05. It isn't legal advice, and it changes no license file. Each
row has a mark: Verified means I read the text named, Unverified means I didn't or couldn't.

| Part | What the text says | Source | Mark |
|---|---|---|---|
| FreeType 2.14.3, the two licenses | "we distribute it under two mutually exclusive open-source licenses". A user must "choose *one*" and obey all of its terms. The two are the FreeType License (`docs/FTL.TXT`) and GPL version 2 (`docs/GPLv2.TXT`, "any later version can be used also"). | `LICENSE.TXT` at the top of the `freetype-2.14.3.tar.xz` that `fetch.sh` pins | Verified |
| FreeType, which one a GPL-3.0 work uses | `LICENSE.TXT` says the FTL "is compatible to the GNU General Public License version 3, but not version 2", and that the FTL is incompatible with GPL 2 because of its advertisement clause. The GPL 2 option says "or any later version", which would also reach GPL 3. The apps use the FTL, which needs the credit line "Portions of this software are copyright (c) <year> The FreeType Project" in the documentation. The apps' NOTICE files carry that credit. | `LICENSE.TXT` and `docs/FTL.TXT` in the same tarball | Verified for the wording. Which option to name is my call. |
| FreeType's bundled parts | BDF and PCF drivers, `fthash.c`: X Window style. gzip module: zlib license. Four `autofit/ft-hb-*` files: HarfBuzz "Old MIT". MD5 checksum code: public domain. | `LICENSE.TXT` | Verified |
| zlib 1.3.1 (devkitPro `ppc-zlib`) | zlib license, "(C) 1995-2022 Jean-loup Gailly and Mark Adler". Free for any use. Altered source must be marked, the notice stays in source, an acknowledgment in documentation is "appreciated but is not required". | `/opt/devkitpro/portlibs/ppc/licenses/ppc-zlib/LICENSE`, package `ppc-zlib-1.3.1-1` | Verified |
| wut 1.9.1 | zlib license, "Copyright (c) 2015-present devkitPro, wut Authors". The package metadata says `zlib` too. | `LICENSE.txt` in a wut checkout (commit cc35feb, 2026-10-02) and the pacman record for `wut-1.9.1-1`. The installed `/opt/devkitpro/wut` has no license file. | Verified for the text. The installed copy matching that checkout is unverified. |
| newlib 4.6.0 | "The newlib subdirectory is a collection of software from several sources. Each file may have its own copyright/license." The file lists 14 or more holders (Red Hat BSD, Berkeley BSD, David M. Gay, Sun, Hewlett Packard and others). Binary redistribution under the BSD terms must reproduce the notices in documentation. | `COPYING.NEWLIB` in devkitPro's newlib repository (master), read as a URL. The installed devkitPPC has no copy. | Verified for the text. Which files an app links is unverified. |
| libstdc++ 16.1.0 headers | "Under Section 7 of GPL version 3, you are granted additional permissions described in the GCC Runtime Library Exception, version 3.1" | `exception` and other headers under `/opt/devkitpro/devkitPPC/powerpc-eabi/include/c++/16.1.0/` | Verified |
| libgcc | Same license as libstdc++ in GCC's own tree. The installed `libgcc.a` carries no text, and the pacman record for `devkitppc-gcc-16.1.0-1` says `GPL-3.0-or-later`. | pacman record and the gcc include headers | Unverified for the archive itself |
| GCC Runtime Library Exception 3.1, effect on the binary | Target Code made by combining the Runtime Library with Independent Modules may be propagated "under terms of your choice", if the compilation was an Eligible Compilation Process (GCC alone, or with GPL-compatible software). It adds that the exception implies no general presumption that third-party software is unaffected by the license of GCC. For Biscotti it means libgcc and libstdc++ add no terms of their own to an app's binary. The app is GPL-3.0 anyway. | `gnu.org/licenses/gcc-exception-3.1.html` | Verified (summary of the page, not the full text) |
| Mozilla CA bundle `cacert-2026-09-25.pem` | "The PEM file is only a converted version of the original one and thus it is licensed under the same license as the Mozilla source file: MPL 2.0". The file's own header says "Certificate data from Mozilla as of: Fri Sep 25 03:12:01 2026 GMT", converted by `mk-ca-bundle.pl` 1.33. It has no license text. | `curl.se/docs/caextract.html` and the file's header | Verified for the page's statement. The MPL 2.0 text itself is not in this tree: unverified. |

MPL 2.0 is a file-level copyleft. The bundle is shipped as a data file and not compiled in, so
whatever an app does with it, the file's own terms stay MPL 2.0 and its source is the file.

## CafeGLSL

CafeGLSL turns GLSL into GX2 shader binaries (GFD files) for the Wii U GPU. Its README calls it a
GLSL to GX2 compiler "based on Mesa", so it's a derivative of Mesa's GLSL compiler with a Latte
back end. The release comes from the project's GitHub releases page, `Exzap/CafeGLSL`, tag
`v1.0.0-rc1`, and the build downloads `cafeglsl-1.0.0-rc1-macos-arm64.tar.xz` pinned by SHA-256.
Two things in that release don't line up: the tag says 1.0.0-rc1 and the README inside says 0.3.0.

What the release carries, read from the unpacked archive:

- `LICENSE` is the MIT License as the SPDX template, with the placeholder line `Copyright (c)
  <year> <copyright holders>` never filled in. It names no holder.
- `README.md` ends with "Licensed under the MIT license, as Mesa is" and points to Mesa's license
  page for third-party licensing. No other license or notice file is in the archive.
- The archive holds `bin/glslcompiler`, `lib/libcafeglsl.a` and the headers. The binary links the
  system zlib and Homebrew's zstd dynamically.

What that allows, with a mark for each:

| Question | Answer | Mark |
|---|---|---|
| License of the compiler | MIT | Verified from the release's `LICENSE` and README. |
| Running it at build time | Allowed, MIT has no use restriction | Verified. |
| Redistributing the binary or library | Allowed if the MIT text and a copyright notice go with it, and the notice has no holder to name | Verified for the text, unknown for the holder. |
| Mesa's own notices inside it | Mesa's code is MIT-style, with some files under other permissive licenses; the archive doesn't list them | Unverified. |
| Whether a `.gsh` it writes carries its license | MIT says nothing about output, and a compiler's output is not usually a copy of the compiler; the GX2 shader structures in it are not licensed text | Unknown. |
| Source and repository terms on GitHub | Not read; this record is from the downloaded release only | Unverified. |

Biscotti's use is build time only. The `.gsh` files and the headers made from them are built into
the app, and the compiler is not shipped, so an app that uses `mk/shaders.mk` ships no CafeGLSL
code. If a package ever includes the compiler, it needs the MIT text and Mesa's notices with it.

## The audio codecs in FFmpeg's sets

Opus, Vorbis, FLAC and the Ogg demuxer are in the `tier2` and `full` sets. They're FFmpeg's own
code (`libavcodec/opus*`, `vorbis*`, `flac*` and `libavformat/oggdec.c` with its Ogg parsers), so
each is LGPL 2.1 or later like the rest of FFmpeg and the relink section below applies. None of
them calls libopus, libvorbis or libFLAC, which are BSD-3-Clause and aren't linked. `check-ffmpeg-license.py`
fails the build on any `--enable-lib*`. Code area over `tier2` without them, measured on a linked
test program: Opus 59 KB, Vorbis 36 KB (34 KB of tables Opus shares), FLAC 30 KB and its raw demuxer
8 KB, Ogg 49 KB, all together 174 KB. This records facts and decides nothing. Patent status of the
formats isn't covered here.

## The relink obligation for a static app

Biscotti's apps are one wuhb with WebKit, FFmpeg and cairo linked in statically. The LGPL asks four
things of a program that links an LGPL library this way (LGPL 2.1, section 6; WebKit's files are
LGPL 2 and 2.1 and FFmpeg is 2.1 or later, so the same section applies):

- The terms of the combined work must let the recipient modify it for their own use and reverse
  engineer it to debug those modifications.
- Each copy carries a notice that the library is used and is covered by the LGPL, with a copy of
  the license. The app's `NOTICE` and `wiiu/licenses/` hold these.
- The combined work is accompanied by the library's complete corresponding source, including any
  changes (`webkitty.patch`, the `deps/` scripts and the FFmpeg configure flags).
- Because the library is linked statically, section 6a applies: the work also comes with what a
  recipient needs to relink it against a modified library, which is the application's object files
  or source plus the link script and the build scripts that produce the wuhb. With the app under
  GPL-3.0, its source is shipped anyway, so this is met by shipping that source and the build
  steps in `docs/building.md`.

A release that links FFmpeg with `--enable-gpl`, `--enable-version3` or `--enable-nonfree` falls
under different terms, and `check-ffmpeg-license.py` fails the build on those and on any
`--enable-lib*`. This section records what the license text says. It isn't legal advice.

## Source for a binary

Whoever passes on an app built on Biscotti passes on its source with it: the app's own repo at the
release's tag, and Biscotti's repo at the commit the app's `biscotti/` submodule pins. Biscotti's
repo has the port, `webkitty.patch` and the build scripts, and `PINS` lists every download the build
makes with its SHA-256, and the webkitty commit. Keeping those downloads available beside a release
is not set up yet.

## Marks and Nintendo's files

Twitch's name and the images in `wiiu/TwitchU/branding/` belong to Twitch. Whether that art is original
is unverified. Nintendo's files are covered in [assets](assets.md): none ships.
