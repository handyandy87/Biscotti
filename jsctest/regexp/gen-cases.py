#!/usr/bin/env python3
"""Builds regexps.jsonl and reference.txt from the pattern files in this folder.

  gen-cases.py [--jsc PATH]

Reads starshot-patterns.jsonl, engine-patterns.jsonl, upstream.data and handcases.py (the hand-written
syntax cases), writes extra.data (handcases.py in testRegExp's format, with results from the
regexp JIT), regexps.jsonl and reference.txt. Subjects for the extracted patterns are made up
from the patterns themselves with a fixed seed, so a rerun gives the same files. The reference
is what macOS's jsc prints for runner.js with its JavaScript JITs off and its regexp JIT on,
since its Yarr interpreter gets case-insensitive U+017F, U+0130 and U+0131 wrong. The Mac
comparison in run-mac.sh checks the same cases against it.
"""
import json
import os
import random
import re
import subprocess
import sys

try:
    import re._parser as sre_parse
    import re._constants as sre_constants
except ImportError:
    import sre_parse
    import sre_constants

HERE = os.path.dirname(os.path.abspath(__file__))
JSC = "/System/Library/Frameworks/JavaScriptCore.framework/Versions/A/Helpers/jsc"
JIT_FLAGS = ["--useBaselineJIT=false", "--useDFGJIT=false", "--useFTLJIT=false"]


def path(name):
    return os.path.join(HERE, name)


def run_jsc(jsc, input_text):
    tmp = path(".cases.tmp")
    with open(tmp, "w") as f:
        f.write(input_text)
    try:
        out = subprocess.run([jsc] + JIT_FLAGS + [path("runner.js"), path("mac-driver.js"), "--", tmp],
                             capture_output=True, text=True, check=True, timeout=600).stdout
    finally:
        os.unlink(tmp)
    return out


# Subjects made up from a pattern

PRINTABLE = [chr(c) for c in range(0x20, 0x7F)]


def pick_char(rnd, items, negate):
    chars = set()
    for op, av in items:
        if op == sre_constants.LITERAL:
            chars.add(chr(av))
        elif op == sre_constants.RANGE:
            lo, hi = av
            chars.update(chr(c) for c in range(lo, min(hi, lo + 300) + 1))
        elif op == sre_constants.CATEGORY:
            name = str(av)
            if "DIGIT" in name:
                chars.update("0123456789" if "NOT" not in name else "az_ -")
            elif "SPACE" in name:
                chars.update(" \t" if "NOT" not in name else "az09")
            elif "WORD" in name:
                chars.update("azAZ09_" if "NOT" not in name else " -.")
    if negate:
        pool = [c for c in PRINTABLE + ["\u00e9", "\u20ac"] if c not in chars]
    else:
        pool = sorted(chars)
    return rnd.choice(pool) if pool else "x"


def gen(tree, rnd, groups, depth=0):
    out = []
    for op, av in tree:
        name = str(op)
        if op == sre_constants.LITERAL:
            out.append(chr(av))
        elif op == sre_constants.NOT_LITERAL:
            out.append(rnd.choice([c for c in "abxyz019 " if ord(c) != av]))
        elif name == "ANY":
            out.append(rnd.choice("abxyz019 -_"))
        elif op == sre_constants.IN:
            negate = any(o == sre_constants.NEGATE for o, _ in av)
            out.append(pick_char(rnd, [(o, a) for o, a in av if o != sre_constants.NEGATE], negate))
        elif op == sre_constants.BRANCH:
            out.append(gen(rnd.choice(av[1]), rnd, groups, depth + 1))
        elif op == sre_constants.SUBPATTERN:
            text = gen(av[3], rnd, groups, depth + 1)
            if av[0] is not None:
                groups[av[0]] = text
            out.append(text)
        elif op in (sre_constants.MAX_REPEAT, sre_constants.MIN_REPEAT):
            lo, hi, sub = av
            top = min(hi, lo + 3) if depth < 3 else lo
            out.append("".join(gen(sub, rnd, groups, depth + 1) for _ in range(rnd.randint(lo, max(lo, top)))))
        elif op == sre_constants.GROUPREF:
            out.append(groups.get(av, ""))
    return "".join(out)


