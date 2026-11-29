#!/usr/bin/env python3
"""Fails when FFmpeg is configured with a GPL, version 3 or nonfree flag, or with an external library.

  check-ffmpeg-license.py [--config-h config.h]... [--configure-line text-file]...

With no arguments it checks what this repo would configure: the ./configure call in
deps/build.sh, plus the flags deps/ffmpeg-sets.sh prints from deps/ffmpeg-sets.txt. Each
--config-h is a built FFmpeg's config.h, and each --configure-line a file holding a recorded
configure line (FFmpeg's own ffbuild/config.mak or the output of ffmpeg -buildconf).

Forbidden: --enable-gpl, --enable-version3, --enable-nonfree and any --enable-lib*, and in a
config.h a CONFIG_GPL, CONFIG_VERSION3, CONFIG_NONFREE or CONFIG_LIB* that is 1. Each of those
changes the license FFmpeg is conveyed under, or pulls in another library.
"""
import os
import re
import subprocess
import sys

here = os.path.dirname(os.path.abspath(__file__))
FLAG = re.compile(r"--enable-(gpl|version3|nonfree|lib[A-Za-z0-9_-]*)(?![A-Za-z0-9_-])")
DEFINE = re.compile(r"^\s*#define\s+CONFIG_(GPL|VERSION3|NONFREE|LIB[A-Z0-9_]*)\s+1\b", re.M)
CONFIG_ONE = re.compile(r"^\s*CONFIG_(GPL|VERSION3|NONFREE|LIB[A-Z0-9_]*)\s*[:=]+\s*yes\b", re.M)


def configure_call(script):
    """The ./configure invocation in build_ffmpeg() of build.sh, continuation lines joined."""
    text = script.replace("\\\n", " ")
    body = text.find("build_ffmpeg()")
    start = text.find("./configure", body) if body >= 0 else -1
    if start < 0:
        return None
    end = text.find("\n", start)
    return text[start:end if end >= 0 else len(text)]


def flags_in(text, where):
    return ["%s: --enable-%s" % (where, m.group(1)) for m in FLAG.finditer(text)]


def defines_in(text, where):
    found = ["%s: CONFIG_%s is 1" % (where, m.group(1)) for m in DEFINE.finditer(text)]
    return found + ["%s: CONFIG_%s is yes" % (where, m.group(1)) for m in CONFIG_ONE.finditer(text)]


def read(path):
    with open(path, encoding="utf-8", errors="replace") as f:
        return f.read()


def check(config_h, lines, build_sh, sets_flags):
    problems = []
    if build_sh is not None:
        call = configure_call(read(build_sh))
        if call is None:
            problems.append("%s: no ./configure call in build_ffmpeg" % build_sh)
        else:
            problems += flags_in(call, build_sh)
    if sets_flags is not None:
        problems += flags_in(sets_flags, "ffmpeg-sets.sh configure")
    for path in config_h:
        text = read(path)
        problems += defines_in(text, path)
        problems += flags_in(text, path)
    for path in lines:
        problems += flags_in(read(path), path)
    return problems


def main(argv):
    config_h, lines = [], []
    args = list(argv)
    while args:
        a = args.pop(0)
        if a in ("--config-h", "--configure-line") and args:
            (config_h if a == "--config-h" else lines).append(args.pop(0))
        else:
            print(__doc__, file=sys.stderr)
            return 2
    build_sh = None
    sets_flags = None
    if not config_h and not lines:
        build_sh = os.path.join(here, "deps", "build.sh")
        sets_flags = subprocess.run(["sh", os.path.join(here, "deps", "ffmpeg-sets.sh"), "configure"],
                                    check=True, capture_output=True, text=True).stdout
    problems = check(config_h, lines, build_sh, sets_flags)
    for p in problems:
        print("check-ffmpeg-license: " + p, file=sys.stderr)
    if problems:
        print("check-ffmpeg-license: FFmpeg would not be LGPL-only, or would link another library", file=sys.stderr)
        return 1
    print("check-ffmpeg-license: no GPL, version3, nonfree or lib* flag")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
