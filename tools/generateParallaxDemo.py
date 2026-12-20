#!/usr/bin/env python3
"""Writes the height map demo's files: a brick texture set and a square panel to put it on.

    examples/assets/textures/bricks/bricks_color.png   base color: bricks of slightly different reds, grey mortar
    examples/assets/textures/bricks/bricks_normal.png  tangent-space normals (OpenGL, green up) from the height
    examples/assets/textures/bricks/bricks_height.png  height: bricks white with worn edges, mortar black
    examples/assets/models/panel/panel.obj             a 4 x 4 m square facing +Z, the texture twice across it

Everything is computed here, so the files have no license attached beyond the engine's.

    python3 tools/generateParallaxDemo.py
"""

import math
import random
import struct
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent / "examples" / "assets"
TEXTURES = ROOT / "textures" / "bricks"
MODEL = ROOT / "models" / "panel" / "panel.obj"

SIZE = 512
ROWS = 8           # brick rows across the texture
BRICKS = 4         # bricks across a row
MORTAR = 0.09      # of a row's height, each side of a joint
BEVEL = 0.16       # of a row's height: how far in from a brick's edge its top is reached
PANEL = 4.0        # metres across the panel
REPEAT = 2.0       # times the texture goes across it


def write_png(path, size, channels, pixel):
    rows = bytearray()
    for y in range(size):
        rows.append(0)
        for x in range(size):
            rows += bytes(int(max(0.0, min(1.0, v)) * 255 + 0.5) for v in pixel(x, y))

    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))

    color_type = {1: 0, 3: 2, 4: 6}[channels]
    header = struct.pack(">IIBBBBB", size, size, 8, color_type, 0, 0, 0)
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header) +
                     chunk(b"IDAT", zlib.compress(bytes(rows), 9)) + chunk(b"IEND", b""))


def value_noise(seed, cells):
    values = [[random.Random(f"{seed},{x},{y}").random() for x in range(cells)] for y in range(cells)]

    def at(u, v):
        x, y = u * cells, v * cells
        ix, iy = math.floor(x), math.floor(y)
        fx, fy = x - ix, y - iy
        fx, fy = fx * fx * (3 - 2 * fx), fy * fy * (3 - 2 * fy)
        f = lambda i, j: values[(iy + j) % cells][(ix + i) % cells]
        return (f(0, 0) * (1 - fx) + f(1, 0) * fx) * (1 - fy) + (f(0, 1) * (1 - fx) + f(1, 1) * fx) * fy

    return at


GRAIN = value_noise("grain", 64)
WEAR = value_noise("wear", 16)


def brick_at(u, v):
    """Which brick (row, column) is at texture coordinates u, v (0..1, tiling), and how far inside it the point is,
    in row heights (0 on a joint)."""
    row_f = v * ROWS
    row = math.floor(row_f) % ROWS
    shift = 0.5 if row % 2 else 0.0
    col_f = u * BRICKS + shift
    col = math.floor(col_f) % BRICKS
    in_v = (row_f - math.floor(row_f))           # 0..1 across the row
    in_u = (col_f - math.floor(col_f))           # 0..1 along the brick
    aspect = ROWS / BRICKS                        # a brick is this many row heights long
    inside = min(in_v, 1 - in_v, in_u * aspect, (1 - in_u) * aspect)
    return row, col, inside


def smooth(a, b, x):
    t = max(0.0, min(1.0, (x - a) / (b - a)))
    return t * t * (3 - 2 * t)


def height(u, v):
    _, _, inside = brick_at(u, v)
    top = smooth(MORTAR, MORTAR + BEVEL, inside)
    # Worn faces: a little lower here and there, and a fine grain over everything
    return top * (0.88 + 0.12 * WEAR(u, v)) + 0.04 * (GRAIN(u, v) - 0.5)


def color(u, v):
    row, col, inside = brick_at(u, v)
    if inside < MORTAR:
        g = 0.55 + 0.1 * GRAIN(u, v)
        return g, g * 0.97, g * 0.92
    tone = random.Random(f"brick,{row},{col}").random()
    grain = GRAIN(u * 2, v * 2)
    r = 0.52 + 0.14 * tone + 0.08 * (grain - 0.5)
    return r, r * (0.42 + 0.06 * tone), r * (0.33 + 0.05 * tone)


def main():
    heights = [[height((x + 0.5) / SIZE, 1 - (y + 0.5) / SIZE) for x in range(SIZE)] for y in range(SIZE)]
    write_png(TEXTURES / "bricks_height.png", SIZE, 1, lambda x, y: (heights[y][x],))
    write_png(TEXTURES / "bricks_color.png", SIZE, 3,
              lambda x, y: color((x + 0.5) / SIZE, 1 - (y + 0.5) / SIZE))

    # Normals from the height's slope; the image's first row is the top of the texture (v = 1), so going down a row
    # is going down in v. Bumps as deep as the parallax shows them (about 5 cm on a 2 m tile).
    depth = 0.05 / (PANEL / REPEAT) * SIZE  # height 1 in texels

    def normal(x, y):
        left, right = heights[y][(x - 1) % SIZE], heights[y][(x + 1) % SIZE]
        up, down = heights[(y - 1) % SIZE][x], heights[(y + 1) % SIZE][x]
        du = (right - left) * 0.5 * depth
        dv = (up - down) * 0.5 * depth
        n = (-du, -dv, 1.0)
        length = math.sqrt(sum(c * c for c in n))
        return tuple(c / length * 0.5 + 0.5 for c in n)

    write_png(TEXTURES / "bricks_normal.png", SIZE, 3, normal)

    half = PANEL / 2
    MODEL.parent.mkdir(parents=True, exist_ok=True)
    MODEL.write_text(
        "# A 4 x 4 m square facing +Z, the texture twice across it (tools/generateParallaxDemo.py)\n"
        f"v {-half} {-half} 0\nv {half} {-half} 0\nv {half} {half} 0\nv {-half} {half} 0\n"
        f"vt 0 0\nvt {REPEAT} 0\nvt {REPEAT} {REPEAT}\nvt 0 {REPEAT}\nvn 0 0 1\n"
        "f 1/1/1 2/2/1 3/3/1\nf 1/1/1 3/3/1 4/4/1\n")
    for path in (TEXTURES / "bricks_color.png", TEXTURES / "bricks_normal.png", TEXTURES / "bricks_height.png", MODEL):
        print(path.relative_to(ROOT.parent.parent))


if __name__ == "__main__":
    main()
