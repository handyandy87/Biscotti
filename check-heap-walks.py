#!/usr/bin/env python3
# Fails when app or engine code walks the whole malloc heap.
#
# mallinfo, malloc_stats and the like visit every chunk while holding wut's malloc lock, an
# uninterruptible spin lock, so the calling core has interrupts off for 60 to 110 ms at a 300 MiB
# heap and audio, touch reads and alarms on it wait. Read wiiu_malloc_in_use() and
# wiiu_malloc_arena() instead. wiiu_malloc_survey() is the one walk, and it does nothing unless
# MEMORY_STATS_WALK=1.
#
# A call counts when one of the names below is followed by an open parenthesis, in a .c, .cc,
# .cpp, .h, .hpp or .mm file, or on an added line of a .patch. Lines that start with a comment
# marker are skipped, and so is a // comment after code. Allowed: deps/compat/malloc.c, which
# defines the entry points, and the Mac tests: files under a test or tests directory or named
# *-test.*.
#
# Exits 2 when the root holds no source file at all, so a wrong root can't pass.
#
# usage: check-heap-walks.py [--root DIR]

import argparse
import os
import re
import subprocess
import sys

SOURCE_SUFFIXES = ('.c', '.cc', '.cpp', '.h', '.hpp', '.mm', '.patch')
WALKS = ('mallinfo', 'mallinfo2', 'malloc_stats', 'malloc_info', 'dlmallinfo', 'dlmalloc_stats',
         'dlmalloc_inspect_all', 'malloc_inspect_all', 'mspace_mallinfo', 'mspace_malloc_stats',
         'mspace_inspect_all', '_mallinfo_r', '_malloc_stats_r')
CALL = re.compile(r'(?<![A-Za-z0-9_])(' + '|'.join(WALKS) + r')\s*\(')
ALLOWED_FILES = {'webkit/deps/compat/malloc.c'}
SKIP_DIRS = {'.git', '.scratch'}


def tracked_files(root):
    try:
        out = subprocess.run(['git', '-C', root, 'ls-files', '-z'], check=True,
                             capture_output=True).stdout
        if out:
            return [f for f in out.decode().split('\0') if f]
    except (OSError, subprocess.CalledProcessError):
        pass
    found = []
    for base, dirs, files in os.walk(root):
        dirs[:] = [d for d in dirs if d not in SKIP_DIRS]
        for f in files:
            found.append(os.path.relpath(os.path.join(base, f), root))
    return found


def is_test(rel):
    parts = rel.split('/')
    return bool({'test', 'tests'} & set(parts[:-1])) or parts[-1].rsplit('.', 1)[0].endswith('-test')


def read_text(path):
    try:
        with open(path, encoding='utf-8', errors='replace') as f:
            return f.read()
    except OSError:
        return ''


def walks(root, files):
    found = []
    for rel in files:
        if not rel.endswith(SOURCE_SUFFIXES) or rel in ALLOWED_FILES or is_test(rel):
            continue
        patch = rel.endswith('.patch')
        for n, line in enumerate(read_text(os.path.join(root, rel)).split('\n'), 1):
            if patch:
                if not line.startswith('+'):
                    continue
                line = line[1:]
            if line.lstrip().startswith(('//', '*', '/*', '#')) and not line.lstrip().startswith('#define'):
                continue
            code = line.split('//')[0]
            m = CALL.search(code)
            if m:
                found.append((rel, n, m.group(1)))
    return found


def main():
    here = os.path.dirname(os.path.abspath(__file__))
    ap = argparse.ArgumentParser()
    ap.add_argument('--root', default=os.path.dirname(here))
    args = ap.parse_args()
    files = tracked_files(args.root)
    if not any(f.endswith(SOURCE_SUFFIXES) for f in files):
        print(f'no source files under {args.root}, so nothing was checked', file=sys.stderr)
        return 2
    found = walks(args.root, files)
    for rel, n, name in found:
        print(f'{rel}:{n}: {name}() walks the whole heap with interrupts off; read wiiu_malloc_in_use() or '
              f'wiiu_malloc_arena(), or use wiiu_malloc_survey() behind MEMORY_STATS_WALK=1')
    if found:
        print(f'{len(found)} whole-heap call(s)')
        return 1
    print('no whole-heap calls in app or engine sources')
    return 0


if __name__ == '__main__':
    sys.exit(main())
