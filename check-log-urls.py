#!/usr/bin/env python3
"""Fails when a log call prints a whole URL.

A URL can carry a token in its query, so a log line gets the host or the path, never the string.
A call counts when its name is OSReport, a *_LOG macro or a log, logLine or m_log call, and an
argument is a URL's text: url().string(), url.c_str(), urlString or a variable named url.
An allowlist line is "path<TAB>statement<TAB>reason" for a call that prints a URL known to hold no
secret, the statement being the call with its whitespace squeezed to single spaces.

  check-log-urls.py [ROOT] [--allowlist FILE]

ROOT is the repo root, which defaults to the parent of this file's folder. The allowlist defaults
to log-urls-allow.txt next to this file.
"""
import argparse
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOTS = ("webkit/port/Source/WebCore/platform/wiiu", "webkit/media", "webkit/present", "wiiu/SpotifyConnectU")
LOG_CALL = re.compile(r"(?<![\w])(?:OSReport|\w*_LOG|log|logLine|m_log|ilog)\s*\(")
URL_ARG = re.compile(r"\burl\s*\(\s*\)\s*\.\s*string\s*\(|\b\w*[uU]rl\w*\s*(?:\.|->)\s*c_str\s*\(|"
                     r"\b\w*[uU]rlString\b|\b\w*[uU]rl\w*\s*\.\s*string\s*\(")
# A variable named url as an argument of the log call itself, not of a call inside it.
BARE_URL = re.compile(r"[,(+]\s*url\s*[,)+]")
SKIP = {".git", ".scratch", "build", "node_modules"}


def statements(text):
    for m in LOG_CALL.finditer(text):
        depth, i, quote = 1, m.end(), None
        while i < len(text) and depth:
            ch = text[i]
            if quote:
                if ch == "\\":
                    i += 1
                elif ch == quote:
                    quote = None
            elif ch in "\"'":
                quote = ch
            elif ch == "(":
                depth += 1
            elif ch == ")":
                depth -= 1
            i += 1
        yield text.count("\n", 0, m.start()) + 1, " ".join(text[m.start():i].split())


def strip_strings(stmt):
    return re.sub(r'"(?:\\.|[^"\\])*"', '""', stmt)


def outer(stmt):
    """The statement with every parenthesized group inside the log call's own parentheses emptied."""
    inner = re.compile(r"\([^()]*\)")
    head, rest = stmt.split("(", 1)
    while True:
        squeezed = inner.sub("", rest)
        if squeezed == rest:
            return head + "(" + rest
        rest = squeezed


def check_source(path, text, allowed=()):
    bad = []
    for line, stmt in statements(text):
        text = strip_strings(stmt)
        if (URL_ARG.search(text) or BARE_URL.search(outer(text))) and (path, stmt) not in allowed:
            bad.append(f"{path}:{line}: log call prints a whole URL: {stmt[:100]}")
    return bad


def load_allowlist(path):
    allowed = set()
    if os.path.exists(path):
        with open(path) as f:
            for raw in f:
                if raw.strip() and not raw.startswith("#"):
                    parts = raw.rstrip("\n").split("\t")
                    if len(parts) != 3 or not parts[2].strip():
                        raise SystemExit(f"{path}: need path, statement and reason separated by tabs: {raw.strip()[:60]}")
                    allowed.add((parts[0], parts[1]))
    return allowed


def scan(root, allowed):
    bad = []
    for top in ROOTS:
        for dirpath, dirs, files in os.walk(os.path.join(root, top)):
            dirs[:] = [d for d in dirs if d not in SKIP]
            for name in sorted(files):
                if name.endswith((".cpp", ".h", ".mm", ".c")):
                    path = os.path.join(dirpath, name)
                    with open(path, errors="replace") as f:
                        bad += check_source(os.path.relpath(path, root), f.read(), allowed)
    return bad


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("root", nargs="?", default=os.path.dirname(HERE))
    ap.add_argument("--allowlist", default=os.path.join(HERE, "log-urls-allow.txt"))
    args = ap.parse_args()
    bad = scan(args.root, load_allowlist(args.allowlist))
    for line in bad:
        print(line)
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
