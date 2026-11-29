#!/usr/bin/env python3
"""Writes the generated scripts and reference.txt, and checks the cases on macOS's jsc.

    gen-cases.py [--check] [--only GROUP] [--jsc PATH]

Writes the g-*.js scripts from gen_scripts.py (fixed seed), runs every script through jsc with
--useJIT=false and writes what it records to reference.txt, and the same records with the values
in full to expected.txt, which a jsctest built with JSCASES_EXPECTED_TEXT carries for the case mode. Then runs them again with the JIT on
(jsc's defaults) and with the JIT at low thresholds, and fails on any script whose record differs
between the three, or that threw, or whose value changed in the hot loop. --check writes nothing
and compares the interpreter's run with the reference.txt and expected.txt that are there instead. --only runs the
checks on one folder of scripts and writes nothing.

It also fails when the interpreter's run goes past the time budget: 300 ms for a script and 25 s
for all of them, which at the console's 14x for jsc is about 4 s and 6 minutes.
"""

import argparse
import os
import re
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
SCRIPTS = os.path.join(HERE, "scripts")
JSC = "/System/Library/Frameworks/JavaScriptCore.framework/Versions/A/Helpers/jsc"
MODES = {
    "interp": ["--useJIT=false"],
    "jit": [],
    "jit-low": ["--thresholdForJITAfterWarmUp=10", "--thresholdForJITSoon=10"],
}
SCRIPT_BUDGET_MS = 300
TOTAL_BUDGET_MS = 25000
BANNED = [
    (re.compile(r"\bDate\.now\b"), "Date.now"),
    (re.compile(r"\bMath\.random\b"), "Math.random"),
    (re.compile(r"\bnew Date\(\s*\)"), "new Date()"),
    (re.compile(r"\bprint\s*\("), "print()"),
    (re.compile(r"\)jsctest_jscases\""), "the RPX's raw string delimiter"),
]

sys.path.insert(0, HERE)
import gen_scripts  # noqa: E402


def script_names():
    names = []
    for group in sorted(os.listdir(SCRIPTS)):
        folder = os.path.join(SCRIPTS, group)
        if not os.path.isdir(folder):
            continue
        for name in sorted(os.listdir(folder)):
            if name.endswith(".js"):
                names.append(group + "/" + name)
    return names


def run(jsc, mode, names):
    out = subprocess.run([jsc] + MODES[mode] + [os.path.join(HERE, "runner.js"), os.path.join(HERE, "mac-driver.js"), "--", SCRIPTS] + names,
                         capture_output=True, text=True, timeout=600)
    if out.returncode:
        sys.exit(f"jsc {mode} exited {out.returncode}: {out.stderr.strip()[:400]}")
    records, times, full = {}, {}, {}
    for line in out.stdout.splitlines():
        if line.startswith("# ms "):
            ms, name = line[5:].split(" ", 1)
            times[name] = float(ms)
        elif line.startswith("# full "):
            full[line[7:].split(" ", 1)[0]] = line[7:]
        elif line:
            name = line.split(" ", 1)[0]
            records[name] = line
    return records, times, full


def lint(names):
    problems = []
    for name in names:
        with open(os.path.join(SCRIPTS, name), encoding="utf-8") as f:
            text = f.read()
        for pattern, what in BANNED:
            if pattern.search(text):
                problems.append(f"{name}: uses {what}")
        if any(ord(c) > 126 or (ord(c) < 32 and c not in "\n") for c in text):
            problems.append(f"{name}: has a character outside printable ASCII, use an escape")
        if not re.search(r"^(async )?function\s*\*?\s*test\s*\(", text, re.M):
            problems.append(f"{name}: no top-level function test()")
    return problems


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--check", action="store_true")
    parser.add_argument("--only")
    parser.add_argument("--jsc", default=JSC)
    args = parser.parse_args()

    if not args.check and not args.only:
        gen_scripts.write_all(SCRIPTS)
    names = script_names()
    if args.only:
        names = [n for n in names if n.startswith(args.only.rstrip("/") + "/")]
    problems = lint(names)

    results = {mode: run(args.jsc, mode, names) for mode in MODES}
    interp, times, full = results["interp"]
    for name in names:
        record = interp.get(name)
        if record is None:
            problems.append(f"{name}: no record")
            continue
        value = record[len(name) + 1:]
        if value.startswith("threw") or value.startswith("no test()") or " !hot " in value:
            problems.append(f"{name}: {value[:120]}")
        for mode in ("jit", "jit-low"):
            other = results[mode][0].get(name)
            if other != record:
                problems.append(f"{name}: {mode} differs from interp: {str(other)[:120]}")
        if times.get(name, 0) > SCRIPT_BUDGET_MS:
            problems.append(f"{name}: {times[name]:.0f} ms with the JIT off, budget {SCRIPT_BUDGET_MS}")
    total = sum(times.values())
    if total > TOTAL_BUDGET_MS:
        problems.append(f"all scripts: {total:.0f} ms with the JIT off, budget {TOTAL_BUDGET_MS}")

    reference = "".join(interp[name] + "\n" for name in names if name in interp)
    expected = "".join(full[name] + "\n" for name in names if name in full)
    outputs = [("reference.txt", reference), ("expected.txt", expected)]
    if args.only:
        pass
    elif args.check:
        for file, text in outputs:
            with open(os.path.join(HERE, file), encoding="utf-8") as f:
                if f.read() != text:
                    problems.append(file + " differs from this run")
    elif not problems:
        for file, text in outputs:
            with open(os.path.join(HERE, file), "w", encoding="utf-8") as f:
                f.write(text)

    groups = {}
    for name in names:
        groups[name.split("/")[0]] = groups.get(name.split("/")[0], 0) + 1
    slowest = sorted(times.items(), key=lambda kv: -kv[1])[:5]
    print(f"{len(names)} scripts ({', '.join(f'{g} {n}' for g, n in groups.items())}), "
          f"{total / 1000:.1f} s with the JIT off, about {total * 14 / 60000:.1f} min on the console")
    print("slowest: " + ", ".join(f"{n} {ms:.0f} ms" for n, ms in slowest))
    for p in problems:
        print(p)
    sys.exit(1 if problems else 0)


if __name__ == "__main__":
    main()
