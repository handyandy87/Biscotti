#!/usr/bin/env python3
"""Tests for check-core-includes.py, over small trees of its own."""

import os
import shutil
import subprocess
import sys
import tempfile

here = os.path.dirname(os.path.abspath(__file__))
SCRIPT = os.path.join(here, "check-core-includes.py")

CORE = """set(BISCOTTI_CORE_APP_SOURCES
    "${BISCOTTI_CORE_DIR}/media/ThreadWatch.cpp")
set(BISCOTTI_CORE_APP_HEADERS
    "${BISCOTTI_CORE_DIR}/media/ThreadWatch.h")
set(BISCOTTI_CORE_MEDIA_SOURCES
    "${BISCOTTI_CORE_DIR}/media/StreamPlayer.cpp")
set(BISCOTTI_CORE_SOUND_BANK_SOURCES
    "${BISCOTTI_CORE_DIR}/present/UiSoundBank.cpp")
set(BISCOTTI_CORE_DRAW2D_SOURCES)
"""


def tree(files):
    root = tempfile.mkdtemp(prefix="core-includes-")
    for path, text in files.items():
        full = os.path.join(root, path)
        os.makedirs(os.path.dirname(full), exist_ok=True)
        with open(full, "w") as f:
            f.write(text)
    return root


def base(**changes):
    files = {
        "webkit/core.cmake": CORE,
        "webkit/media/ThreadWatch.cpp": '#include "ThreadWatch.h"\n',
        "webkit/media/ThreadWatch.h": "#pragma once\n#include <cstdint>\n",
        "webkit/media/StreamPlayer.cpp": '#include "StreamPlayer.h"\n',
        "webkit/media/StreamPlayer.h": '#pragma once\n#include "Backend.h"\n',
        "webkit/media/Backend.h": '#pragma once\n#include "BiscottiPlayer.h"\n',
        "webkit/port/Source/WebKitLegacy/wiiu/BiscottiPlayer.h": "#pragma once\n",
        "webkit/present/UiSoundBank.cpp": '#include "UiSoundBank.h"\n',
        "webkit/present/UiSoundBank.h": "#pragma once\n",
    }
    files.update(changes)
    return tree(files)


def run(root):
    result = subprocess.run([sys.executable, SCRIPT, "--root", root], capture_output=True, text=True)
    return result.returncode, result.stdout + result.stderr


failures = []


def expect(name, condition, detail=""):
    if not condition:
        failures.append(f"{name}: {detail}")


code, out = run(base())
expect("a clean tree passes", code == 0 and "4 files in 4 components" in out, out)

code, out = run(base(**{"webkit/media/Backend.h": '#pragma once\n#include "Biscotti.h"\n'}))
expect("Biscotti.h two includes down fails", code == 1
       and "webkit/media/StreamPlayer.cpp (media): includes Biscotti.h through StreamPlayer.cpp -> StreamPlayer.h -> Backend.h" in out, out)

code, out = run(base(**{"webkit/media/ThreadWatch.h": '#pragma once\n#include "BiscottiInternal.h"\n'}))
expect("BiscottiInternal.h from a header fails for both files", code == 1 and out.count("includes BiscottiInternal.h") == 2, out)

code, out = run(base(**{"webkit/present/UiSoundBank.h": '#pragma once\n#include "AppSounds.h"\n'}))
expect("the sound bank counts as audio", code == 1 and "UiSoundBank.cpp (audio): includes AppSounds.h" in out, out)

for name in ("BiscottiBrowsing.h", "GamePadPage.h", "AppRemotes.h", "ComposedPage.h"):
    code, out = run(base(**{"webkit/media/StreamPlayer.cpp": f'#include "StreamPlayer.h"\n#include "{name}"\n'}))
    expect(f"{name} fails", code == 1 and f"includes {name}" in out, out)

code, out = run(base(**{"webkit/media/StreamPlayer.cpp": '#include "Missing.h"\n#include <cstdint>\n'}))
expect("an include it can't find and a system angle include pass", code == 0, out)

code, out = run(base(**{"webkit/media/StreamPlayer.cpp": '#include "Missing.h"\n#include <Biscotti.h>\n'}))
expect("an angle include of Biscotti.h fails", code == 1 and "includes Biscotti.h" in out, out)

code, out = run(base(**{"webkit/media/Backend.h": '#pragma once\n#include <BiscottiInternal.h>\n'}))
expect("an angle include two down fails", code == 1 and "includes BiscottiInternal.h through StreamPlayer.cpp -> StreamPlayer.h -> Backend.h" in out, out)

root = base()
os.remove(os.path.join(root, "webkit/media/ThreadWatch.h"))
code, out = run(root)
expect("a listed file that's gone fails", code == 1 and "webkit/media/ThreadWatch.h: listed in core.cmake's app and not there" in out, out)

# The library's own repo has the engine at its root, with no webkit/ in front, and carries the script.
def library(**changes):
    files = {path[len("webkit/"):]: text for path, text in base_files().items()}
    files.update(changes)
    return tree(files)


def base_files():
    root = base()
    found = {}
    for folder, _, names in os.walk(root):
        for name in names:
            full = os.path.join(folder, name)
            with open(full) as f:
                found[os.path.relpath(full, root)] = f.read()
    return found


root = library()
code, out = run(root)
expect("the library's layout passes", code == 0 and "4 files in 4 components" in out, out)
shutil.copy(SCRIPT, os.path.join(root, "check-core-includes.py"))
result = subprocess.run([sys.executable, "check-core-includes.py"], cwd=root, capture_output=True, text=True)
expect("the library's own copy needs no --root", result.returncode == 0 and "4 files" in result.stdout, result.stdout + result.stderr)
code, out = run(library(**{"media/Backend.h": '#pragma once\n#include "Biscotti.h"\n'}))
expect("the library's layout fails the same way", code == 1 and "includes Biscotti.h through StreamPlayer.cpp -> StreamPlayer.h -> Backend.h" in out, out)

if failures:
    print("\n".join(failures))
    sys.exit(1)
print("check-core-includes-test: all passed")
