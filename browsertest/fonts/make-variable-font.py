#!/usr/bin/env python3
"""Writes a TrueType font with one weight axis and no dependencies.

Two glyphs: "I" is a bar and "." is a dot. The weight axis runs 100 to 900 with 400 as the default.
The bar's right edge and the advance move with the weight, so the stem is 5 units wide per 1000 at
100, 100 at 400 and 300 at 900, and a page can tell the instances apart by how many pixels the bar
covers.

  make-variable-font.py out.ttf
"""
import struct
import sys

UPM = 1000
LSB = 100
STEM = 100
HEAVY = 200   # added to the stem at wght 900 (normalized +1)
LIGHT = -50   # added to the stem at wght 100 (normalized -1)


def pad4(b):
    return b + b"\0" * (-len(b) % 4)


def checksum(b):
    b = pad4(b)
    return sum(struct.unpack(">%dL" % (len(b) // 4), b)) & 0xFFFFFFFF


def rect(x0, y0, x1, y1):
    # One contour of four on-curve points, 16 bit coordinates.
    xs = [x0, x0, x1, x1]
    ys = [y0, y1, y1, y0]
    out = struct.pack(">hhhhh", 1, x0, y0, x1, y1) + struct.pack(">HH", 3, 0) + bytes([1] * 4)
    for values in (xs, ys):
        prev = 0
        for v in values:
            out += struct.pack(">h", v - prev)
            prev = v
    return out


def f16(v):
    return int(round(v * 65536))


def f2dot14(v):
    return int(round(v * 16384)) & 0xFFFF


def tuple_deltas(d):
    # Points 0..3 then the four phantom points; only the bar's right edge and the advance move.
    xs = [0, 0, d, d, 0, d, 0, 0]
    return bytes([0x47]) + b"".join(struct.pack(">h", x) for x in xs) + bytes([0x87])


def gvar_for_bar():
    shared_points = bytes([0])  # every point
    parts = []
    for index, d in ((0, HEAVY), (1, LIGHT)):
        data = tuple_deltas(d)
        parts.append((index, data))
    headers = b"".join(struct.pack(">HH", len(data), index) for index, data in parts)
    serialized = shared_points + b"".join(data for _, data in parts)
    head = struct.pack(">HH", 0x8000 | len(parts), 4 + len(headers))
    return pad4(head + headers + serialized)


def build():
    bar = rect(LSB, 0, LSB + STEM, 700)
    dot = rect(LSB, 0, LSB + 100, 100)
    glyphs = [b"", bar, dot]
    advance = [500, LSB + STEM + LSB, 300]
    glyf = b""
    loca = []
    for g in glyphs:
        loca.append(len(glyf))
        glyf += pad4(g)
    loca.append(len(glyf))
    loca_t = b"".join(struct.pack(">L", o) for o in loca)

    head = (struct.pack(">HHLLL", 1, 0, 0x00010000, 0, 0x5F0F3CF5) + struct.pack(">HH", 0x000B, UPM)
            + struct.pack(">qq", 0, 0) + struct.pack(">hhhh", 0, 0, 500, 800)
            + struct.pack(">HHhhhh", 0, 8, 2, 1, 0, 0)[:-2])
    hhea = (struct.pack(">HH", 1, 0) + struct.pack(">hhhH", 800, -200, 0, 500) + struct.pack(">hhh", 0, 0, 500)
            + struct.pack(">hhh", 1, 0, 0) + struct.pack(">hhhh", 0, 0, 0, 0) + struct.pack(">hH", 0, 3))
    maxp = struct.pack(">LH", 0x00010000, 3) + struct.pack(">HHHHHHHHHHHHH", 4, 1, 0, 0, 2, 0, 0, 0, 0, 0, 0, 0, 0)
    hmtx = b"".join(struct.pack(">Hh", a, 0 if i == 0 else LSB) for i, a in enumerate(advance))

    segs = [(0x2E, 0x2E, 2 - 0x2E), (0x49, 0x49, 1 - 0x49), (0xFFFF, 0xFFFF, 1)]
    n = len(segs)
    sub = struct.pack(">HHH", 4, 16 + 8 * n, 0) + struct.pack(">HHHH", n * 2, 4, 1, 2 * n - 4)
    sub += b"".join(struct.pack(">H", s[1]) for s in segs) + struct.pack(">H", 0)
    sub += b"".join(struct.pack(">H", s[0]) for s in segs)
    sub += b"".join(struct.pack(">H", s[2] & 0xFFFF) for s in segs)
    sub += b"".join(struct.pack(">H", 0) for _ in segs)
    cmap = struct.pack(">HH", 0, 1) + struct.pack(">HHL", 3, 1, 12) + sub

    os2 = (struct.pack(">HhHHH", 4, 500, 400, 5, 0) + struct.pack(">" + "h" * 11, *([0] * 11))
           + b"\0" * 10 + b"\0" * 16 + b"NONE" + struct.pack(">HHH", 0x40, 0x2E, 0x49)
           + struct.pack(">hhhHH", 800, -200, 0, 800, 200) + struct.pack(">LL", 1, 0)
           + struct.pack(">hhHHH", 500, 700, 0, 0, 0))
    post = struct.pack(">LLhhLLLLL", 0x00030000, 0, -100, 50, 0, 0, 0, 0, 0)

    names = [(1, "Wiiu Variable"), (2, "Regular"), (4, "Wiiu Variable"), (6, "WiiuVariable"), (256, "Weight")]
    strs, recs = b"", b""
    for nid, text in names:
        raw = text.encode("utf-16-be")
        recs += struct.pack(">HHHHHH", 3, 1, 0x409, nid, len(raw), len(strs))
        strs += raw
    name = struct.pack(">HHH", 0, len(names), 6 + 12 * len(names)) + recs + strs

    fvar = (struct.pack(">HHHHHHHH", 1, 0, 16, 2, 1, 20, 0, 8)
            + b"wght" + struct.pack(">lllHH", f16(100), f16(400), f16(900), 0, 256))

    bar_data = gvar_for_bar()
    datas = [b"", bar_data, b""]
    offsets, pos = [], 0
    for d in datas:
        offsets.append(pos)
        pos += len(d)
    offsets.append(pos)
    shared = struct.pack(">HH", f2dot14(1.0), f2dot14(-1.0))
    off_table = b"".join(struct.pack(">H", o // 2) for o in offsets)
    shared_off = 20 + len(off_table)
    data_off = shared_off + len(shared)
    gvar = (struct.pack(">HHHHLHHL", 1, 0, 1, 2, shared_off, 3, 0, data_off) + off_table + shared + b"".join(datas))

    tables = {b"OS/2": os2, b"cmap": cmap, b"fvar": fvar, b"glyf": glyf, b"gvar": gvar, b"head": head,
              b"hhea": hhea, b"hmtx": hmtx, b"loca": loca_t, b"maxp": maxp, b"name": name, b"post": post}
    tags = sorted(tables)
    count = len(tags)
    entry = 0
    while (2 << entry) <= count:
        entry += 1
    search = (1 << entry) * 16
    out = struct.pack(">LHHHH", 0x00010000, count, search, entry, count * 16 - search)
    offset = 12 + 16 * count
    body = b""
    for tag in tags:
        t = tables[tag]
        out += tag + struct.pack(">LLL", checksum(t), offset + len(body), len(t))
        body += pad4(t)
    font = bytearray(out + body)
    # head.checkSumAdjustment sits 8 bytes into the table
    head_at = offset + (len(b"".join(pad4(tables[t]) for t in tags[:tags.index(b"head")])))
    adjust = (0xB1B0AFBA - checksum(bytes(font))) & 0xFFFFFFFF
    struct.pack_into(">L", font, head_at + 8, adjust)
    return bytes(font)


if __name__ == "__main__":
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    with open(sys.argv[1], "wb") as f:
        f.write(build())