def translate(pattern):
    """JS pattern text into something Python's parser reads the same way, or None."""
    p = pattern.replace("[^]", "[\\s\\S]").replace("[]", "(?!)")
    p = re.sub(r"\(\?<([A-Za-z_$][\w$]*)>", r"(?P<\1>", p)
    p = p.replace("\\/", "/").replace("\\-", "-").replace("\\$", "\\$")
    p = re.sub(r"\\k<([\w$]+)>", r"(?P=\1)", p)
    return p


def made_up(pattern, flags, rnd):
    subjects = []
    try:
        tree = sre_parse.parse(translate(pattern), re.I if "i" in flags else 0)
    except Exception:
        tree = None
    matches = []
    if tree is not None:
        for _ in range(4):
            try:
                matches.append(gen(tree, rnd, {}))
            except Exception:
                break
    subjects.extend(matches[:3])
    if matches:
        m = matches[0]
        subjects.append("ab " + m + " yz")
        subjects.append("\u00e9\u20ac " + m + " \u00e9")
        subjects.append(["pad " + m, 2])
        swapped = m.swapcase()
        if swapped != m:
            subjects.append(swapped)
        for s in matches[1:3]:
            if s:
                subjects.append(s[:-1])
                i = rnd.randrange(len(s))
                subjects.append(s[:i] + rnd.choice("#\n\u00e9") + s[i + 1:])
    subjects.extend(["", " ", "0", "zzzz", "\n", "a\nb"])
    seen, out = set(), []
    for s in subjects:
        key = json.dumps(s)
        if key not in seen:
            seen.add(key)
            out.append(s)
    return out


# The data format testRegExp reads

def c_escape(text, term):
    out = []
    for ch in text:
        if ch == "\\":
            out.append("\\\\")
        elif ch == term:
            out.append("\\" + ch)
        elif ch == "\n":
            out.append("\\n")
        elif ch == "\t":
            out.append("\\t")
        elif ch == "\r":
            out.append("\\r")
        elif ord(ch) < 0x20 or ord(ch) > 0x7E:
            out.append("\\u%04x" % ord(ch))
        else:
            out.append(ch)
    return "".join(out)


def c_unescape(text):
    simple = {"0": "\0", "a": "\a", "b": "\b", "f": "\f", "n": "\n", "r": "\r", "t": "\t", "v": "\v", "\\": "\\", "?": "?"}
    out, i = [], 0
    while i < len(text):
        ch = text[i]
        if ch == "\\" and i + 1 < len(text):
            e = text[i + 1]
            if e == "u":
                out.append(chr(int(text[i + 2:i + 6], 16)))
                i += 6
                continue
            out.append(simple.get(e, e))
            i += 2
        else:
            out.append(ch)
            i += 1
    return "".join(out)


def scan_until(text, start, term):
    """Index of the unescaped term at or after start."""
    i = start
    while i < len(text):
        if text[i] == "\\":
            i += 2
        elif text[i] == term:
            return i
        else:
            i += 1
    return -1


def read_data(filename):
    """{(pattern, flags): [(subject, offset)]} from a data file, in order."""
    cases = {}
    current = None
    with open(filename, encoding="latin-1") as f:
        for line in f.read().split("\n"):
            if line.startswith("/"):
                end = scan_until(line, 1, "/")
                current = (c_unescape(line[1:end]), "".join(sorted(set(line[end + 1:].strip()))))
                cases.setdefault(current, [])
            elif line.startswith(' "') and current:
                end = scan_until(line, 2, '"')
                rest = line[end + 1:].lstrip(",").strip()
                offset = int(rest.split(",")[0])
                cases[current].append((c_unescape(line[2:end]), offset))
    return cases


