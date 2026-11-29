#!/usr/bin/env python3
# Tests split-readme.py on a synthetic long README: every line lands in a page, a heading the table
# doesn't know goes to misc.md, links are rewritten, and a second run changes nothing.

import os
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
SPLIT = os.path.join(HERE, 'split-readme.py')
failures = 0


def expect(label, ok):
    global failures
    print(('ok   ' if ok else 'FAIL ') + label)
    failures += 0 if ok else 1


def run(root):
    p = subprocess.run([sys.executable, SPLIT, '--root', root], capture_output=True, text=True)
    return p.returncode, p.stdout + p.stderr


def snapshot(root):
    out = {}
    for base, _, names in os.walk(root):
        for n in names:
            path = os.path.join(base, n)
            with open(path, encoding='utf-8') as f:
                out[os.path.relpath(path, root)] = f.read()
    return out


LONG = '\n'.join(
    ['# engine', '', 'The intro line.', '', '## License', '', 'GPL.', '', '## Building', '',
     'See [the player](#the-player) and [a tool](tools/x.py) and [web](https://example.com).', '',
     '### A subsection', '', '    code line', '', '## The player', ''] +
    ['filler line %d' % i for i in range(300)] +
    ['', '## Brand new section', '', 'text of a section the table has never seen', ''])

with tempfile.TemporaryDirectory() as root:
    with open(os.path.join(root, 'README.md'), 'w') as f:
        f.write(LONG)
    code, out = run(root)
    expect('the split succeeds', code == 0)
    expect('an unknown heading warns', 'no page for "## Brand new section"' in out)
    docs = os.path.join(root, 'docs')
    pages = {n: open(os.path.join(docs, n)).read() for n in os.listdir(docs)}
    expect('the unknown section is in misc.md', 'text of a section the table' in pages['misc.md'])
    expect('the intro is in engine.md', pages['engine.md'].startswith('# engine\n'))
    expect('a subsection keeps its level', '\n### A subsection\n' in pages['building.md'])
    expect('an in-page anchor to another page gets the page',
           '(media.md#the-player)' in pages['building.md'])
    expect('a relative path gets ../', '(../tools/x.py)' in pages['building.md'])
    expect('an absolute URL is untouched', '(https://example.com)' in pages['building.md'])
    everything = '\n'.join(pages.values()).split('\n')
    expect('every non-blank line of the README is in a page',
           all(l in everything for l in LONG.split('\n') if l.strip()
               and 'See [the player]' not in l))
    short = open(os.path.join(root, 'README.md')).read()
    expect('the README is now the short one', short.startswith('# Biscotti\n') and
           len(short.split('\n')) < 300)

    before = snapshot(root)
    code, out = run(root)
    expect('a second run succeeds and says nothing to do', code == 0 and 'nothing to do' in out)
    expect('a second run changes no file', snapshot(root) == before)

media = open(os.path.join(HERE, 'media.md'), encoding='utf-8').read()
expect('Web Audio output describes AX voices', 'one or two AX voices' in media)
expect('Web Audio decoding and HRTF describe implemented features',
       '`decodeAudioData` goes through `AudioFile`' in media and "WebKit's Composite.wav" in media)
expect('Web Audio has no contradictory implementation bullets',
       'its output goes nowhere yet' not in media and "There's no HRTF database yet" not in media
       and 'rejects with an EncodingError' not in media)

sys.exit(1 if failures else 0)
