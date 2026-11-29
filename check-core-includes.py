#!/usr/bin/env python3
"""Fails when a file in a Biscotti core component includes the engine or a page binding.

Reads each component's SOURCES and HEADERS lists from core.cmake and follows every quoted and angle include
from them, through the core's include folders, to the end. A file that gets to Biscotti.h,
BiscottiInternal.h, BiscottiBrowsing.h, a *Page.h, AppRemotes.h, AppSounds.h or ComposedPage.h
fails, with the chain that got there. So does a listed file that isn't there.

    check-core-includes.py              check webkit/core.cmake
    check-core-includes.py --root DIR   the same over another tree, for the tests

Run from webkit/, or from the top of the library's own repo, where core.cmake sits at the root, or
with --root at the top of either.
"""

import argparse
import os
import re
import sys

# The folders core.cmake's BISCOTTI_CORE_INCLUDES names, searched after the including file's own.
INCLUDE_DIRS = ["media", "present", "port/Source/WebKitLegacy/wiiu"]
BANNED = {"Biscotti.h", "BiscottiInternal.h", "BiscottiBrowsing.h", "AppRemotes.h", "AppSounds.h", "ComposedPage.h"}

LIST = re.compile(r"^set\(BISCOTTI_CORE_(\w+?)_(SOURCES|HEADERS)\b(.*?)\)", re.M | re.S)
ITEM = re.compile(r'"\$\{BISCOTTI_CORE_DIR\}/([^"]+)"')
INCLUDE = re.compile(r'^\s*#\s*include\s+["<]([^">]+)[">]', re.M)


def banned(name):
    base = os.path.basename(name)
    return base in BANNED or base.endswith("Page.h")


def engine_prefix(root):
    """"webkit/" in the private repo, "" in the library's own, where the engine is the root."""
    return "webkit/" if os.path.isfile(os.path.join(root, "webkit", "core.cmake")) else ""


def component_files(root):
    """{component: [path from the top]} from core.cmake's lists."""
    prefix = engine_prefix(root)
    with open(os.path.join(root, prefix + "core.cmake"), encoding="utf-8") as f:
        text = f.read()
    components = {}
    for name, _, body in LIST.findall(text):
        # The sound bank's list goes into audio's, and ui-sounds.cmake builds it for the web apps.
        files = components.setdefault("audio" if name == "SOUND_BANK" else name.lower(), [])
        files += [prefix + item for item in ITEM.findall(body)]
    return components


def resolve(root, name, including):
    prefix = engine_prefix(root)
    for folder in [os.path.dirname(including)] + [prefix + folder for folder in INCLUDE_DIRS]:
        path = os.path.normpath(os.path.join(folder, name))
        if os.path.isfile(os.path.join(root, path)):
            return path
    return None


def check(root):
    errors = []
    components = component_files(root)
    count = 0
    for component, files in sorted(components.items()):
        for start in files:
            if not os.path.isfile(os.path.join(root, start)):
                errors.append(f"{start}: listed in core.cmake's {component} and not there")
                continue
            count += 1
            # Depth first, with the chain to each file, each file once.
            seen = {start}
            todo = [(start, [start])]
            while todo:
                path, chain = todo.pop()
                with open(os.path.join(root, path), encoding="utf-8", errors="replace") as f:
                    names = INCLUDE.findall(f.read())
                for name in names:
                    if banned(name):
                        via = " -> ".join(os.path.basename(p) for p in chain)
                        errors.append(f"{start} ({component}): includes {os.path.basename(name)} through {via}")
                        continue
                    found = resolve(root, name, path)
                    if found and found not in seen:
                        seen.add(found)
                        todo.append((found, chain + [found]))
    return count, len(components), errors


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    here = os.path.dirname(os.path.abspath(__file__))
    parent = os.path.dirname(here)
    parser.add_argument("--root", default=parent if os.path.isfile(os.path.join(parent, "webkit", "core.cmake")) else here)
    args = parser.parse_args()
    count, components, errors = check(args.root)
    for error in errors:
        print(error, file=sys.stderr)
    if errors:
        sys.exit(1)
    print(f"core includes: {count} files in {components} components, none reach the engine or a page binding")


if __name__ == "__main__":
    main()
