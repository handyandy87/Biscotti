#!/usr/bin/env python3
"""Pulls regexp literals and RegExp("...") calls with string arguments out of a folder of .js files.

  extract-regexps.py <folder> > starshot.jsonl

One JSON object per line, {"p": pattern, "f": flags}, deduplicated and sorted. Only the
pattern text and the flags are kept, nothing about where they came from. Anything the
tokenizer takes for a literal that the engine then refuses is dropped by gen-cases.py.
"""
import json
import os
import re
import sys

# After one of these a slash starts a regexp; after anything else it divides.
KEYWORDS = {"return", "typeof", "instanceof", "in", "of", "new", "delete", "void", "throw", "case", "do", "else", "yield", "await"}
IDENT = re.compile(r"[A-Za-z_$][A-Za-z0-9_$]*")
NUMBER = re.compile(r"\.?[0-9][0-9A-Za-z_.]*")


def scan(src):
    """Yields (pattern, flags) for each regexp literal and (pattern, flags) for RegExp calls."""
    i, n = 0, len(src)
    prev = ("punct", "")
    braces = []  # one entry per open "{": True when it is a template's ${
    out = []
    while i < n:
        c = src[i]
        if c.isspace():
            i += 1
        elif src.startswith("//", i):
            j = src.find("\n", i)
            i = n if j < 0 else j
        elif src.startswith("/*", i):
            j = src.find("*/", i + 2)
            i = n if j < 0 else j + 2
        elif c in "'\"":
            j = i + 1
            while j < n and src[j] != c and src[j] != "\n":
                j += 2 if src[j] == "\\" else 1
            prev = ("string", src[i + 1:j])
            i = j + 1
        elif c == "`":
            i = template(src, i + 1, braces)
            prev = ("string", "")
        elif c == "}" and braces and braces[-1]:
            braces.pop()
            i = template(src, i + 1, braces)
            prev = ("string", "")
        elif c == "/":
            allowed = prev[0] == "punct" and prev[1] not in (")", "]", "}") or prev[0] == "word" and prev[1] in KEYWORDS
            if not allowed:
                prev = ("punct", "/")
                i += 1
                continue
            j, cls = i + 1, False
            while j < n and src[j] != "\n" and (cls or src[j] != "/"):
                if src[j] == "\\":
                    j += 1
                elif src[j] == "[":
                    cls = True
                elif src[j] == "]":
                    cls = False
                j += 1
            if j >= n or src[j] != "/":
                prev = ("punct", "/")
                i += 1
                continue
            k = j + 1
            while k < n and (src[k].isalnum() or src[k] in "_$"):
                k += 1
            out.append((src[i + 1:j], src[j + 1:k]))
            prev = ("regexp", "")
            i = k
        else:
            m = IDENT.match(src, i)
            if m:
                word = m.group(0)
                prev = ("word", word)
                i = m.end()
                if word == "RegExp":
                    call = re.compile(r"\s*\(\s*([\"'])((?:\\.|(?!\1).)*)\1\s*(?:,\s*([\"'])([a-z]*)\3)?\s*\)").match(src, i)
                    if call:
                        out.append((unescape(call.group(2)), call.group(4) or ""))
                continue
            m = NUMBER.match(src, i)
            if m and (c.isdigit() or src[i + 1:i + 2].isdigit()):
                prev = ("word", "0")
                i = m.end()
                continue
            if c == "{":
                braces.append(False)
            elif c == "}" and braces:
                braces.pop()
            prev = ("punct", c)
            i += 1
    return out


def template(src, i, braces):
    n = len(src)
    while i < n:
        if src[i] == "\\":
            i += 2
        elif src[i] == "`":
            return i + 1
        elif src.startswith("${", i):
            braces.append(True)
            return i + 2
        else:
            i += 1
    return n


def unescape(text):
    """The string a JS string literal's body spells, for the escapes minified code uses."""
    simple = {"n": "\n", "t": "\t", "r": "\r", "b": "\b", "f": "\f", "v": "\v", "0": "\0"}

    def one(m):
        e = m.group(1)
        if e[0] == "u":
            return chr(int(e[1:], 16))
        if e[0] == "x":
            return chr(int(e[1:], 16))
        return simple.get(e, e)

    return re.sub(r"\\(u[0-9a-fA-F]{4}|x[0-9a-fA-F]{2}|.)", one, text)


def main():
    seen = set()
    for root, _, files in os.walk(sys.argv[1]):
        for name in sorted(files):
            if not name.endswith(".js"):
                continue
            with open(os.path.join(root, name), encoding="utf-8", errors="replace") as f:
                for pattern, flags in scan(f.read()):
                    if pattern:
                        seen.add((pattern, "".join(sorted(set(flags)))))
    for pattern, flags in sorted(seen):
        print(json.dumps({"p": pattern, "f": flags}, ensure_ascii=True))


if __name__ == "__main__":
    main()
