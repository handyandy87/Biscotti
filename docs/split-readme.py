#!/usr/bin/env python3
# Splits a long webkit/README.md into topic pages under webkit/docs/ and puts the short README in
# its place.
#
# Every `## ` section moves verbatim into the page the PAGES table gives it, in the order it had.
# A heading the table doesn't know goes into misc.md and gets a warning, so a section added to
# the long README is never lost. The text before the first heading goes into engine.md. Relative
# links get a `../` and anchors get the page that now holds their heading, so they still resolve.
# A README of SHORT_LINES lines or fewer counts as already split and the script changes nothing,
# so running it twice is the same as running it once.
#
# usage: split-readme.py [--root WEBKIT_DIR]

import argparse
import os
import re
import sys

SHORT_LINES = 300

# page file, page title, the `## ` headings it holds, in the README's own order.
PAGES = [
    ('engine.md', 'engine', []),
    ('license.md', 'License and notices', ['License']),
    ('building.md', 'Building and ICU data', ['Building', 'ICU data']),
    ('runtime.md', 'The runtime', ['Threads', 'Launch lines', 'Console facts', 'Memory']),
    ('media.md', 'Media', ['The player', 'Web Audio', 'Media elements and Web Audio',
                           "The page's player"]),
    ('display.md', 'Screen, compositor and input', [
        'The screen', 'The compositor', 'The screensaver', 'Wii Remotes and the Pro Controller',
        'Native assets']),
    ('tests-graphics.md', 'Test apps: graphics', ['screentest', 'texmaptest', 'painttest',
                                                  'gx2test']),
    ('tests-media.md', 'Test apps: media and audio', ['playertest', 'vodtest', 'audioprobe']),
    ('tests-core.md', 'Test apps: core services', [
        'atomictest', 'entropytest', 'entropytest-v2', 'clocktest', 'clockdst', 'clockmalloc',
        'sockettest', 'fstest', 'miifiles']),
    ('tests-jsctest.md', 'Test apps: jsctest', ['jsctest']),
    ('tests-webtest.md', 'Test apps: webtest', ['webtest']),
    ('tests-browser.md', 'Test apps: browsertest, tlstest and redditprobe',
     ['browsertest', 'tlstest', 'redditprobe']),
    ('tests-input.md', 'Test apps: controllers', ['kpadtest', 'wiimotetest']),
    ('web.md', 'The web platform', ['window.wiiu', "Safari's web features",
                                    'Variable fonts, color-scheme and OffscreenCanvas']),
    ('network.md', 'The network stack', ['Connections', 'HTTP/2', 'TLS edges']),
    ('status.md', 'Status', ['Where it stands']),
    ('misc.md', 'Other sections', []),
]
PAGE_OF = {h: f for f, _, hs in PAGES for h in hs}
TITLE_OF = {f: t for f, t, _ in PAGES}

SHORT_README = r'''# Biscotti

The web engine and platform layer for Wii U apps. It's WebKit by way of webkitty, the MorphOS WebKit
behind Wayfarer, ported to 32-bit big-endian PowerPC and Cafe OS: WTF, JavaScriptCore with the asm LLInt and the baseline and DFG JITs,
WebCore painting with Cairo on the CPU, and WebKitLegacy with a Wii U embedding in
`port/Source/WebKitLegacy/wiiu`. Apps build on its namespace, `Biscotti`, in `Biscotti.h` and
`BiscottiBrowsing.h`.

Around the engine are the layers an app needs to run on the console.

| Folder | What it is |
|---|---|
| `port/` | The Wii U port of WebKit, laid over webkitty: the `Biscotti` embedding, the `window.wiiu` bridge and the platform code for WTF, JavaScriptCore, WebCore and WebKitLegacy. |
| `present/` | The TV and the GamePad through GX2, the page compositor, controller input and the system keyboard. |
| `media/` | H.264 and AAC playback through the console's decoder, for a page's video and audio and for apps that play streams themselves. |
| `deps/` | The cross build of the libraries, and `deps/compat`, which fills in what wut leaves out. |
| `espresso/` | The assembler wrapper and the checks every app's link runs. |

## What it does

- Loads and draws web pages on the TV, with the GamePad as the touch screen, the keyboard and a
  second screen.
- Runs JavaScript, HTTP/2 and TLS with the Mozilla roots.
- Plays video and audio from a page or from native code.
- Keeps cookies, web storage and a disk cache on the SD card.
- Gives a page a versioned `window.wiiu` object for asking what the app offers and driving the
  app's player.

## Apps built on it

- Biscotti Web (`../biscottiweb`), a web browser for the GamePad and TV.
- Twitch (`../wiiu/TwitchU`), Twitch's own TV app with the console's decoder.
- Test apps in this folder, each a Wii U app that exercises one part: `webtest`, `browsertest`,
  `jsctest`, `playertest`, `vodtest`, `screentest`, `texmaptest`, `painttest`, `gx2test`,
  `atomictest`, `entropytest`, `clocktest`, `sockettest`, `fstest`, `miifiles`, `tlstest` and more.

## Building

devkitPPC, wut and devkitPro's ppc-zlib, plus cmake, ninja, meson, pkg-config, perl, python3 and
ruby on the Mac, and ccache if you have it.

    make fetch      # webkitty, ICU and the libraries into src/, port applied
    make deps       # the libraries, cross-built into build/deps-wiiu
    make jsctest    # ICU and JavaScriptCore for the console, then build/jsctest/jsctest.wuhb
    make webtest    # WebCore and WebKitLegacy too, then build/webtest/webtest.wuhb

Nothing from webkitty, ICU or the libraries WebCore needs is committed. `fetch.sh` gets them at
pinned versions and checksums. [docs/building.md](docs/building.md) has every make target, the
build checks and the ICU data.

## Installing and running

Each app builds to a `.wuhb`. Copy it to `sd:/wiiu/apps/` and start it from the Aroma menu, or
send it with wiiload. An app reads its settings from `sd:/wiiu/<app>/env.txt`, one `name=value`
to a line. [docs/sdk/developing.md](docs/sdk/developing.md) covers the SD layout, the logs and
running on the console, and [docs/sdk/env-switches.md](docs/sdk/env-switches.md) lists every
switch.

## Documentation

[docs/README.md](docs/README.md) is the index. It lists the pages by topic: building, the runtime,
the media player, the screen, the web platform, the network stack, each test app and where the work
stands. [docs/sdk/overview.md](docs/sdk/overview.md) starts the reference for building an app on
Biscotti.

## License

GPL-3.0 (`LICENSE`). The player links moonlight-wiiu's H.264 decoder, which is GPL-3.0, so an app
built on Biscotti is GPL-3.0 too. `NOTICE` says which files keep their own headers, and
[docs/sdk/licensing.md](docs/sdk/licensing.md) lists each component's license.
'''


