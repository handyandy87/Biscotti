#!/usr/bin/env python3
"""Fails when thread_local, __thread or _Thread_local reaches a console link.

elf2rpl refuses the TLS relocations (types 70 and 72, TPREL) those keywords produce, so the
link fails even though the code builds and passes every Mac test. Keep per-thread state in a
table keyed by thread id on the console, like TextMeasure.h and BiscottiNet.cpp do.

A use is fine inside a Mac-only region (#ifndef __WIIU__, #if !defined(__WIIU__), the #else of
#ifdef __WIIU__ or #if defined(__WIIU__), or anything under __APPLE__), in a Mac-only test file
(a path with a test, tests, fakes or *-stand-in folder, or a *-test file), or on a line that ends with
`// thread-local-ok: <reason>`. Comments and strings are ignored.

  check-thread-local.py [file ...]

With no files, checks every C and C++ file git tracks in this repo.
"""
import os
import re
import subprocess
import sys

SOURCE = re.compile(r"\.(c|cc|cpp|cxx|h|hh|hpp|inc|inl)$")
KEYWORDS = {"thread_local", "__thread", "_Thread_local"}
MARKER = re.compile(r"thread-local-ok:\s*\S")
DIRECTIVE = re.compile(r"^\s*#\s*(ifdef|ifndef|if|elif|else|endif)\b(.*)$")
MAC_DIRS = {"test", "tests", "fakes"}


def mac_only_path(path):
    parts = path.replace("\\", "/").split("/")
    if any(p in MAC_DIRS or p.endswith("stand-in") for p in parts[:-1]):
        return True
    return bool(re.search(r"(^|[-_.])tests?\.[^.]+$", parts[-1]))


def condition(kind, rest):
    """What a directive's condition says about the console: 'wiiu' when its true branch is the
    console's, 'mac' when its true branch is Mac-only, None when it says neither."""
    rest = re.sub(r"//.*|/\*.*?\*/", "", rest).strip()
    if kind == "ifdef":
        return {"__WIIU__": "wiiu", "__APPLE__": "mac"}.get(rest)
    if kind == "ifndef":
        return {"__WIIU__": "mac"}.get(rest)
    if kind in ("if", "elif"):
        compact = re.sub(r"\s+", "", rest)
        if compact in ("defined(__WIIU__)", "defined__WIIU__", "__WIIU__"):
            return "wiiu"
        if compact in ("!defined(__WIIU__)", "!defined__WIIU__", "!__WIIU__", "defined(__APPLE__)"):
            return "mac"
    return None


def strip_line(line, in_comment):
    """The line without comments and string or character literals, and whether a block comment
    is still open. The original text is kept for the marker."""
    out = []
    i = 0
    n = len(line)
    while i < n:
        if in_comment:
            end = line.find("*/", i)
            if end == -1:
                return "".join(out), True
            in_comment = False
            i = end + 2
            continue
        if line.startswith("//", i):
            break
        if line.startswith("/*", i):
            in_comment = True
            i += 2
            continue
        c = line[i]
        if c in "\"'":
            j = i + 1
            while j < n and line[j] != c:
                j += 2 if line[j] == "\\" else 1
            out.append(" ")
            i = j + 1
            continue
        out.append(c)
        i += 1
    return "".join(out), in_comment


def check_text(text, path="x.cpp"):
    """Every (line, keyword) in `text` that would reach a console link."""
    if mac_only_path(path):
        return []
    found = []
    stack = []  # each: [cond, in_else], cond from condition()
    in_comment = False
    for number, raw in enumerate(text.split("\n"), start=1):
        code, in_comment_next = strip_line(raw, in_comment)
        was_comment = in_comment
        in_comment = in_comment_next
        if not was_comment:
            m = DIRECTIVE.match(code)
            if m:
                kind, rest = m.groups()
                if kind in ("if", "ifdef", "ifndef"):
                    stack.append([condition(kind, rest), False])
                elif kind == "elif" and stack:
                    stack[-1] = [condition(kind, rest), False] if not stack[-1][1] else stack[-1]
                elif kind == "else" and stack:
                    stack[-1][1] = True
                elif kind == "endif" and stack:
                    stack.pop()
                continue
        words = set(re.findall(r"[A-Za-z_]\w*", code)) & KEYWORDS
        if not words:
            continue
        mac = any((cond == "mac" and not other) or (cond == "wiiu" and other) for cond, other in stack)
        if mac or MARKER.search(raw):
            continue
        for word in sorted(words):
            found.append((number, word))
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
        if not any(k in text for k in KEYWORDS):
            continue
        rel = os.path.relpath(path, root)
        for number, word in check_text(text, rel):
            bad.append(f"{rel}:{number}: {word} reaches the console link")
    if bad:
        print("elf2rpl refuses TLS relocations; use a table keyed by thread id on the console:", file=sys.stderr)
        print("\n".join(bad), file=sys.stderr)
        sys.exit(1)


if __name__ == "__main__":
    main()
