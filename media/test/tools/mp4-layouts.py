#!/usr/bin/env python3
"""Lays out a progressive MP4 a few other ways, with the same samples, for the seek checks.

    mp4-layouts.py <clip.mp4> <out-dir>

writes <name>-moov-end.mp4, with moov after mdat the way a file written without faststart has it,
and <name>-late-start.mp4, with moov in front and an empty edit of half a second ahead of every
track's own edits, so the first sample plays at 0.5 s. Sample bytes never change: only moov does,
and every chunk offset moves with mdat.
"""

import os
import struct
import sys

CONTAINERS = {b"moov", b"trak", b"edts", b"mdia", b"minf", b"stbl"}
LATE_START = 0.5


def parse(data, start, end):
    boxes = []
    at = start
    while at < end:
        size, kind = struct.unpack(">I4s", data[at:at + 8])
        header = 8
        if size == 1:
            size = struct.unpack(">Q", data[at + 8:at + 16])[0]
            header = 16
        elif size == 0:
            size = end - at
        if kind in CONTAINERS:
            boxes.append([kind, parse(data, at + header, at + size)])
        else:
            boxes.append([kind, data[at + header:at + size]])
        at += size
    return boxes


def serialize(boxes):
    out = bytearray()
    for kind, body in boxes:
        payload = serialize(body) if isinstance(body, list) else body
        out += struct.pack(">I4s", len(payload) + 8, kind) + payload
    return bytes(out)


def children(boxes, kind):
    return [box for box in boxes if box[0] == kind]


def shift_offsets(moov, delta):
    for trak in children(moov, b"trak"):
        stbl = children(children(children(trak[1], b"mdia")[0][1], b"minf")[0][1], b"stbl")[0][1]
        for box in stbl:
            if box[0] not in (b"stco", b"co64"):
                continue
            body = box[1]
            count = struct.unpack(">I", body[4:8])[0]
            wide = box[0] == b"co64"
            form = ">%d%s" % (count, "Q" if wide else "I")
            offsets = [offset + delta for offset in struct.unpack(form, body[8:])]
            if not wide and max(offsets) >= 1 << 32:
                sys.exit("an offset no longer fits in stco")
            box[1] = body[:8] + struct.pack(form, *offsets)


def movie_timescale(moov):
    body = children(moov, b"mvhd")[0][1]
    return struct.unpack(">I", body[20:24] if body[0] == 1 else body[12:16])[0]


def add_duration(body, at_v0, at_v1, extra):
    if body[0] == 1:
        value = struct.unpack(">Q", body[at_v1:at_v1 + 8])[0] + extra
        return body[:at_v1] + struct.pack(">Q", value) + body[at_v1 + 8:]
    value = struct.unpack(">I", body[at_v0:at_v0 + 4])[0] + extra
    return body[:at_v0] + struct.pack(">I", value) + body[at_v0 + 4:]


def start_late(moov):
    empty = round(LATE_START * movie_timescale(moov))
    mvhd = children(moov, b"mvhd")[0]
    mvhd[1] = add_duration(mvhd[1], 16, 24, empty)
    for trak in moov:
        if trak[0] != b"trak":
            continue
        tkhd = children(trak[1], b"tkhd")[0]
        tkhd[1] = add_duration(tkhd[1], 20, 28, empty)
        edts = children(trak[1], b"edts")
        if not edts:
            sys.exit("a track has no edit list")
        elst = children(edts[0][1], b"elst")[0]
        body = elst[1]
        version = body[0]
        count = struct.unpack(">I", body[4:8])[0]
        entry = struct.pack(">QqI", empty, -1, 0x10000) if version == 1 else struct.pack(">IiI", empty, -1, 0x10000)
        elst[1] = body[:4] + struct.pack(">I", count + 1) + entry + body[8:]


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    path, folder = sys.argv[1], sys.argv[2]
    data = open(path, "rb").read()
    top = parse(data, 0, len(data))
    kinds = [box[0] for box in top]
    if kinds.count(b"moov") != 1 or kinds.count(b"mdat") != 1:
        sys.exit("expected one moov and one mdat")
    # Where mdat's body starts now, so the offsets can follow it.
    at = 0
    for kind, body in top:
        size = len(serialize([[kind, body]]))
        if kind == b"mdat":
            mdat_body = at + 8
            break
        at += size
    if len(children(top, b"mdat")[0][1]) + 8 >= 1 << 32:
        sys.exit("mdat is too big for this tool")
    name = os.path.splitext(os.path.basename(path))[0]
    os.makedirs(folder, exist_ok=True)

    def write(suffix, boxes):
        moov = children(boxes, b"moov")[0][1]
        at = 0
        for kind, body in boxes:
            if kind == b"mdat":
                shift_offsets(moov, at + 8 - mdat_body)
                break
            at += len(serialize([[kind, body]]))
        with open(os.path.join(folder, "%s-%s.mp4" % (name, suffix)), "wb") as out:
            out.write(serialize(boxes))

    def copy():
        return parse(data, 0, len(data))

    # moov moved behind mdat. Its size doesn't change, so offsets only move by where mdat went.
    boxes = [box for box in copy() if box[0] != b"moov"] + children(copy(), b"moov")
    write("moov-end", boxes)
    # moov in front, a few bytes bigger.
    boxes = copy()
    moov = children(boxes, b"moov")[0]
    boxes.remove(moov)
    boxes.insert(1, moov)
    start_late(moov[1])
    write("late-start", boxes)


if __name__ == "__main__":
    main()
