#!/usr/bin/env python3
"""Serves a folder over HTTP with Range requests, for vodtest's file= on the LAN. Python's own
http.server answers every GET whole, and the backend reads a file a range at a time.

    vodtest/tools/range-server.py <folder>
    vodtest/tools/range-server.py --bind 192.168.1.10 --port 8080 <folder>

GET and HEAD with "Range: bytes=<first>-<last>", "bytes=<first>-" or "bytes=-<suffix>" get a 206
with Content-Range, anything without a Range header a 200 with the whole file, and a range past
the end a 416. Only one range a request. Each request gets a line with the client, the file and
the bytes sent.
"""

import argparse
import datetime
import http.server
import os
import re
import socketserver
import sys
import urllib.parse

CHUNK = 256 * 1024
RANGE = re.compile(r"^bytes=(\d*)-(\d*)$")
TYPES = {".mp4": "video/mp4", ".m4a": "audio/mp4", ".m4v": "video/mp4", ".ts": "video/mp2t",
         ".m3u8": "application/vnd.apple.mpegurl"}


def log(text):
    stamp = datetime.datetime.now().strftime("%H:%M:%S.%f")[:-3]
    print(f"{stamp} {text}", flush=True)


class Handler(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"
    root = "."

    def log_message(self, format, *args):
        pass

    def do_HEAD(self):
        self.answer(False)

    def do_GET(self):
        self.answer(True)

    def fail(self, status):
        self.send_response(status)
        self.send_header("Content-Length", "0")
        self.end_headers()
        log(f"{self.client_address[0]} {self.path} {status}")

    def answer(self, body):
        path = urllib.parse.unquote(urllib.parse.urlsplit(self.path).path).lstrip("/")
        full = os.path.realpath(os.path.join(self.root, path))
        if os.path.commonpath([full, self.root]) != self.root or not os.path.isfile(full):
            return self.fail(404)
        size = os.path.getsize(full)
        first, last = 0, size - 1
        partial = False
        asked = self.headers.get("Range")
        if asked:
            match = RANGE.match(asked.strip())
            if not match or (not match.group(1) and not match.group(2)):
                return self.fail(416)
            if match.group(1):
                first = int(match.group(1))
                if match.group(2):
                    last = min(int(match.group(2)), size - 1)
            else:
                first = max(size - int(match.group(2)), 0)
            if first >= size or first > last:
                self.send_response(416)
                self.send_header("Content-Range", f"bytes */{size}")
                self.send_header("Content-Length", "0")
                self.end_headers()
                log(f"{self.client_address[0]} {path} {asked} past {size}, 416")
                return
            partial = True
        length = last - first + 1
        self.send_response(206 if partial else 200)
        self.send_header("Content-Type", TYPES.get(os.path.splitext(full)[1].lower(), "application/octet-stream"))
        self.send_header("Accept-Ranges", "bytes")
        self.send_header("Content-Length", str(length))
        if partial:
            self.send_header("Content-Range", f"bytes {first}-{last}/{size}")
        self.end_headers()
        sent = 0
        if body:
            with open(full, "rb") as file:
                file.seek(first)
                while sent < length:
                    chunk = file.read(min(CHUNK, length - sent))
                    if not chunk:
                        break
                    try:
                        self.wfile.write(chunk)
                    except (BrokenPipeError, ConnectionResetError):
                        break
                    sent += len(chunk)
        log(f"{self.client_address[0]} {self.command} {path} {asked or 'whole'}: {sent} of {length} bytes")


class Server(socketserver.ThreadingMixIn, http.server.HTTPServer):
    daemon_threads = True
    allow_reuse_address = True


def main():
    parser = argparse.ArgumentParser(description="Serves a folder with HTTP Range requests.")
    parser.add_argument("folder")
    parser.add_argument("--bind", default="0.0.0.0")
    parser.add_argument("--port", type=int, default=8080)
    args = parser.parse_args()
    Handler.root = os.path.realpath(args.folder)
    if not os.path.isdir(Handler.root):
        sys.exit(f"{args.folder} isn't a folder")
    server = Server((args.bind, args.port), Handler)
    log(f"serving {Handler.root} on {args.bind}:{args.port}")
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    main()
