#!/usr/bin/env python3
"""Compares a results.txt from posixprobe with an expected file, row and status only.

    compare.py <results.txt> <expected/host.txt>

An expected line is "<row> <pass|fail|skip>" and can end in a "# note". An empty expected file
means the host hasn't been run. Exits 1 if a row differs, is missing or is new."""
import re
import sys


def read(path, results):
    rows = {}
    for line in open(path):
        line = line.split("#", 1)[0].strip() if not results else line.strip()
        if not line:
            continue
        if results:
            m = re.match(r"posixprobe: (\S+) (pass|fail|skip)\b", line)
            if not m:
                continue
            rows[m.group(1)] = m.group(2)
        else:
            parts = line.split()
            rows[parts[0]] = parts[1]
    return rows


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    got = read(sys.argv[1], True)
    want = read(sys.argv[2], False)
    if not want:
        print("expected file is empty: nothing to compare")
        return 0
    bad = 0
    for name in sorted(set(got) | set(want)):
        if name in ("summary", "done"):
            continue
        if name not in want:
            print(f"new row {name} {got[name]}")
        elif name not in got:
            print(f"missing row {name} (expected {want[name]})")
        elif got[name] != want[name]:
            print(f"{name}: got {got[name]}, expected {want[name]}")
        else:
            continue
        bad += 1
    print(f"{len(got)} rows, {bad} differ")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
