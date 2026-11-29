#!/usr/bin/env python3
"""Makes playertest streams from the stitched-ad fixtures.

    ad-fixture-streams.py <fixtures folder> <output folder> [<fixture> ...]

Each MPEG-TS fixture (ts-preroll and ts-midroll-source unless named) becomes <output>/<fixture>/
with stream.m3u8, a media playlist that has ended with every segment its playlists list, in
sequence order, and the segment files beside it. Each segment keeps its EXTINF title, so an ad
stays flagged, and its discontinuity. Copy the folders to sd:/wiiu/playertest/streams, where
playertest plays each one as live through ReplayFetcher.
"""

import os
import re
import shutil
import sys

DEFAULT = ['ts-preroll', 'ts-midroll-source']


def segments_of(folder, name):
    playlists = sorted(f for f in os.listdir(folder) if re.match(re.escape(name) + r'-\d\d\.m3u8$', f))
    if not playlists:
        sys.exit('no playlists for %s in %s' % (name, folder))
    found = {}
    target = 0
    for playlist in playlists:
        sequence = 0
        discontinuity = False
        extinf = None
        for line in open(os.path.join(folder, playlist)).read().splitlines():
            if line.startswith('#EXT-X-MEDIA-SEQUENCE:'):
                sequence = int(line.split(':', 1)[1])
            elif line.startswith('#EXT-X-TARGETDURATION:'):
                target = max(target, int(line.split(':', 1)[1]))
            elif line.startswith('#EXT-X-DISCONTINUITY'):
                discontinuity = True
            elif line.startswith('#EXTINF:'):
                extinf = line
            elif line and not line.startswith('#'):
                if not line.endswith('.ts'):
                    sys.exit('%s: %s is not MPEG-TS' % (name, line))
                found.setdefault(sequence, (extinf, discontinuity, line))
                sequence += 1
                discontinuity = False
                extinf = None
    return target, [found[key] for key in sorted(found)]


def main():
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    folder, output = sys.argv[1], sys.argv[2]
    for name in sys.argv[3:] or DEFAULT:
        target, segments = segments_of(folder, name)
        out = os.path.join(output, name)
        os.makedirs(out, exist_ok=True)
        lines = ['#EXTM3U', '#EXT-X-VERSION:3', '#EXT-X-TARGETDURATION:%d' % target, '#EXT-X-MEDIA-SEQUENCE:0',
                 '#EXT-X-PLAYLIST-TYPE:VOD']
        for extinf, discontinuity, uri in segments:
            if discontinuity:
                lines.append('#EXT-X-DISCONTINUITY')
            lines.append(extinf)
            lines.append(uri)
            shutil.copyfile(os.path.join(folder, uri), os.path.join(out, uri))
        lines.append('#EXT-X-ENDLIST')
        with open(os.path.join(out, 'stream.m3u8'), 'w') as playlist:
            playlist.write('\n'.join(lines) + '\n')
        ads = sum(1 for extinf, _, _ in segments if not extinf.endswith(',live'))
        print('%s: %d segments, %d of them ads' % (name, len(segments), ads))


if __name__ == '__main__':
    main()
