"""Generates assets/app.ico: the EasyTransfer logo (same shapes as theme::Logo).

Pure standard library: shapes are rasterized with 4x4 supersampling, every size
is stored as a PNG inside the .ico. Run: python tools/make_icon.py
"""

import struct
import zlib
from pathlib import Path

SIZES = [16, 20, 24, 32, 40, 48, 64, 128, 256]
RIM = (33, 107, 199)       # darker circle under the accent one
ACCENT = (51, 144, 236)    # #3390EC
WHITE = (255, 255, 255)
SS = 4                     # supersampling per axis


def in_triangle(px, py, a, b, c):
    def side(p1, p2):
        return (px - p2[0]) * (p1[1] - p2[1]) - (p1[0] - p2[0]) * (py - p2[1])
    d1, d2, d3 = side(a, b), side(b, c), side(c, a)
    neg = d1 < 0 or d2 < 0 or d3 < 0
    pos = d1 > 0 or d2 > 0 or d3 > 0
    return not (neg and pos)


def shapes(size):
    c = size / 2
    r = size / 2 * 0.98
    s = r / 10
    lx, rx = c - 2.6 * s, c + 2.6 * s
    w = 1.7 * s / 2

    def color_at(x, y):
        col = None
        if (x - c) ** 2 + (y - c) ** 2 <= r * r:
            col = RIM
        if (x - c) ** 2 + (y - (c - r * 0.05)) ** 2 <= (r * 0.95) ** 2:
            col = ACCENT
        if col is None:
            return None
        # Up arrow (left) and down arrow (right).
        if abs(x - lx) <= w and c - 4.2 * s <= y <= c + 4.6 * s:
            return WHITE
        if in_triangle(x, y, (lx, c - 5.6 * s), (lx - 2.6 * s, c - 2.2 * s), (lx + 2.6 * s, c - 2.2 * s)):
            return WHITE
        if abs(x - rx) <= w and c - 4.6 * s <= y <= c + 4.2 * s:
            return WHITE
        if in_triangle(x, y, (rx, c + 5.6 * s), (rx + 2.6 * s, c + 2.2 * s), (rx - 2.6 * s, c + 2.2 * s)):
            return WHITE
        return col

    return color_at


def render(size):
    color_at = shapes(size)
    rows = []
    for py in range(size):
        row = bytearray([0])  # PNG filter: none
        for px in range(size):
            acc = [0, 0, 0]
            hits = 0
            for sy in range(SS):
                for sx in range(SS):
                    col = color_at(px + (sx + 0.5) / SS, py + (sy + 0.5) / SS)
                    if col:
                        hits += 1
                        for i in range(3):
                            acc[i] += col[i]
            if hits:
                row += bytes(int(acc[i] / hits) for i in range(3)) + bytes([int(255 * hits / (SS * SS))])
            else:
                row += b"\0\0\0\0"
        rows.append(bytes(row))
    return png(size, b"".join(rows))


def png(size, raw):
    def chunk(tag, data):
        return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)
    ihdr = struct.pack(">IIBBBBB", size, size, 8, 6, 0, 0, 0)
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", ihdr) + chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b"")


def main():
    images = [(s, render(s)) for s in SIZES]
    header = struct.pack("<HHH", 0, 1, len(images))
    offset = 6 + 16 * len(images)
    entries, blobs = b"", b""
    for size, data in images:
        dim = 0 if size >= 256 else size
        entries += struct.pack("<BBBBHHII", dim, dim, 0, 0, 1, 32, len(data), offset)
        offset += len(data)
        blobs += data
    out = Path(__file__).resolve().parent.parent / "assets" / "app.ico"
    out.write_bytes(header + entries + blobs)
    (out.parent / "logo-256.png").write_bytes(images[-1][1])
    print(f"{out} ({out.stat().st_size} bytes)")


if __name__ == "__main__":
    main()
