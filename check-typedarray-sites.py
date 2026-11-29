#!/usr/bin/env python3
# Fails when engine code reads typed array storage through a raw accessor.
#
# With WEBKIT_TYPED_ARRAY_LE=1 a multi-byte typed array keeps its elements in the opposite of the
# CPU's byte order, so a native reader that takes typedSpan(), typedVector() or typedMutableSpan
# and treats the elements as numbers reads the wrong bytes, and no Mac test notices. A use of one
# of those names is allowed when its line also names a swapping helper (loadTypedArrayElement,
# storeTypedArrayElement, swapTypedArrayElement, typedArrayStorageSwapped, or any
# *TypedArrayStorage* helper from TypedArrayStorageWiiU.h), or when typedarray-sites-allow.txt
# lists it. Lines that start with a comment marker are skipped.
#
# What gets scanned: lines that webkitty.patch adds, and every .cpp, .h, .mm and .cc file under
# port/. Upstream code the patch doesn't touch isn't scanned; docs/typedarray-sites.md lists
# those sites.
#
# The allowlist has one entry per line, a path under Source/ and a fragment of the line, separated
# by a tab. A port file's path is its path under port/. # starts a comment line.
#
# Exits 2 when the patch holds no added lines, so a wrong path can't pass.
#
# usage: check-typedarray-sites.py [--patch FILE] [--port DIR] [--allow FILE]

import argparse
import os
import re
import sys

RAW = re.compile(r'typedSpan\(|typedVector\(|typedMutableSpan')
SWAPS = re.compile(r'TypedArrayStorage|TypedArrayElement|typedArrayStorageSwapped')
SOURCE_SUFFIXES = ('.cpp', '.cc', '.h', '.mm')


def read_lines(path):
    try:
        with open(path, encoding='utf-8', errors='replace') as f:
            return f.read().split('\n')
    except OSError:
        return None


def load_allow(path):
    lines = read_lines(path)
    if lines is None:
        print(f'{path}: can\'t read the allowlist', file=sys.stderr)
        sys.exit(2)
    entries = []
    for n, line in enumerate(lines, 1):
        if not line.strip() or line.lstrip().startswith('#'):
            continue
        if '\t' not in line:
            print(f'{path}:{n}: an entry is a path, a tab and a fragment', file=sys.stderr)
            sys.exit(2)
        rel, fragment = line.split('\t', 1)
        entries.append((rel.strip(), fragment.strip()))
    return entries


def patch_lines(path):
    lines = read_lines(path)
    if lines is None:
        print(f'{path}: can\'t read the patch', file=sys.stderr)
        sys.exit(2)
    current = None
    added = 0
    for n, line in enumerate(lines, 1):
        if line.startswith('+++ '):
            current = line[4:].strip()
            current = current[2:] if current.startswith('b/') else current
        elif line.startswith('+') and current:
            added += 1
            yield current, n, line[1:]
    if not added:
        print(f'{path}: no added lines, so nothing was checked', file=sys.stderr)
        sys.exit(2)


def port_lines(port):
    for base, dirs, files in os.walk(port):
        dirs.sort()
        for f in sorted(files):
            if not f.endswith(SOURCE_SUFFIXES):
                continue
            full = os.path.join(base, f)
            rel = os.path.relpath(full, port)
            for n, line in enumerate(read_lines(full) or [], 1):
                yield rel, n, line


def raw_uses(source, allow):
    found = []
    for rel, n, line in source:
        if not RAW.search(line) or line.lstrip().startswith(('//', '*', '/*')):
            continue
        if SWAPS.search(line.split('//')[0]):
            continue
        if any(rel == a and frag in line for a, frag in allow):
            continue
        found.append((rel, n, line.strip()))
    return found


def main():
    here = os.path.dirname(os.path.abspath(__file__))
    ap = argparse.ArgumentParser()
    ap.add_argument('--patch', default=os.path.join(here, 'webkitty.patch'))
    ap.add_argument('--port', default=os.path.join(here, 'port'))
    ap.add_argument('--allow', default=os.path.join(here, 'typedarray-sites-allow.txt'))
    args = ap.parse_args()
    allow = load_allow(args.allow)
    found = raw_uses(patch_lines(args.patch), allow)
    if os.path.isdir(args.port):
        found += raw_uses(port_lines(args.port), allow)
    for rel, n, text in found:
        print(f'{rel}:{n}: raw typed array access: {text[:120]}')
    if found:
        print(f'{len(found)} raw typed array access(es); read the elements through loadTypedArrayElement, '
              f'storeTypedArrayElement or a TypedArrayStorageWiiU.h helper, or list a byte-only use in '
              f'typedarray-sites-allow.txt')
        return 1
    print('no raw typed array accesses outside the allowlist')
    return 0


if __name__ == '__main__':
    sys.exit(main())
