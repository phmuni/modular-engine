#!/usr/bin/env python3
"""Writes the demo decals' pictures to examples/assets/textures/decals: hole.png, blood.png, soot.png and crack.png."""
import math
import random
import struct
import zlib
from pathlib import Path

OUT = Path(__file__).resolve().parent.parent / "examples/assets/textures/decals"
SIZE = 256


def write(name, pixel):
    rows = bytearray()
    for y in range(SIZE):
        rows.append(0)
        for x in range(SIZE):
            r, g, b, a = pixel((x + 0.5) / SIZE * 2 - 1, (y + 0.5) / SIZE * 2 - 1)
            rows += bytes(int(max(0.0, min(1.0, v)) * 255 + 0.5) for v in (r, g, b, a))

    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))

    header = struct.pack(">IIBBBBB", SIZE, SIZE, 8, 6, 0, 0, 0)
    (OUT / name).write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header) +
                             chunk(b"IDAT", zlib.compress(bytes(rows), 9)) + chunk(b"IEND", b""))


def noise(seed):
    values = [[random.Random(f"{seed},{x},{y}").random() for x in range(64)] for y in range(64)]

    def at(x, y):
        ix, iy = math.floor(x), math.floor(y)
        fx, fy = x - ix, y - iy
        fx, fy = fx * fx * (3 - 2 * fx), fy * fy * (3 - 2 * fy)
        v = lambda i, j: values[(iy + j) % 64][(ix + i) % 64]
        return (v(0, 0) * (1 - fx) + v(1, 0) * fx) * (1 - fy) + (v(0, 1) * (1 - fx) + v(1, 1) * fx) * fy

    return lambda x, y: at(x, y) * 0.6 + at(x * 2.1, y * 2.1) * 0.27 + at(x * 4.3, y * 4.3) * 0.13


def smooth(a, b, x):
    t = max(0.0, min(1.0, (x - a) / (b - a)))
    return t * t * (3 - 2 * t)


def hole():
    rough = noise("hole")

    def pixel(x, y):
        away, angle = math.hypot(x, y), math.atan2(y, x)
        wobble = rough(8 + 3 * math.cos(angle), 8 + 3 * math.sin(angle)) - 0.5
        pit = 1 - smooth(0.16, 0.24, away + wobble * 0.08)
        chip = 1 - smooth(0.38, 0.5, away + wobble * 0.5)
        soot = (1 - smooth(0.2, 0.95, away)) * 0.45
        grain = 0.5 + 0.2 * (rough(x * 14 + 30, y * 14 + 30) - 0.5)
        shade = grain * (1 - pit) + 0.02 * pit
        if chip < 0.5 and pit < 0.5:
            shade = 0.06
        return shade, shade * 0.98, shade * 0.94, max(pit, chip * 0.95, soot)

    return pixel


def blood():
    rng = random.Random(11)
    edge = noise("blood")
    drops = []
    for _ in range(42):
        angle, away = rng.random() * math.tau, 0.25 + 0.62 * rng.random() ** 0.8
        drops.append((math.cos(angle) * away, math.sin(angle) * away, 0.015 + 0.075 * rng.random() ** 2 * (1.1 - away)
                      + 0.008, angle))

    def pixel(x, y):
        away, angle = math.hypot(x, y), math.atan2(y, x)
        reach = 0.28 + 0.28 * edge(20 + 2.2 * math.cos(angle), 20 + 2.2 * math.sin(angle))
        cover = 1 - smooth(reach - 0.02, reach + 0.02, away)
        for dx, dy, size, way in drops:
            # Longer the way it flew
            along = (x - dx) * math.cos(way) + (y - dy) * math.sin(way)
            across = -(x - dx) * math.sin(way) + (y - dy) * math.cos(way)
            cover = max(cover, 1 - smooth(size * 0.75, size * 1.1, math.hypot(along * 0.5, across)))
        wet = 0.75 + 0.5 * (edge(x * 5 + 9, y * 5 + 9) - 0.5)
        return 0.42 * wet, 0.015, 0.012, cover * 0.96

    return pixel


def soot():
    cloud = noise("soot")

    def pixel(x, y):
        away, angle = math.hypot(x, y), math.atan2(y, x)
        rays = cloud(30 + 7 * math.cos(angle), 30 + 7 * math.sin(angle))
        dark = 1 - smooth(0.08, 0.62 + 0.36 * rays, away + 0.12 * (cloud(x * 6 + 9, y * 6 + 9) - 0.5))
        return 0.05, 0.045, 0.04, dark * 0.95 * (1 - smooth(0.85, 1.0, away))

    return pixel


def crack():
    rng = random.Random(5)
    lines = []

    def grow(x, y, angle, width, depth):
        while math.hypot(x, y) < 0.93 and width > 0.003:
            step = 0.05 + 0.05 * rng.random()
            nx, ny = x + math.cos(angle) * step, y + math.sin(angle) * step
            lines.append((x, y, nx, ny, width))
            x, y = nx, ny
            angle += (rng.random() - 0.5) * 0.8
            width *= 0.93
            if depth < 2 and rng.random() < 0.22:
                grow(x, y, angle + rng.choice((-1, 1)) * (0.5 + 0.5 * rng.random()), width * 0.7, depth + 1)

    for i in range(7):
        grow(0, 0, i / 7 * math.tau + rng.random() * 0.7, 0.022, 0)

    def pixel(x, y):
        cover = 0.0
        for ax, ay, bx, by, width in lines:
            dx, dy = bx - ax, by - ay
            t = max(0.0, min(1.0, ((x - ax) * dx + (y - ay) * dy) / (dx * dx + dy * dy)))
            away = math.hypot(x - ax - dx * t, y - ay - dy * t)
            if away < width + 0.012:
                cover = max(cover, 1 - smooth(width * 0.4, width + 0.012, away))
        return 0.05, 0.045, 0.04, cover * 0.95 * (1 - smooth(0.85, 1.0, math.hypot(x, y)))

    return pixel


if __name__ == "__main__":
    OUT.mkdir(parents=True, exist_ok=True)
    for name, make in (("hole", hole), ("blood", blood), ("soot", soot), ("crack", crack)):
        write(f"{name}.png", make())
        print(f"{name}.png")
