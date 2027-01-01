# Releasing Biscotti

How a Biscotti release leaves the repo it's made in and becomes the public Biscotti repo, and what I
check on the way. `scripts/export-lib` does the copying and the checks. Creating the GitHub repo,
pushing and making it public are steps I take by hand. Status: provisional.

## What a release is

- One squashed commit, `Biscotti X.Y.Z`, on the public repo's `main`, tagged `vX.Y.Z` there.
- A `Biscotti-vX.Y.Z` tag in the repo it came from, whose message has `public <sha>`, the public
  commit. The next export and `scripts/export --biscotti` read it.
- The tree is `webkit/` as committed, minus the probes and the gates that read the other apps
  (`export-lib` prints both lists as `staying here, not exported:`), plus `licenses/`, `template/`,
  `template-native/` and `PINS`. `PINS` lists every download the build makes, with the hash it's
  checked against, and a download with no hash stops the export.

## Checklist

1. Set the version. `BiscottiVersion.h` has `BISCOTTI_VERSION_MAJOR`, `_MINOR`, `_PATCH` and
   `BISCOTTI_VERSION_STRING`; `export-lib` refuses a version they don't say. Land that the usual
   way: issue, branch, merge commit.
2. Dry run from a clean `main`: `scripts/export-lib vX.Y.Z`. It stages the tree, runs
   `check-publishable` (`check-publishable: N files, nothing identifying`) and `check-lib-tree`
   (`check-lib-tree: the tree has every file its build names outside src/ and build/`), makes the
   commit in a scratch clone and prints its size. Nothing is pushed.
3. Optional, the full local run: stage with `scripts/export-lib --stage DIR`, commit it into a
   fresh repo, push it to a bare repo on the Mac through this repo's hooks with
   `scripts/lib-exemptions` written into it, clone that into an empty folder and build the
   samples from the clone. "What I ran" below is that run.
4. Push: `scripts/export-lib vX.Y.Z --push`. The first time, it creates `<you>/Biscotti` private
   with `gh repo create`. The public clone pushes through this repo's pre-push hook, with this
   checkout's style scan exemptions moved to their library paths and left untracked, so the scan
   holds the public tree to the same rules. It tags `Biscotti-vX.Y.Z` here.
5. Push the tag here by name: `git push origin refs/tags/Biscotti-vX.Y.Z`.
6. Check the private repo from outside: clone it into an empty folder, `git describe --tags`
   says `vX.Y.Z`, then `python3 check-env-docs.py` (`N switches read, all documented or
   allowed`), `sh sdkheaders/syntax.sh`, `./new-app MyNative --native` and a build of
   `samples/coresample` and `../MyNative` with `-DDEPS_PREFIX` at a deps prefix
   ([From a clean checkout](clean-checkout.md) has the full walkthrough).
