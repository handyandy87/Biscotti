#!/usr/bin/env python3
"""Fails when a format string passed to OSReport uses the z, j or t length modifier.

Cafe OS formats OSReport's arguments itself and doesn't know those three, so %zu comes out as
"%zuu" with no number, and every argument after it lands in the wrong place. size_t is 32 bits on
the console: cast to unsigned and print %u, or to unsigned long long and print %llu. Helpers that
format with newlib's vsnprintf first and hand OSReport a finished line are fine.

Also checks calls to a macro that a file defines as OSReport, like `#define report(...)
OSReport(__VA_ARGS__)`, and the lines a .patch file adds.

  check-osreport-format.py [file ...]

With no files, checks every C, C++ and patch file git tracks in this repo.
"""
import os
import re
import subprocess
import sys

SOURCE = re.compile(r"\.(c|cc|cpp|cxx|h|hh|hpp|m|mm|inc|patch)$")
WRAPPER = re.compile(r"^\s*#\s*define\s+(\w+)\s*\([^)]*\)\s*OSReport\s*\(", re.M)
CONVERSION = re.compile(r"%(%|[-+ #0']*(?:\*|\d+)?(?:\.(?:\*|\d+))?(hh|h|ll|l|L|q|j|z|t)?([a-zA-Z]))")
BAD = {"j", "z", "t"}


def added_lines(text):
    """A patch's added lines as source, each keeping its line number in the patch."""
    lines = []
    for number, line in enumerate(text.split("\n"), start=1):
        if line.startswith("+") and not line.startswith("+++"):
            lines.append((number, line[1:]))
    return lines


def tokens(lines):
    """Identifiers, string literals and punctuation, with comments and character literals left
    out. Each is (kind, text, line number)."""
    out = []
    in_comment = False
    for number, line in lines:
        i = 0
        n = len(line)
        while i < n:
            if in_comment:
                end = line.find("*/", i)
                if end == -1:
                    break
                in_comment = False
                i = end + 2
                continue
            c = line[i]
            if line.startswith("//", i):
                break
            if line.startswith("/*", i):
                in_comment = True
                i += 2
                continue
            if c.isspace():
                i += 1
                continue
            if c.isalpha() or c == "_":
                j = i
                while j < n and (line[j].isalnum() or line[j] == "_"):
                    j += 1
                word = line[i:j]
                if j < n and line[j] == '"' and word in ("u8", "u", "U", "L"):
                    i = j
                    continue
                out.append(("name", word, number))
                i = j
                continue
            if c == '"' or c == "'":
                j = i + 1
                while j < n and line[j] != c:
                    j += 2 if line[j] == "\\" else 1
                if c == '"':
                    out.append(("string", line[i + 1:j], number))
                i = j + 1
                continue
            out.append(("punct", c, number))
            i += 1
    return out


def bad_conversions(fmt):
    return [m.group(0) for m in CONVERSION.finditer(fmt) if m.group(2) in BAD]


def check_text(text, is_patch=False):
    """Every (line, function, conversion) in `text` that OSReport would print wrong."""
    lines = added_lines(text) if is_patch else list(enumerate(text.split("\n"), start=1))
    source = "\n".join(line for _, line in lines)
    names = {"OSReport"} | set(WRAPPER.findall(source))
    found = []
    toks = tokens(lines)
    for index, (kind, text_, number) in enumerate(toks):
        if kind != "name" or text_ not in names:
            continue
        if index + 1 >= len(toks) or toks[index + 1][1] != "(":
            continue
        fmt = ""
        k = index + 2
        while k < len(toks) and toks[k][0] in ("string", "name") and toks[k][1] not in names:
            if toks[k][0] == "string":
                fmt += toks[k][1]
            k += 1
        if k < len(toks) and toks[k][1] not in (",", ")"):
            continue
        for conversion in bad_conversions(fmt):
            found.append((number, text_, conversion))
    return found


def tracked_files(root):
    listed = subprocess.run(["git", "-C", root, "ls-files", "-z"], check=True, capture_output=True).stdout
    return [os.path.join(root, p) for p in listed.decode().split("\0") if p and SOURCE.search(p)]


def main():
    here = os.path.dirname(os.path.abspath(__file__))
    root = subprocess.run(["git", "-C", here, "rev-parse", "--show-toplevel"], check=True,
                          capture_output=True, text=True).stdout.strip()
    paths = sys.argv[1:] or tracked_files(root)
    bad = []
    for path in paths:
        with open(path, encoding="utf-8", errors="replace") as f:
            text = f.read()
        if "OSReport" not in text:
            continue
        for number, name, conversion in check_text(text, path.endswith(".patch")):
            bad.append(f"{os.path.relpath(path, root)}:{number}: {name} can't print {conversion}")
    if bad:
        print("OSReport doesn't know the z, j or t length modifiers; cast and use %u or %llu:", file=sys.stderr)
        print("\n".join(bad), file=sys.stderr)
        sys.exit(1)


if __name__ == "__main__":
    main()
