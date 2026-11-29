#!/usr/bin/env python3
"""Decodes the chip.jpg that community-test leaves in the folder it's given with macOS sips, and
Pillow when it's there, and compares it with chip.png over opaque black: the whole picture, which
has a square of noise-like art, and the smooth band above the title bar. With Pillow it also encodes
the PNG at the same quality with libjpeg and checks the two come out alike. Mac only.

usage: python3 chip-roundtrip.py <folder with chip.png and chip.jpg>
"""

import math
import os
import struct
import subprocess
import sys
import tempfile
import zlib


def read_png(path):
    """8-bit RGBA with filter 0 on every row, as TestPng.h writes it, flattened over black."""
    data = open(path, "rb").read()
    at = 8
    packed = b""
    width = height = 0
    while at < len(data):
        (length,) = struct.unpack(">I", data[at:at + 4])
        kind = data[at + 4:at + 8]
        body = data[at + 8:at + 8 + length]
        if kind == b"IHDR":
            width, height = struct.unpack(">II", body[:8])
        elif kind == b"IDAT":
            packed += body
        at += 12 + length
    raw = zlib.decompress(packed)
    stride = width * 4 + 1
    pixels = []
    for y in range(height):
        row = raw[y * stride:(y + 1) * stride]
        assert row[0] == 0, "filter 0 only"
        for x in range(width):
            r, g, b, a = row[1 + x * 4:5 + x * 4]
            pixels.append(tuple((v * a + 127) // 255 for v in (r, g, b)))
    return width, height, pixels


def read_bmp(path):
    data = open(path, "rb").read()
    offset = struct.unpack("<I", data[10:14])[0]
    width, height = struct.unpack("<ii", data[18:26])
    bits = struct.unpack("<H", data[28:30])[0]
    step = bits // 8
    stride = (width * step + 3) & ~3
    top_down = height < 0
    height = abs(height)
    pixels = [None] * (width * height)
    for row in range(height):
        y = row if top_down else height - 1 - row
        base = offset + row * stride
        for x in range(width):
            b, g, r = data[base + x * step:base + x * step + 3]
            pixels[y * width + x] = (r, g, b)
    return width, height, pixels


def sips_decode(jpg):
    with tempfile.TemporaryDirectory() as folder:
        out = os.path.join(folder, "chip.bmp")
        subprocess.run(["sips", "-s", "format", "bmp", jpg, "--out", out], check=True, capture_output=True)
        return read_bmp(out)


def pillow_decode(jpg):
    try:
        from PIL import Image
    except ImportError:
        return None
    image = Image.open(jpg)
    assert image.format == "JPEG" and image.mode == "RGB", (image.format, image.mode)
    assert not image.info.get("progressive"), "baseline"
    return image.width, image.height, list(zip(*[iter(image.tobytes())] * 3))


# The band above the title bar: gradient only.
SMOOTH = (450, 0, 800, 100)


def psnr(expected, got, box=None):
    width, height, want = expected
    left, top, right, bottom = box or (0, 0, width, height)
    total = 0
    count = 0
    for y in range(top, bottom):
        for x in range(left, right):
            a = want[y * width + x]
            b = got[2][y * width + x]
            total += sum((a[i] - b[i]) ** 2 for i in range(3))
            count += 3
    mse = total / count
    return 10 * math.log10(255 * 255 / mse) if mse else 99.0


def compare(name, expected, got):
    width, height, _ = expected
    if (width, height) != got[:2]:
        print(f"FAIL {name}: {got[0]}x{got[1]}")
        return False
    whole = psnr(expected, got)
    smooth = psnr(expected, got, SMOOTH)
    ok = whole >= 27 and smooth >= 40
    print(f"{'PASS' if ok else 'FAIL'} {name}: {width}x{height}, PSNR {whole:.1f} dB, {smooth:.1f} dB on the smooth band")
    return ok


def libjpeg_alike(png, jpg, quality):
    """Pillow's libjpeg at the same quality and 4:2:0, against ours: sizes within 10%, PSNR within 1 dB."""
    import io
    from PIL import Image
    source = Image.open(png).convert("RGBA")
    flat = Image.alpha_composite(Image.new("RGBA", source.size, (0, 0, 0, 255)), source).convert("RGB")
    buffer = io.BytesIO()
    flat.save(buffer, "JPEG", quality=quality, subsampling=2)
    theirs = Image.open(io.BytesIO(buffer.getvalue())).convert("RGB")
    ours = Image.open(jpg).convert("RGB")
    expected = (flat.width, flat.height, list(zip(*[iter(flat.tobytes())] * 3)))
    a = psnr(expected, (flat.width, flat.height, list(zip(*[iter(theirs.tobytes())] * 3))))
    b = psnr(expected, (flat.width, flat.height, list(zip(*[iter(ours.tobytes())] * 3))))
    size_theirs, size_ours = len(buffer.getvalue()), os.path.getsize(jpg)
    ok = abs(a - b) <= 1 and abs(size_theirs - size_ours) <= size_theirs / 10
    print(f"{'PASS' if ok else 'FAIL'} libjpeg at q{quality}: {size_theirs} bytes, {a:.2f} dB; ours {size_ours} bytes, {b:.2f} dB")
    return ok


def main():
    folder = sys.argv[1]
    expected = read_png(os.path.join(folder, "chip.png"))
    jpg = os.path.join(folder, "chip.jpg")
    ok = compare("sips decodes it", expected, sips_decode(jpg))
    pillow = pillow_decode(jpg)
    if pillow is None:
        print("skip Pillow: not installed")
    else:
        ok = compare("Pillow decodes it as a baseline RGB JPEG", expected, pillow) and ok
        ok = libjpeg_alike(os.path.join(folder, "chip.png"), jpg, 85) and ok
    print("all passed" if ok else "FAILED")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
