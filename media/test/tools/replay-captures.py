#!/usr/bin/env python3
"""Serves a captured Twitch ad break over local HTTP the way Twitch served it, for hls-live and
player-live to play.

    replay-captures.py <capture folder> <URL file> [--from <seconds>] [--rungs p|p,s] [--speed <x>]
                       [--no-delay] [--for <seconds>]

The capture is one channel's folder: master.m3u8, playlists/<key>-<rung>/NNNNN-<unix time>.m3u8
(every changed media playlist), segments/<key>-<rung>/<sequence>.ts|.mp4 plus init-N.mp4, and
log.jsonl (one line per poll and segment fetch). Key p is the player's pick, s the lowest rung.
Captures stay out of the repo, and nothing here prints their content.

It writes http://127.0.0.1:<port>/master.m3u8 to the URL file, which is what hls-live and
player-live read, and serves:
- master.m3u8: the captured master with only the rungs that have playlists (p by default, both with
  --rungs p,s), each as <key>.m3u8.
- <key>.m3u8: the snapshot that was current at the replay's time. The clock starts at the first
  request, at --from seconds after the capture's first snapshot, and runs at --speed. seg-N lines
  become <key>/N.ts or .mp4, each EXT-X-MAP gets the init the capture fetched for the segment after
  it, and prefetch lines go, since their URLs weren't kept.
- <key>/<file>: the captured segment, after the time its fetch took in the capture unless
  --no-delay, and a 404 for one that wasn't kept.

Each request goes to stderr as one line: the replay's time, the path, and for a playlist which
snapshot, its sequence range and how many of its segments are ads. It stops after --for seconds,
or on Ctrl-C.
"""

import argparse
import glob
import http.server
import json
import os
import re
import sys
import threading
import time