7. Collect the [source files](#source-files) and attach them to the Biscotti release.
8. Make the repo public in its settings, after 6 and 7.
9. Apps: a web or native app's `BISCOTTI_TAG := vX.Y.Z` now resolves, so `scripts/export` can pin
   it. A plugin pins with `scripts/export --biscotti vX.Y.Z`.

A release candidate stops before 4: the commit and a `Biscotti-vX.Y.Z-rcN` tag go to a bare repo on
the Mac only, and nothing is tagged here.

## Source files

Run these from the checkout that made the release, after `webkit/fetch.sh`. Use an empty folder
for `DIR`. The first command checks the library downloads against their pins. `PINS` also lists
the CafeGLSL compilers, which stay out of the source release.

```bash
scripts/export-lib --sources DIR
commit=$(awk '$1 == "git" && $2 == "webkitty" {print $3}' DIR/PINS)
file=webkitty-$commit.tar.gz
git -C webkit/src/webkitty archive --format=tar.gz --prefix=webkitty/ "$commit" >"DIR/$file"
(cd DIR && shasum -a 256 "$file" >>SHA256SUMS && shasum -a 256 -c SHA256SUMS)
```

Archive the pinned commit directly. The working files have the port and patch applied, and
the sparse checkout leaves out files that Git may need to download for the archive. If every
command succeeds, attach all files in `DIR`, including `PINS` and `SHA256SUMS`, to the
Biscotti repo's `vX.Y.Z` release.

## Pinning Biscotti: a proposal

Two ways pin the engine today. A web or native app names `BISCOTTI_URL` and `BISCOTTI_TAG` in its
Makefile and `export` resolves the tag with `git ls-remote`. A plugin gets the pin from
`export --biscotti vX.Y.Z`, which reads the `Biscotti-vX.Y.Z` tag here. Both write the same
`.gitmodules` and `biscotti/` gitlink.

Proposed for 0.3, not built: one way, the Makefile's `BISCOTTI_TAG` (and `BISCOTTI_URL`) for every
kind, plugins included. `export` takes the commit from the `Biscotti-vX.Y.Z` tag here, checks that
`BISCOTTI_URL`'s `vX.Y.Z` is that commit, and stops when either is missing or they differ.
`--biscotti` and `--biscotti-url` go. Why this one: the pin lives in the app's own tracked files,
where a reader of the published repo sees it, the export can't come out different because a flag was
left off, and the check against both tags catches a public repo that moved.

## What I ran

The 0.2.0-rc1 dry run, 2026-10-05, all on the Mac: `export-lib --stage`, a bare repo, a push through
the pre-push hook with the moved exemptions, a `Biscotti-v0.2.0-rc1` tag in the bare repo only, a
clone of it into an empty folder (no `.scratch`, no `reference/`, no `wiiu/`), and devkitPPC builds
from that clone against a deps prefix. `BiscottiVersion.h` still said 0.1.0, so the commit was made
by hand the way `export-lib` makes it.

| Step | Result |
|---|---|
| `export-lib --stage` | `check-publishable: 1390 files, nothing identifying`, `check-lib-tree` passed |
| `lib-exemptions` into the clone | 4 lines: `banner licenses`, `step licenses`, `todo webkitty.patch`, `vocabulary jsctest/regexp` |
| push to the bare repo through the pre-push hook | scan passed, `main` and `Biscotti-v0.2.0-rc1` went in |
| clone into an empty folder | 1390 files at `Biscotti-v0.2.0-rc1`, no `.scratch`, `reference/` or `wiiu/` |
| `src/malloc-2.8.6.c` (deps/compat builds it) | from a local copy, matched `PINS` |
| `libwiiucompat` from the clone's `deps/compat` | 18 objects, over a deps prefix built earlier |
| `samples/audiodemo` | ok, no WebKit, 2.8 of 64 MiB |
| `samples/coresample` | ok, no WebKit, 0.3 of 64 MiB |
| `samples/biscottiplayer` | ok, no WebKit, 7.6 of 64 MiB |
| `samples/draw2d` | ok, no WebKit, 2.4 of 64 MiB |
| `samples/inputdemo` | ok, no WebKit, 2.5 of 64 MiB |
| `samples/mediatest` | ok, no WebKit, 1.7 of 64 MiB |
| `samples/netdemo` | ok, no WebKit, 4.1 of 64 MiB |
| `posixprobe` | ok, no WebKit, 0.2 of 64 MiB |
| `./new-app MyNative --native`, then `make app` | ok, no WebKit, 2.5 of 64 MiB |
| Cemu: coresample, posixprobe, MyNative from the clone | each starts: `app: started in N ms, loop running`, and posixprobe's rows |

"No WebKit" is `no WebKit: 0 symbols in WebCore, WebKitLegacy, WebKit, JSC, WTF`. Every link also
passed `check-stwcx.py` (only devkitPPC's prebuilt libstdc++ and libsupc++, let through),
`check-alignment.py` and `check-codearea.py --type native`.

That run didn't cover `fetch.sh` and the engine build in the clone, or GitHub. 0.2.0 has since gone
out to a private Biscotti repo through steps 4 and 5, and the five apps pin it.
