#!/usr/bin/env python3
"""Draw the mda VIBE tile as a 960x540 PNG using only the Python stdlib.

Motif: an amber keyboard under a blue FM carrier wave and two cream rotor
horns, on a dark panel. No text, so the tile still reads in the VIBE menu.

Run from the repository root:  python tools/make_icon.py
Writes firmware/mda-vibe/icon.png
"""

import math
import struct
import zlib
from pathlib import Path

W, H, SS = 960, 540, 2
SW, SH = W * SS, H * SS
px = bytearray(SW * SH * 3)

NIGHT = (14, 16, 22)
PANEL = (23, 27, 36)
AMBER = (232, 161, 58)
GOLD = (242, 193, 78)
CREAM = (243, 239, 230)
BLUE = (101, 183, 232)
VIOLET = (156, 140, 240)
GREEN = (126, 214, 165)
INK = (8, 10, 15)


def put(x, y, color, alpha=1.0):
    x, y = int(x), int(y)
    if x < 0 or x >= SW or y < 0 or y >= SH:
        return
    if alpha >= 1.0:
        i = (y * SW + x) * 3
        px[i], px[i + 1], px[i + 2] = color
        return
    if alpha <= 0.0:
        return
    i = (y * SW + x) * 3
    for k in range(3):
        px[i + k] = int(px[i + k] * (1.0 - alpha) + color[k] * alpha)


def rect(x0, y0, x1, y1, color, alpha=1.0):
    x0, x1 = sorted((int(x0), int(x1)))
    y0, y1 = sorted((int(y0), int(y1)))
    x0 = max(0, x0); y0 = max(0, y0)
    x1 = min(SW, x1); y1 = min(SH, y1)
    for y in range(y0, y1):
        for x in range(x0, x1):
            put(x, y, color, alpha)


def disc(cx, cy, radius, color, alpha=1.0):
    r2 = radius * radius
    for y in range(max(0, int(cy - radius)), min(SH, int(cy + radius) + 1)):
        dy = y - cy
        for x in range(max(0, int(cx - radius)), min(SW, int(cx + radius) + 1)):
            dx = x - cx
            if dx * dx + dy * dy <= r2:
                put(x, y, color, alpha)


def ring(cx, cy, radius, width, color, alpha=1.0):
    outer = (radius + width / 2) ** 2
    inner = (max(0.0, radius - width / 2)) ** 2
    for y in range(max(0, int(cy - radius - width)), min(SH, int(cy + radius + width) + 1)):
        dy = y - cy
        for x in range(max(0, int(cx - radius - width)), min(SW, int(cx + radius + width) + 1)):
            dx = x - cx
            d2 = dx * dx + dy * dy
            if inner <= d2 <= outer:
                put(x, y, color, alpha)


def thick_line(x0, y0, x1, y1, width, color, alpha=1.0):
    steps = max(1, int(max(abs(x1 - x0), abs(y1 - y0))) + 1)
    radius = max(1.0, width / 2)
    for i in range(steps + 1):
        t = i / steps
        disc(x0 + (x1 - x0) * t, y0 + (y1 - y0) * t, radius, color, alpha)


def wave(fn, color, width, alpha=0.9):
    prev = None
    for x in range(0, W + 6, 3):
        y = fn(x)
        if prev is not None:
            thick_line(prev[0] * SS, prev[1] * SS, x * SS, y * SS, width * SS, color, alpha)
        prev = (x, y)