class Capture:
    def __init__(self, folder, keys):
        self.folder = folder
        self.rungs = {}
        self.fetch = {}
        self.maps = {}
        with open(os.path.join(folder, 'log.jsonl')) as log:
            for line in log:
                entry = json.loads(line)
                if entry['kind'] == 'start':
                    self.rungs = {key: rung for key, rung in entry['rungs'].items() if key in keys}
                elif entry['kind'] == 'seg':
                    self.fetch[(entry['key'], entry['seq'])] = entry.get('secs', 0)
                    if entry.get('map') is not None:
                        self.maps[(entry['key'], entry['seq'])] = entry['map']
        self.snapshots = {}
        for key, rung in self.rungs.items():
            paths = glob.glob(os.path.join(folder, 'playlists', '%s-%s' % (key, rung), '*.m3u8'))
            listed = []
            for path in paths:
                match = re.match(r'(\d+)-(\d+)\.m3u8$', os.path.basename(path))
                if match:
                    listed.append((int(match.group(2)), int(match.group(1)), path))
            self.snapshots[key] = sorted(listed)
        self.rungs = {key: rung for key, rung in self.rungs.items() if self.snapshots.get(key)}
        if not self.rungs:
            sys.exit('no playlists for %s in %s' % (','.join(keys), folder))
        self.start = min(snapshots[0][0] for snapshots in self.snapshots.values())
        self.extension = {}
        for key, rung in self.rungs.items():
            fmp4 = os.path.exists(os.path.join(self.segments(key), 'init-0.mp4'))
            self.extension[key] = 'mp4' if fmp4 else 'ts'

    def segments(self, key):
        return os.path.join(self.folder, 'segments', '%s-%s' % (key, self.rungs[key]))

    def master(self):
        lines = open(os.path.join(self.folder, 'master.m3u8')).read().splitlines()
        wanted = {rung: key for key, rung in self.rungs.items()}
        out = []
        pending = []
        for line in lines:
            if line.startswith('#EXT-X-MEDIA:') or line.startswith('#EXT-X-STREAM-INF:'):
                pending.append(line)
            elif line and not line.startswith('#'):
                rung = line[:-len('.m3u8')] if line.endswith('.m3u8') else line
                if rung in wanted:
                    out.extend(pending)
                    out.append('%s.m3u8' % wanted[rung])
                pending = []
            else:
                out.extend(pending)
                pending = []
                out.append(line)
        return '\n'.join(out) + '\n'

    def snapshot(self, key, at):
        chosen = self.snapshots[key][0]
        for snapshot in self.snapshots[key]:
            if snapshot[0] > at:
                break
            chosen = snapshot
        return chosen

    def playlist(self, key, path):
        lines = open(path).read().splitlines()
        sequence = 0
        for line in lines:
            if line.startswith('#EXT-X-MEDIA-SEQUENCE:'):
                sequence = int(line.split(':', 1)[1])
        # Each segment's sequence, for the MAP lines ahead of it.
        numbers = []
        current = sequence
        for line in lines:
            if line and not line.startswith('#'):
                numbers.append(current)
                current += 1
        out = []
        index = 0
        last_map = 0
        titles = []
        for line in lines:
            if line.startswith('#EXT-X-TWITCH-PREFETCH'):
                continue
            if line.startswith('#EXT-X-MAP'):
                upcoming = numbers[index] if index < len(numbers) else current
                last_map = self.maps.get((key, upcoming), last_map)
                out.append('#EXT-X-MAP:URI="%s/init-%d.mp4"' % (key, last_map))
                continue
            if line.startswith('#EXTINF'):
                titles.append(line.split(',', 1)[1] if ',' in line else '')
            if line and not line.startswith('#'):
                number = numbers[index]
                if (key, number) in self.maps:
                    last_map = self.maps[(key, number)]
                out.append('%s/%d.%s' % (key, number, self.extension[key]))
                index += 1
                continue
            out.append(line)
        ads = sum(1 for title in titles if title and title != 'live')
        last = numbers[-1] if numbers else sequence - 1
        return '\n'.join(out) + '\n', '%d..%d, %d ads' % (sequence, last, ads)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('capture')
    parser.add_argument('url_file')
    parser.add_argument('--from', dest='start', type=float, default=0)
    parser.add_argument('--rungs', default='p')
    parser.add_argument('--speed', type=float, default=1)
    parser.add_argument('--no-delay', action='store_true')
    parser.add_argument('--for', dest='duration', type=float, default=0)
    args = parser.parse_args()

    capture = Capture(args.capture, args.rungs.split(','))
    began = []
    lock = threading.Lock()

    def replay_time():
        with lock:
            if not began:
                began.append(time.monotonic())
            return capture.start + args.start + (time.monotonic() - began[0]) * args.speed

    class Handler(http.server.BaseHTTPRequestHandler):
        protocol_version = 'HTTP/1.1'

        def log_message(self, format, *values):
            pass

        def note(self, what):
            at = replay_time() - capture.start
            sys.stderr.write('%8.2f %s\n' % (at, what))
            sys.stderr.flush()

        def answer(self, status, body, kind):
            self.send_response(status)
            self.send_header('Content-Type', kind)
            self.send_header('Content-Length', str(len(body)))
            self.end_headers()
            self.wfile.write(body)

        def do_GET(self):
            path = self.path.split('?', 1)[0].lstrip('/')
            if path == 'master.m3u8':
                replay_time()
                self.note('master')
                self.answer(200, capture.master().encode(), 'application/vnd.apple.mpegurl')
                return
            match = re.match(r'([ps])\.m3u8$', path)
            if match and match.group(1) in capture.rungs:
                key = match.group(1)
                stamp, number, snapshot = capture.snapshot(key, replay_time())
                body, summary = capture.playlist(key, snapshot)
                self.note('%s snapshot %05d: %s' % (path, number, summary))
                self.answer(200, body.encode(), 'application/vnd.apple.mpegurl')
                return
            match = re.match(r'([ps])/((\d+)\.(ts|mp4)|init-\d+\.mp4)$', path)
            if match and match.group(1) in capture.rungs:
                key = match.group(1)
                file = os.path.join(capture.segments(key), match.group(2))
                if not os.path.exists(file):
                    self.note('%s not kept, 404' % path)
                    self.answer(404, b'', 'text/plain')
                    return
                if match.group(3) and not args.no_delay:
                    time.sleep(capture.fetch.get((key, int(match.group(3))), 0) / args.speed)
                data = open(file, 'rb').read()
                self.note('%s %d bytes' % (path, len(data)))
                kind = 'video/mp2t' if file.endswith('.ts') else 'video/mp4'
                self.answer(200, data, kind)
                return
            self.note('%s unknown, 404' % path)
            self.answer(404, b'', 'text/plain')

    server = http.server.ThreadingHTTPServer(('127.0.0.1', 0), Handler)
    server.daemon_threads = True
    with open(args.url_file, 'w') as out:
        out.write('http://127.0.0.1:%d/master.m3u8\n' % server.server_address[1])
    sys.stderr.write('serving %s (%s) from %.0f s on port %d\n' % (
        os.path.basename(os.path.normpath(args.capture)), ', '.join('%s %s' % item for item in sorted(capture.rungs.items())),
        args.start, server.server_address[1]))
    sys.stderr.flush()
    if args.duration > 0:
        threading.Timer(args.duration, server.shutdown).start()
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass


if __name__ == '__main__':
    main()
