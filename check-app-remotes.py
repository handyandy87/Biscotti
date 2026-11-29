#!/usr/bin/env python3
"""Fails when an app that builds an IdleScreen attaches its Wii Remotes with no screensaver.

An app whose sources include IdleScreen.h has a screensaver, so the remote input it hands to
RemotesPage::attach or RemotesPage::start has to wake it. A nullptr idle argument leaves the
remote unable to end the screensaver.

  check-app-remotes.py [ROOT]

ROOT is the repo root, which defaults to the parent of this file's folder.
"""
import os
import re
import sys

CALL = re.compile(r"\b(?:attach|start)\s*\(([^;]*?)\)\s*;", re.S)
REMOTES = re.compile(r"\b\w*[Rr]emotes\w*\s*(?:\.|->)\s*(attach|start)\s*\(")
SKIP = {".git", ".scratch", "webkit", "build", "node_modules"}


def split_args(text):
    args, depth, cur = [], 0, ""
    for ch in text:
        if ch in "([{":
            depth += 1
        elif ch in ")]}":
            depth -= 1
        if ch == "," and depth == 0:
            args.append(cur.strip())
            cur = ""
        else:
            cur += ch
    args.append(cur.strip())
    return args


def check_source(path, text):
    if "IdleScreen.h" not in text:
        return []
    bad = []
    for m in REMOTES.finditer(text):
        end = text.find(";", m.end())
        args = split_args(text[m.end():text.rfind(")", m.end(), end + 1)])
        if args and args[-1] in ("nullptr", "NULL", "0"):
            line = text.count("\n", 0, m.start()) + 1
            bad.append(f"{path}:{line}: remotes {m.group(1)} with a null idle in an app that has an IdleScreen")
    return bad


def scan(root):
    bad = []
    for top in sorted(os.listdir(root)):
        base = os.path.join(root, top)
        if top in SKIP or not os.path.isdir(base):
            continue
        for dirpath, dirs, files in os.walk(base):
            dirs[:] = [d for d in dirs if d not in SKIP]
            for name in files:
                if name.endswith((".cpp", ".h", ".mm")):
                    path = os.path.join(dirpath, name)
                    with open(path, errors="replace") as f:
                        bad += check_source(os.path.relpath(path, root), f.read())
    return bad


def main():
    root = sys.argv[1] if len(sys.argv) > 1 else os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    bad = scan(root)
    for line in bad:
        print(line)
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
