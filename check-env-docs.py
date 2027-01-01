#!/usr/bin/env python3
# Fails when the code reads an env.txt switch that no README or docs page mentions.
#
# A switch counts as read when its name is a string literal in one of these forms, in a .c, .cpp,
# .h, .mm or .patch file (only added lines of a patch):
#   getenv("NAME")  environmentNumber("NAME")  switchOn("NAME")  flag("NAME", ...)  key == "NAME"
#   on("NAME")  number("NAME", ...)  env("NAME")  read(getenv, "NAME", "NAME")
#   { "NAME", &switches.field, ...
# Names need an underscore and capitals only. It can't see a name built at run time, a name passed
# through a variable, or a name that an env.txt parser compares some other way. Lines that start
# with a comment marker are skipped, a comment after code on the same line is not. The per-thread
# THREAD_CORE_<row> and THREAD_PRIORITY_<row> pairs are built from a row name, so they aren't seen.
# A name counts as documented when it appears as a whole word in any README.md or any .md file in
# a docs folder in the tree.
# env-docs-allowlist.txt holds the names that are deliberately undocumented, one per line as
# "NAME  why".
#
# The names env.txt may set, for the unknown-name warning in libwiiucompat's env reader, live in
# deps/compat/envnames.h: every switch read, plus every `NAME=` a README shows, with the defaults
# in env-defaults.txt ("NAME value", the value a switch has when unset). A switch read in a form the
# check can't see gets its name into the header from either of those. The check fails when the
# header is out of date; --write-names rewrites it.
#
# In the library tree export-lib makes, PINS sits beside this script, so the root is this folder
# and not its parent. A root with PINS in it gets the library's rules: the header there comes from
# every app in the repo it was made in, so the check only asks that it names every switch the
# library reads.
#
# usage: check-env-docs.py [--root DIR] [--allowlist FILE] [--list] [--write-names]

import argparse
import os
import re
import subprocess
import sys

SOURCE_SUFFIXES = ('.c', '.cpp', '.h', '.mm', '.patch')
NAME = r'"([A-Z][A-Z0-9]*_[A-Z0-9_]+)"'
READ = re.compile(r'\b(?:getenv|environmentNumber|switchOn|flag|on|number|env)\(\s*' + NAME +
                  r'|\bkey == ' + NAME + r'|\{\s*' + NAME + r',\s*&switches\.')
# A call that takes getenv itself. Every name after it on the line is a switch.
TAKES_GETENV = re.compile(r'\(\s*getenv\s*,(.*)')
SKIP_DIRS = {'.git', '.scratch'}
# What fetch.sh and the build make at a library tree's root, when there's no git to ask.
GENERATED_DIRS = {'src', 'build'}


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
        dirs[:] = [d for d in dirs if d not in SKIP_DIRS and not (base == root and d in GENERATED_DIRS)]
        for f in files:
            found.append(os.path.relpath(os.path.join(base, f), root))
    return found


def read_text(path):
    try:
        with open(path, encoding='utf-8', errors='replace') as f:
            return f.read()
    except OSError:
        return ''


def switches_read(root, files):
    names = {}
    for rel in files:
        if not rel.endswith(SOURCE_SUFFIXES):
            continue
        patch = rel.endswith('.patch')
        for n, line in enumerate(read_text(os.path.join(root, rel)).split('\n'), 1):
            if patch:
                if not line.startswith('+'):
                    continue
                line = line[1:]
            if '"' not in line or line.lstrip().startswith(('//', '*', '/*')):
                continue
            found = [name for m in READ.finditer(line) for name in m.groups() if name]
            for m in TAKES_GETENV.finditer(line):
                found += re.findall(NAME, m.group(1))
            for name in found:
                names.setdefault(name, f'{rel}:{n}')
    return names


def is_doc_page(rel):
    return rel.endswith('.md') and 'docs' in rel.split('/')[:-1]


def documented_text(root, files):
    return '\n'.join(read_text(os.path.join(root, rel)) for rel in files
                     if os.path.basename(rel) == 'README.md' or is_doc_page(rel))


def read_allowlist(path):
    allowed = set()
    for line in read_text(path).split('\n'):
        line = line.strip()
        if line and not line.startswith('#'):
            allowed.add(line.split()[0])
    return allowed


def read_defaults(path):
    defaults = {}
    for line in read_text(path).split('\n'):
        line = line.strip()
        if line and not line.startswith('#'):
            name, _, value = line.partition(' ')
            defaults[name] = value.strip()
    return defaults


def names_header(names, docs, defaults):
    known = set(names) | set(re.findall(r'`([A-Z][A-Z0-9]*_[A-Z0-9_]+)=', docs)) | set(defaults)
    out = ['// Generated by webkit/check-env-docs.py --write-names. Do not edit.',
           '// Every env.txt switch the code reads or a README shows, sorted, with the value it has when unset.',
           'static const struct EnvName { const char* name; const char* value; } envNames[] = {']
    for name in sorted(known):
        value = defaults.get(name)
        out.append('    { "%s", %s },' % (name, '"%s"' % value if value is not None else 'NULL'))
    out.append('};')
    return '\n'.join(out) + '\n'


def main():
    here = os.path.dirname(os.path.abspath(__file__))
    ap = argparse.ArgumentParser()
    ap.add_argument('--root', default=here if os.path.isfile(os.path.join(here, 'PINS')) else os.path.dirname(here))
    ap.add_argument('--allowlist', default=os.path.join(here, 'env-docs-allowlist.txt'))
    ap.add_argument('--list', action='store_true', help='print every switch found')
    ap.add_argument('--write-names', action='store_true', help='rewrite deps/compat/envnames.h')
    ap.add_argument('--app', action='store_true', help='check app documentation without an engine names header')
    ap.add_argument('--header', default=os.path.join(here, 'deps', 'compat', 'envnames.h'))
    ap.add_argument('--defaults', default=os.path.join(here, 'env-defaults.txt'))
    args = ap.parse_args()
    library = os.path.isfile(os.path.join(args.root, 'PINS'))

    files = tracked_files(args.root)
    names = switches_read(args.root, files)
    if args.list:
        for name in sorted(names):
            print(name, names[name])
        return 0
    docs = documented_text(args.root, files)
    defaults = read_defaults(args.defaults)
    header = names_header(names, docs, defaults)
    if args.write_names:
        with open(args.header, 'w') as f:
            f.write(header)
        print(f'{args.header} written')
        return 0
    allowed = read_allowlist(args.allowlist)
    missing = [n for n in sorted(names)
               if n not in allowed and not re.search(r'(?<![A-Z0-9_])' + n + r'(?![A-Z0-9_])', docs)]
    for n in missing:
        print(f'{n}: read at {names[n]}, in no README or docs page and not in the allowlist')
    if missing:
        print(f'{len(missing)} undocumented switch(es)')
        return 1
    if library:
        listed = set(re.findall(r'\{ "([A-Z][A-Z0-9_]+)",', read_text(args.header)))
        unlisted = sorted(set(names) - listed)
        for n in unlisted:
            print(f'{n}: read at {names[n]}, not in {args.header}')
        if unlisted:
            return 1
    elif not args.app and read_text(args.header) != header:
        print(f'{args.header} is out of date, run check-env-docs.py --write-names')
        return 1
    print(f'{len(names)} switches read, all documented or allowed')
    return 0


if __name__ == '__main__':
    sys.exit(main())
