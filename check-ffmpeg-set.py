#!/usr/bin/env python3
"""Checks that the FFmpeg codecs linked into an app are exactly the ones its set names.

  check-ffmpeg-set.py file.elf set-name [ffmpeg-sets.txt]

ffmpeg-sets.txt has one line per set: the set's name, then the names after decoder:, demuxer:
and parser: (a name is what sits between ff_ and _decoder in ff_aac_decoder). Blank lines and
lines starting with # are skipped.

  today decoder: aac mp3float ac3 demuxer: mov aac mp3 parser: aac mpegaudio

Runs powerpc-eabi-nm (or $NM) on the ELF and collects every defined ff_*_decoder, ff_*_demuxer
and ff_*_parser data symbol, which leaves out functions like ff_find_decoder. Any name the set
doesn't list or the ELF doesn't have fails the check and deletes the ELF, so elf2rpl never turns
it into an RPX. A kind the ELF has none of passes, since an app that never links avformat keeps
no demuxers or parsers.
"""
import os
import re
import subprocess
import sys

KINDS = ("decoder", "demuxer", "parser")
SYMBOL = re.compile(r"^ff_(.+)_(decoder|demuxer|parser)$")
here = os.path.dirname(os.path.abspath(__file__))


def parse_sets(text):
    """Returns {set: {kind: set(names)}} from ffmpeg-sets.txt."""
    sets = {}
    for line in text.splitlines():
        line = line.split("#", 1)[0].split()
        if not line:
            continue
        kind = None
        entry = {k: set() for k in KINDS}
        for word in line[1:]:
            if word.endswith(":") and word[:-1] in KINDS:
                kind = word[:-1]
            elif kind:
                entry[kind].add(word)
            else:
                raise ValueError("%s: name %r before any decoder:, demuxer: or parser:" % (line[0], word))
        sets[line[0]] = entry
    return sets


def linked(nm_output):
    """Returns {kind: set(names)} for the defined ff_*_<kind> symbols in `nm` output."""
    found = {k: set() for k in KINDS}
    for line in nm_output.splitlines():
        parts = line.split()
        if len(parts) < 3 or parts[-2] in ("U", "u", "w", "v", "T", "t"):
            continue
        m = SYMBOL.match(parts[-1])
        if m:
            found[m.group(2)].add(m.group(1))
    return found


def differences(found, wanted):
    """Returns [(kind, name, 'extra' or 'missing')], sorted."""
    out = []
    for kind in KINDS:
        out += [(kind, n, "extra") for n in found[kind] - wanted[kind]]
        if found[kind]:
            out += [(kind, n, "missing") for n in wanted[kind] - found[kind]]
    return sorted(out)


def main(argv):
    if len(argv) not in (3, 4):
        print(__doc__)
        return 2
    elf, name = argv[1], argv[2]
    sets_path = argv[3] if len(argv) == 4 else os.path.join(here, "deps", "ffmpeg-sets.txt")
    try:
        with open(sets_path) as f:
            sets = parse_sets(f.read())
    except (OSError, ValueError) as e:
        print("check-ffmpeg-set: %s" % e)
        return 1
    if name not in sets:
        print("check-ffmpeg-set: no set named %s in %s" % (name, sets_path))
        return 1
    nm = os.environ.get("NM") or "powerpc-eabi-nm"
    out = subprocess.run([nm, elf], capture_output=True, text=True)
    if out.returncode != 0:
        print("check-ffmpeg-set: nm failed: " + out.stderr.strip())
        return 1
    diff = differences(linked(out.stdout), sets[name])
    if diff:
        for kind, n, what in diff:
            print("check-ffmpeg-set: %s %s is %s against set %s" % (kind, n, what, name))
        os.remove(elf)
        return 1
    print("ffmpeg set: %s matches %s" % (elf, name))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
