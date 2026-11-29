#!/usr/bin/env python3
"""Writes clockzones.c: every IANA zone that has daylight saving now, with its rule, from the
POSIX TZ string at the end of each TZif file in a zoneinfo folder.

    clockzones.py [ZONEINFO] > clockzones.c

ZONEINFO defaults to /usr/share/zoneinfo. Zones with no daylight saving are left out, since act's
offset already holds for them all year.
"""

import os
import re
import sys

NAME = r"(?:[A-Za-z]{3,}|<[^>]+>)"
OFFSET = r"[+-]?\d{1,2}(?::\d{2}){0,2}"
RULE = r"M(\d{1,2})\.(\d)\.(\d)(?:/(" + OFFSET + r"))?"
POSIX = re.compile(
    "^" + NAME + "(" + OFFSET + ")" + NAME + "(" + OFFSET + ")?," + RULE + "," + RULE + "$")


def seconds(text, default):
    if text is None:
        return default
    sign = -1 if text.startswith("-") else 1
    parts = [int(part) for part in text.lstrip("+-").split(":")]
    parts += [0] * (3 - len(parts))
    return sign * (parts[0] * 3600 + parts[1] * 60 + parts[2])


def footer(path):
    with open(path, "rb") as file:
        data = file.read()
    if data[:4] != b"TZif" or data[4:5] < b"2":
        return None
    return data.rstrip(b"\n").rsplit(b"\n", 1)[-1].decode("ascii")


def parse(text):
    match = POSIX.match(text)
    if not match:
        return None
    standard = -seconds(match.group(1), 0)
    # No daylight offset written means an hour ahead of standard.
    daylight = -seconds(match.group(2), -standard - 3600)
    start = tuple(int(match.group(i)) for i in (3, 4, 5)) + (seconds(match.group(6), 7200),)
    end = tuple(int(match.group(i)) for i in (7, 8, 9)) + (seconds(match.group(10), 7200),)
    if standard % 60 or daylight % 60:
        return None
    return (standard // 60, daylight // 60, start, end)


def main():
    root = sys.argv[1] if len(sys.argv) > 1 else "/usr/share/zoneinfo"
    version = ""
    if os.path.exists(os.path.join(root, "+VERSION")):
        with open(os.path.join(root, "+VERSION")) as file:
            version = file.read().strip()
    zones = {}
    for folder, dirs, files in os.walk(root):
        dirs[:] = [name for name in dirs if name not in ("posix", "right")]
        for name in files:
            path = os.path.join(folder, name)
            try:
                text = footer(path)
            except OSError:
                continue
            if not text or "," not in text:
                continue
            rule = parse(text)
            if not rule:
                sys.exit("clockzones.py: can't read %s's rule %s" % (path, text))
            zones[os.path.relpath(path, root)] = (text, rule)

    rules = sorted({rule for _, rule in zones.values()})
    out = sys.stdout
    out.write("// Written by clockzones.py from tzdata %s. Don't edit; run it again.\n\n" % version)
    out.write('#include "wiiucompat.h"\n\n')
    out.write("static const struct wiiu_clock_rule rules[] = {\n")
    for standard, daylight, start, end in rules:
        out.write("    { %d, %d, { %d, %d, %d, %d }, { %d, %d, %d, %d } },\n"
                  % ((standard, daylight) + start + end))
    out.write("};\n\n")
    out.write("const struct wiiu_clock_zone wiiu_clock_zones[] = {\n")
    for name in sorted(zones):
        out.write('    { "%s", &rules[%d] },\n' % (name, rules.index(zones[name][1])))
    out.write("};\n\n")
    out.write("const unsigned wiiu_clock_zone_count = sizeof(wiiu_clock_zones) / sizeof(wiiu_clock_zones[0]);\n")


if __name__ == "__main__":
    main()
