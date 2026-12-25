#!/usr/bin/env python3
"""Draws the Vita's bubble and LiveArea pictures (tools/vita/sce_sys) from docs/fulldex-icon.png.

    python3 tools/vita/make_livearea.py

The results are in the repository: run it again only when the icon changes. The Vita wants PNGs of 256 colours in
exact sizes, or the package does not install. Nothing but Python is needed.
"""
import struct
import zlib
from pathlib import Path

HERE = Path(__file__).resolve().parent
BACK = (11, 15, 24)  # the game list's background


def read_png(path):
    """An 8-bit RGB or RGBA PNG, not interlaced: width, height, rows of RGBA tuples."""
    data = path.read_bytes()
    assert data[:8] == b"\x89PNG\r\n\x1a\n"
    at, idat = 8, b""
    while at < len(data):
        size, kind = struct.unpack(">I4s", data[at:at + 8])
        body = data[at + 8:at + 8 + size]
        if kind == b"IHDR":
            w, h, depth, colour, _, _, lace = struct.unpack(">IIBBBBB", body)
        elif kind == b"IDAT":
            idat += body
        at += 12 + size
    if depth != 8 or colour not in (2, 6) or lace:
        raise SystemExit(f"{path}: wanted an 8-bit RGB or RGBA PNG")
    n = 4 if colour == 6 else 3
    raw, stride, before, rows = zlib.decompress(idat), w * n, bytearray(w * n), []
    for y in range(h):
        kind = raw[y * (stride + 1)]
        line = bytearray(raw[y * (stride + 1) + 1:(y + 1) * (stride + 1)])
        for i in range(stride):
            a = line[i - n] if i >= n else 0
            b = before[i]
            c = before[i - n] if i >= n else 0
            if kind == 1:
                p = a
            elif kind == 2:
                p = b
            elif kind == 3:
                p = (a + b) // 2
            elif kind == 4:
                p = min((abs(b - c), 0, a), (abs(a - c), 1, b), (abs(a + b - 2 * c), 2, c))[2]
            else:
                p = 0
            line[i] = (line[i] + p) & 255
        before = line
        rows.append([tuple(line[x * n:x * n + 3]) + ((line[x * n + 3],) if n == 4 else (255,)) for x in range(w)])
    return w, h, rows


def scaled(icon, size):
    """The icon at size x size on BACK, each pixel the average of what it covers."""
    w, h, rows = icon
    out = []
    for y in range(size):
        y0, y1 = y * h // size, max(y * h // size + 1, (y + 1) * h // size)
        line = []
        for x in range(size):
            x0, x1 = x * w // size, max(x * w // size + 1, (x + 1) * w // size)
            total, count = [0, 0, 0], 0
            for sy in range(y0, y1):
                for r, g, b, a in rows[sy][x0:x1]:
                    for i, v in enumerate((r, g, b)):
                        total[i] += v * a + BACK[i] * (255 - a)
                    count += 255
            line.append(tuple(t // count for t in total))
        out.append(line)
    return out


def palette_of(pixels):
    """Up to 256 colours for the pixels: median cut."""
    counts = {}
    for p in pixels:
        counts[p] = counts.get(p, 0) + 1
    boxes = [list(counts)]
    while len(boxes) < 256:
        def spread(box):
            return max(max(c[i] for c in box) - min(c[i] for c in box) for i in range(3)) if len(box) > 1 else 0
        box = max(boxes, key=spread)
        if not spread(box):
            break
        axis = max(range(3), key=lambda i: max(c[i] for c in box) - min(c[i] for c in box))
        box.sort(key=lambda c: c[axis])
        boxes.remove(box)
        boxes += [box[:len(box) // 2], box[len(box) // 2:]]
    colours, index = [], {}
    for i, box in enumerate(boxes):
        n = sum(counts[c] for c in box)
        colours.append(tuple(sum(c[k] * counts[c] for c in box) // n for k in range(3)))
        index.update((c, i) for c in box)
    return colours, index


def write_png(path, rows):
    colours, index = palette_of([p for row in rows for p in row])
    raw = b"".join(b"\0" + bytes(index[p] for p in row) for row in rows)

    def chunk(kind, body):
        return struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body))
    colours += [(0, 0, 0)] * (256 - len(colours))
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", len(rows[0]), len(rows), 8, 3, 0, 0, 0))
                     + chunk(b"PLTE", bytes(v for c in colours for v in c)) + chunk(b"IDAT", zlib.compress(raw, 9))
                     + chunk(b"IEND", b""))
    print(f"{path.relative_to(HERE)}: {len(rows[0])}x{len(rows)}, {path.stat().st_size} bytes")


def on_back(icon, w, h, size, x, y):
    rows = [[BACK] * w for _ in range(h)]
    for i, line in enumerate(scaled(icon, size)):
        rows[y + i][x:x + size] = line
    return rows


def main():
    icon = read_png(HERE.parents[1] / "docs/fulldex-icon.png")
    contents = HERE / "sce_sys/livearea/contents"
    write_png(HERE / "sce_sys/icon0.png", scaled(icon, 128))
    write_png(contents / "bg.png", on_back(icon, 840, 500, 300, 40, 100))
    write_png(contents / "startup.png", on_back(icon, 280, 158, 140, 70, 9))


if __name__ == "__main__":
    main()