def slug(heading):
    s = heading.strip().lower()
    s = re.sub(r'[^\w\- ]', '', s)
    return s.replace(' ', '-')


def parse(lines):
    """Returns (preamble lines, [(heading, lines)], [(slug, heading line index)])."""
    pre, sections, fence = [], [], False
    for line in lines:
        if line.startswith('```') or line.startswith('~~~'):
            fence = not fence
        if not fence and line.startswith('## '):
            sections.append((line[3:].strip(), [line]))
        elif sections:
            sections[-1][1].append(line)
        else:
            pre.append(line)
    return pre, sections


def anchors(lines):
    """Slug of every heading in lines, outside code fences, with GitHub's -1 suffix on repeats."""
    seen, out, fence = {}, [], False
    for line in lines:
        if line.startswith('```') or line.startswith('~~~'):
            fence = not fence
        m = re.match(r'#{1,6}\s+(.*?)\s*#*\s*$', line)
        if fence or not m:
            continue
        s = slug(m.group(1))
        n = seen.get(s, 0)
        seen[s] = n + 1
        out.append(s if n == 0 else f'{s}-{n}')
    return out


LINK = re.compile(r'(\]\(|^\[[^\]]+\]:\s*)(<?)([^)\s>]+)')


def fix_links(lines, page, anchor_page, warn):
    out, fence = [], False
    for line in lines:
        if line.startswith('```') or line.startswith('~~~'):
            fence = not fence
        if fence:
            out.append(line)
            continue

        def sub(m):
            head, lt, target = m.group(1), m.group(2), m.group(3)
            if re.match(r'[a-z][a-z0-9+.-]*:', target, re.I) or target.startswith('/'):
                return m.group(0)
            path, _, frag = target.partition('#')
            if path in ('', 'README.md'):
                if not frag:
                    return m.group(0)
                home = anchor_page.get(frag)
                if home is None:
                    warn(f'anchor #{frag} in {page} has no heading')
                    return m.group(0)
                new = ('' if home == page else home) + '#' + frag
            else:
                new = '../' + target
            return head + lt + new
        out.append(LINK.sub(sub, line))
    return out


def main():
    here = os.path.dirname(os.path.abspath(__file__))
    ap = argparse.ArgumentParser()
    ap.add_argument('--root', default=os.path.dirname(here), help='the webkit folder')
    args = ap.parse_args()
    readme = os.path.join(args.root, 'README.md')
    docs = os.path.join(args.root, 'docs')
    with open(readme, encoding='utf-8') as f:
        text = f.read()
    lines = text.split('\n')
    if lines and lines[-1] == '':
        lines.pop()
    if len(lines) <= SHORT_LINES:
        print(f'{readme} has {len(lines)} lines, already split, nothing to do')
        return 0

    pre, sections = parse(lines)
    pages = {f: [] for f, _, _ in PAGES}
    for heading, body in sections:
        page = PAGE_OF.get(heading)
        if page is None:
            page = 'misc.md'
            print(f'warning: no page for "## {heading}", put it in misc.md; add it to PAGES '
                  'and the docs index', file=sys.stderr)
        pages[page].append(body)
    pages['engine.md'].append(pre)

    anchor_page = {}
    for f, bodies in pages.items():
        for body in bodies:
            for a in anchors(body):
                anchor_page.setdefault(a, f)
    warnings = []
    os.makedirs(docs, exist_ok=True)
    for f, bodies in pages.items():
        if not bodies:
            continue
        if f == 'engine.md':
            blocks = [b for b in bodies[0]]
            content = fix_links(blocks, f, anchor_page, warnings.append)
            out = '\n'.join(content).strip('\n') + '\n'
        else:
            parts = []
            for body in bodies:
                parts.append('\n'.join(fix_links(body, f, anchor_page, warnings.append))
                             .strip('\n'))
            out = f'# {TITLE_OF[f]}\n\n' + '\n\n'.join(parts) + '\n'
        with open(os.path.join(docs, f), 'w', encoding='utf-8') as fh:
            fh.write(out)
        print(f'wrote docs/{f}: {out.count(chr(10))} lines')
    for w in warnings:
        print('warning:', w, file=sys.stderr)
    with open(readme, 'w', encoding='utf-8') as fh:
        fh.write(SHORT_README.strip('\n') + '\n')
    print(f'wrote {readme}')
    return 0


if __name__ == '__main__':
    sys.exit(main())