def main():
    # Background.
    for y in range(SH):
        t = y / (SH - 1)
        rect(0, y, SW, y + 1,
             (int(NIGHT[0] + 18 * t), int(NIGHT[1] + 12 * t), int(NIGHT[2] + 24 * t)))
    for x in range(-SH, SW + SH, 96 * SS):
        thick_line(x, SH, x + SH, 0, SS, AMBER, 0.035)

    # Halo behind the rotor horns.
    disc(650 * SS, 188 * SS, 218 * SS, AMBER, 0.07)
    ring(650 * SS, 188 * SS, 182 * SS, 12 * SS, AMBER, 0.14)
    ring(650 * SS, 188 * SS, 128 * SS, 4 * SS, BLUE, 0.18)

    # FM carrier and modulator lines.
    wave(lambda x: 202 + 44 * math.sin(2 * math.pi * (x / W * 2.5))
         + 9 * math.sin(2 * math.pi * (x / W * 13)), BLUE, 5, 0.9)
    wave(lambda x: 246 + 20 * math.sin(2 * math.pi * (x / W * 5.0) + 0.8), VIOLET, 3, 0.65)
    wave(lambda x: 322 + 9 * math.sin(2 * math.pi * (x / W * 3.0) + 1.4), GREEN, 3, 0.5)

    # Two Leslie-style rotor horns.
    for cx, cy, r in ((700, 156, 74), (836, 224, 56)):
        cx_s, cy_s, r_s = cx * SS, cy * SS, r * SS
        ring(cx_s, cy_s, r_s, 9 * SS, AMBER, 0.9)
        for angle in range(0, 360, 60):
            a = math.radians(angle)
            thick_line(cx_s, cy_s,
                       cx_s + math.cos(a) * r_s * 0.92,
                       cy_s + math.sin(a) * r_s * 0.92,
                       8 * SS, CREAM, 0.72)
        disc(cx_s, cy_s, 13 * SS, AMBER, 0.95)
        disc(cx_s, cy_s, 5 * SS, INK, 1.0)

    # Keyboard across the bottom.
    kx0, kx1, ky0, ky1 = 60, 900, 362, 498
    rect((kx0 + 8) * SS, (ky0 + 10) * SS, (kx1 + 8) * SS, (ky1 + 10) * SS, INK, 0.55)
    rect(kx0 * SS, ky0 * SS, kx1 * SS, ky1 * SS, INK, 1.0)
    white_w = (kx1 - kx0) / 14
    for i in range(14):
        x0 = kx0 + i * white_w
        rect((x0 + 1.5) * SS, (ky0 + 8) * SS,
             (x0 + white_w - 1.5) * SS, (ky1 - 3) * SS, CREAM, 1.0)
    for octave in range(2):
        for after in (0, 1, 3, 4, 5):
            bx = kx0 + (octave * 7 + after + 1) * white_w
            rect((bx - white_w * 0.28) * SS, (ky0 + 8) * SS,
                 (bx + white_w * 0.28) * SS, (ky0 + 8 + (ky1 - ky0) * 0.62) * SS,
                 INK, 1.0)
            rect((bx - white_w * 0.28) * SS, (ky0 + 8) * SS,
                 (bx + white_w * 0.28) * SS, (ky0 + 11) * SS, AMBER, 0.6)
    rect(kx0 * SS, ky0 * SS, kx1 * SS, (ky0 + 7) * SS, AMBER, 1.0)
    rect(kx0 * SS, (ky1 - 2) * SS, kx1 * SS, ky1 * SS, GOLD, 0.8)

    # Downsample and write the PNG.
    raw = bytearray()
    for y in range(H):
        raw.append(0)
        for x in range(W):
            acc = [0, 0, 0]
            for sy in range(SS):
                base = ((y * SS + sy) * SW + x * SS) * 3
                for sx in range(SS):
                    idx = base + sx * 3
                    for k in range(3):
                        acc[k] += px[idx + k]
            n = SS * SS
            raw.extend((acc[0] // n, acc[1] // n, acc[2] // n))

    def chunk(tag, data):
        return (struct.pack('>I', len(data)) + tag + data
                + struct.pack('>I', zlib.crc32(tag + data) & 0xFFFFFFFF))

    out = Path(__file__).resolve().parents[1] / 'firmware' / 'mda-vibe' / 'icon.png'
    png = (b'\x89PNG\r\n\x1a\n'
           + chunk(b'IHDR', struct.pack('>IIBBBBB', W, H, 8, 2, 0, 0, 0))
           + chunk(b'IDAT', zlib.compress(bytes(raw), 9))
           + chunk(b'IEND', b''))
    out.write_bytes(png)
    print(f'wrote {out} ({len(png)} bytes)')


if __name__ == '__main__':
    main()