def record(kind, pattern, flags, subjects):
    return {"k": kind, "p": pattern, "f": flags, "s": subjects}


def write_extra(jsc, cases):
    recs = [record("x", p, f, [[s, o] for s, o in subjects]) for (p, f), subjects in cases]
    lines = run_jsc(jsc, "\n".join(json.dumps(r, ensure_ascii=True) for r in recs)).split("\n")
    results = {}
    for line in lines:
        if line.startswith("P "):
            continue
        key, _, result = line.partition(" ")
        results[key] = result
    out = [
        "# Cases for the regexp set in testRegExp's data format, from handcases.py. The match",
        "# vectors are what macOS's jsc gives with its regexp JIT on.",
        "#",
    ]
    for i, ((p, f), subjects) in enumerate(cases):
        out.append("/%s/%s" % (c_escape(p, "/"), f))
        for j, (s, o) in enumerate(subjects):
            r = results.get("%d.%d" % (i, j), "-")
            if r in ("-", "E", "X") or ";" in r:
                out.append(' "%s", %d, -1, (-1, -1)' % (c_escape(s, '"'), o))
                continue
            vec = []
            for part in r.split("/"):
                vec.extend(part.split("-") if part != "u" else ["-1", "-1"])
            out.append(' "%s", %d, %s, (%s)' % (c_escape(s, '"'), o, vec[0], ", ".join(vec)))
    with open(path("extra.data"), "w") as f:
        f.write("\n".join(out) + "\n")


def main():
    jsc = JSC
    if "--jsc" in sys.argv:
        jsc = sys.argv[sys.argv.index("--jsc") + 1]
    sys.path.insert(0, HERE)
    import handcases as hand

    write_extra(jsc, [((p, f), [(s, o) for s, o in subs]) for p, f, subs in hand.CASES])

    recs, index = [], {}

    def add(kind, pattern, flags, subjects):
        key = (pattern, flags)
        if key in index:
            have = recs[index[key]]["s"]
            have.extend(s for s in subjects if s not in have)
            return
        index[key] = len(recs)
        recs.append(record(kind, pattern, flags, list(subjects)))

    for (p, f), subs in read_data(path("upstream.data")).items():
        add("u", p, f, [[s, o] for s, o in subs])
    for (p, f), subs in read_data(path("extra.data")).items():
        add("x", p, f, [[s, o] for s, o in subs])
    for p, f, subs in hand.LONG:
        add("l", p, f, subs)

    rnd = random.Random(20260930)
    for kind, name in (("s", "starshot-patterns.jsonl"), ("e", "engine-patterns.jsonl")):
        with open(path(name)) as f:
            for line in f:
                r = json.loads(line)
                add(kind, r["p"], r["f"], made_up(r["p"], r["f"], rnd))

    text = "\n".join(json.dumps(r, ensure_ascii=True) for r in recs) + "\n"
    reference = run_jsc(jsc, text)
    # A pattern the engine refuses is left out: a literal the extractor misread isn't a test.
    bad = {line.split()[0] for line in reference.split("\n") if line.endswith(" E") and "." not in line.split()[0]}
    bad -= {str(i) for i, r in enumerate(recs) if r["k"] in ("x", "l")}
    if bad:
        recs = [r for i, r in enumerate(recs) if str(i) not in bad]
        text = "\n".join(json.dumps(r, ensure_ascii=True) for r in recs) + "\n"
        reference = run_jsc(jsc, text)
    with open(path("regexps.jsonl"), "w") as f:
        f.write(text)
    with open(path("reference.txt"), "w") as f:
        f.write(reference + "\n")
    cases_total = sum(len(r["s"]) for r in recs)
    sets = {}
    for r in recs:
        sets[r["k"]] = sets.get(r["k"], 0) + 1
    print("%d patterns, %d cases, dropped %d, sets %s" % (len(recs), cases_total, len(bad), sets))


if __name__ == "__main__":
    main()
