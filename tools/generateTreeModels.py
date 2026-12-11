#!/usr/bin/env python3
"""Writes the trees of the open world demo, examples/assets/models/tree/{oak_a,oak_b,pine}.glb: a trunk and branches
with bark, and cards with a picture of a twig cut out of them. About 8 high, standing on the origin.

The cards' normals point out of the crown rather than off the card, so that it is lit as one round thing; each card is
there twice, facing both ways, since a double-sided one would turn the normal of its back inward.

    python3 tools/generateTreeModels.py
"""

import json
import math
import random
import struct
import zlib
from pathlib import Path

OUT = Path(__file__).resolve().parent.parent / "examples" / "assets" / "models" / "tree"
UP = (0.0, 1.0, 0.0)


def add(a, b):
    return tuple(x + y for x, y in zip(a, b))


def sub(a, b):
    return tuple(x - y for x, y in zip(a, b))


def mul(a, s):
    return tuple(x * s for x in a)


def dot(a, b):
    return sum(x * y for x, y in zip(a, b))


def cross(a, b):
    return (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0])


def unit(a):
    length = math.sqrt(dot(a, a))
    return mul(a, 1.0 / length) if length > 1e-9 else UP


def mix(a, b, t):
    return tuple(x + (y - x) * t for x, y in zip(a, b))


def around(rng):
    """A direction, any of them as likely"""
    y, a = rng.uniform(-1, 1), rng.uniform(0, 2 * math.pi)
    r = math.sqrt(1 - y * y)
    return (r * math.cos(a), y, r * math.sin(a))


# --- Pictures -----------------------------------------------------------------------------------------------------


class Picture:
    def __init__(self, width, height, color):
        self.width, self.height = width, height
        self.color = [list(color) for _ in range(width * height)]
        self.alpha = [0.0] * (width * height)  # what is not covered keeps a leaf's color, which the edges blend with

    def paint(self, x, y, color, cover):
        i = y * self.width + x
        self.color[i] = [c + (n - c) * cover for c, n in zip(self.color[i], color)]
        self.alpha[i] += (1 - self.alpha[i]) * cover

    def blade(self, base, angle, length, width, color, stem=False):
        """A leaf (or with `stem`, a stem) from `base`, in pixels, y down"""
        dx, dy = math.cos(angle), math.sin(angle)
        reach = width + 2
        ends = (base, (base[0] + dx * length, base[1] + dy * length))
        for y in range(max(int(min(e[1] for e in ends) - reach), 0), min(int(max(e[1] for e in ends) + reach) + 1, self.height)):
            for x in range(max(int(min(e[0] for e in ends) - reach), 0), min(int(max(e[0] for e in ends) + reach) + 1, self.width)):
                px, py = x + 0.5 - base[0], y + 0.5 - base[1]
                t, s = (px * dx + py * dy) / length, -px * dy + py * dx
                if not 0.0 <= t <= 1.0:
                    continue
                half = width * (1 - 0.6 * t) if stem else width * math.sin(math.pi * t ** 0.75) ** 0.85
                cover = min(max(half - abs(s) + 0.5, 0.0), 1.0)
                if cover <= 0.0:
                    continue
                shade = 1.0
                if not stem:
                    shade = (0.82 + 0.3 * t) * (1.06 if s > 0 else 0.92)
                    if abs(s) < max(width * 0.07, 0.6) and width > 4:
                        shade *= 1.18  # the rib
                self.paint(x, y, mul(color, shade), cover)

    def png(self, alpha):
        rows = bytearray()
        for y in range(self.height):
            rows.append(0)
            for x in range(self.width):
                i = y * self.width + x
                rows += bytes(min(max(int(c + 0.5), 0), 255) for c in self.color[i])
                if alpha:
                    rows.append(min(int(self.alpha[i] * 255 + 0.5), 255))

        def chunk(kind, data):
            return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))

        header = struct.pack(">IIBBBBB", self.width, self.height, 8, 6 if alpha else 2, 0, 0, 0)
        return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header) + chunk(b"IDAT", zlib.compress(bytes(rows), 9)) +
                chunk(b"IEND", b""))


STEM = (84, 66, 42)


def oak_twig(size=512):
    """A twig growing up from the middle of the bottom edge, full of leaves"""
    rng = random.Random(3)
    picture = Picture(size, size, (74, 104, 38))
    root = (size * 0.5, size - 1.0)
    leaves = []
    for angle, length in ((-90, 0.72), (-128, 0.56), (-52, 0.56), (-158, 0.40), (-22, 0.40)):
        start = (root[0], root[1] - size * 0.06 * rng.uniform(0.5, 2.5))
        a = math.radians(angle + rng.uniform(-5, 5))
        picture.blade(start, a, size * length, 4, STEM, stem=True)
        count = int(length * 22)
        for i in range(count):
            t = 0.22 + 0.78 * (i + 0.5) / count
            at = (start[0] + math.cos(a) * size * length * t, start[1] + math.sin(a) * size * length * t)
            side = 1 if i % 2 else -1
            leaves.append((at, a + side * math.radians(rng.uniform(30, 75))))
        leaves.append(((start[0] + math.cos(a) * size * length, start[1] + math.sin(a) * size * length), a))
    rng.shuffle(leaves)
    for at, a in leaves:
        tone = rng.uniform(0.72, 1.2)
        color = mul(mix((62, 96, 32), (112, 132, 48), rng.random() ** 1.5), tone)
        length = size * rng.uniform(0.13, 0.18)
        picture.blade(at, a, length, length * rng.uniform(0.24, 0.31), color)
    return picture.png(True)


def pine_twig(size=512):
    """A branch growing up from the middle of the bottom edge, with needles on its twigs"""
    rng = random.Random(5)
    picture = Picture(size, size, (38, 66, 38))
    center = size * 0.5
    twigs = [((center, size - 1.0), -90.0, size * 0.9)]
    for i in range(13):
        t = 0.08 + 0.80 * i / 12
        for side in (-1, 1):
            twigs.append(((center, size * (1 - 0.9 * t)), -90 + side * rng.uniform(48, 60),
                          size * (0.56 * (1 - t) ** 0.7 + 0.06) * rng.uniform(0.85, 1.0)))
    for start, degrees, length in twigs:
        a = math.radians(degrees)
        count = max(int(length / 4), 3)
        for i in range(count):
            t = (i + 0.5) / count
            at = (start[0] + math.cos(a) * length * t, start[1] + math.sin(a) * length * t)
            for side in (-1, 1):
                color = mul(mix((30, 58, 36), (74, 104, 56), rng.random()), rng.uniform(0.8, 1.2))
                picture.blade(at, a + side * math.radians(rng.uniform(22, 46)), size * rng.uniform(0.05, 0.075), 2.6, color)
        picture.blade(start, a, length, 3, STEM, stem=True)
    return picture.png(True)


def bark(width=128, height=256, base=(96, 76, 58)):
    """Ridges up the trunk; repeats both ways"""
    rng = random.Random(7)

    def noise(columns, rows):
        grid = [[rng.random() for _ in range(columns)] for _ in range(rows)]

        def at(u, v):
            x, y = u * columns, v * rows
            ix, iy = int(x), int(y)
            fx, fy = x - ix, y - iy
            fx, fy = fx * fx * (3 - 2 * fx), fy * fy * (3 - 2 * fy)
            g = lambda i, j: grid[(iy + j) % rows][(ix + i) % columns]
            return ((g(0, 0) * (1 - fx) + g(1, 0) * fx) * (1 - fy) + (g(0, 1) * (1 - fx) + g(1, 1) * fx) * fy)

        return at

    wide, ridge, fine, patch = noise(4, 6), noise(16, 8), noise(64, 48), noise(5, 4)
    picture = Picture(width, height, base)
    for y in range(height):
        for x in range(width):
            u, v = x / width, y / height
            crack = abs(ridge((u + 0.06 * wide(u, v)) % 1.0, v) * 2 - 1)  # dark where the ridges meet
            shade = 0.5 + 0.5 * min(crack * 2.2, 1.0) + 0.22 * (fine(u, v) - 0.5) + 0.2 * (patch(u, v) - 0.5)
            picture.color[y * width + x] = list(mul(mix(base, (104, 98, 80), patch(v, u) * 0.6), shade))
    return picture.png(False)


# --- Shapes -------------------------------------------------------------------------------------------------------


class Shape:
    """The triangles of one material"""

    def __init__(self):
        self.positions, self.normals, self.uvs, self.indices = [], [], [], []

    def vertex(self, position, normal, uv):
        self.positions.append(position)
        self.normals.append(unit(normal))
        self.uvs.append(uv)
        return len(self.positions) - 1

    def tube(self, points, radii, sides, flare=0.0):
        """A branch through `points`; `flare` widens its foot into roots"""
        rings, along = [], 0.0
        side = None
        for i, (p, r) in enumerate(zip(points, radii)):
            forward = unit(sub(points[min(i + 1, len(points) - 1)], points[max(i - 1, 0)]))
            reference = side if side else ((1, 0, 0) if abs(forward[0]) < 0.9 else (0, 0, 1))
            side = unit(sub(reference, mul(forward, dot(reference, forward))))
            other = cross(forward, side)
            if i:
                d = sub(p, points[i - 1])
                along += math.sqrt(dot(d, d))
            ring = []
            for k in range(sides + 1):
                a = 2 * math.pi * k / sides
                out = add(mul(side, math.cos(a)), mul(other, math.sin(a)))
                reach = r * (1 + (flare * (0.5 + 0.5 * math.cos(a * 4)) if i == 0 else 0.0))
                ring.append(self.vertex(add(p, mul(out, reach)), out, (k / sides * max(round(radii[0] * 6), 1), along * 0.5)))
            rings.append(ring)
        for low, high in zip(rings, rings[1:]):
            for k in range(sides):
                self.indices += [low[k], low[k + 1], high[k], low[k + 1], high[k + 1], high[k]]

    def strip(self, rows, normals):
        """A card through pairs of points from its foot to its tip, seen from both sides; a normal for each point"""
        for back in (False, True):
            ids = []
            for i, ((l, r), (nl, nr)) in enumerate(zip(rows, normals)):
                v = 1.0 - i / (len(rows) - 1)
                ids.append((self.vertex(l, nl, (0.0, v)), self.vertex(r, nr, (1.0, v))))
            for (a, b), (c, d) in zip(ids, ids[1:]):
                self.indices += [a, c, b, b, c, d] if back else [a, b, c, b, d, c]


def bent(start, direction, length, pull, steps, rng, wobble):
    points, at, heading = [start], start, unit(direction)
    for _ in range(steps):
        heading = unit(add(heading, add(mul(pull, 1.0 / steps), mul(around(rng), wobble))))
        at = add(at, mul(heading, length / steps))
        points.append(at)
    return points


def tapered(start, end, count):
    return [start + (end - start) * i / (count - 1) for i in range(count)]


def oak(seed, height, crown, lean):
    """`crown`: how far it spreads; `lean`: how much its trunk bends"""
    rng = random.Random(seed)
    wood, outer = Shape(), Shape()
    trunk = bent((0.0, -0.3, 0.0), UP, height * 0.62, (rng.uniform(-1, 1) * lean, 0.2, rng.uniform(-1, 1) * lean), 5, rng, 0.06)
    wood.tube(trunk, [0.46, 0.33, 0.28, 0.23, 0.17, 0.10], 10, flare=0.35)

    puffs = [(add(trunk[-1], (0.0, height * 0.14, 0.0)), crown * 0.56), (add(trunk[-1], (0.0, -height * 0.02, 0.0)), crown * 0.62)]
    count = 8
    for i in range(count):
        turn = 2 * math.pi * (i + rng.uniform(-0.25, 0.25)) / count * 2.0  # twice around, rising
        rise = (i + 0.5) / count
        foot = trunk[2 + min(int(rise * 3), 2)]
        out = (math.cos(turn), 0.35 + 0.9 * rise, math.sin(turn))
        length = crown * (0.92 - 0.30 * rise) * rng.uniform(0.9, 1.1)
        branch = bent(foot, out, length, (0.0, 0.4, 0.0), 3, rng, 0.14)
        wood.tube(branch, tapered(0.13 - 0.04 * rise, 0.03, len(branch)), 5)
        puffs.append((branch[-1], crown * rng.uniform(0.46, 0.56)))

    bottom, top = min(p[0][1] - p[1] for p in puffs), max(p[0][1] + p[1] for p in puffs)
    middle = (0.0, bottom + (top - bottom) * 0.35, 0.0)
    for center, radius in puffs:
        for i in range(24):
            out = around(rng)
            if out[1] < -0.35:
                out = (out[0], -out[1], out[2])  # few below
            at = add(center, mul(out, radius * 0.74))
            # As thick leaves as the sky asks for: facing out, hanging every way
            facing = unit(add(out, mul(around(rng), 0.75)))
            grow = unit(add(add(mul(around(rng), 0.9), mul(out, 0.5)), (0.0, 0.35, 0.0)))
            grow = unit(sub(grow, mul(facing, dot(grow, facing))))
            right = cross(grow, facing)
            size = radius * rng.uniform(0.78, 1.02)
            foot = sub(at, mul(grow, size * 0.5))
            rows, normals = [], []
            for t, dip in ((0.0, 0.08), (1.0, -0.06)):
                row = []
                for s in (-0.5, 0.5):
                    row.append(add(foot, add(add(mul(grow, size * t), mul(right, size * s)), mul(facing, size * dip))))
                rows.append(row)
                normals.append([unit(add(mul(unit(sub(p, center)), 0.55), mul(unit(sub(p, middle)), 0.75))) for p in row])
            outer.strip(rows, normals)
    return [("bark", wood), ("leaves", outer)]


def pine(seed, height, spread):
    rng = random.Random(seed)
    wood, outer = Shape(), Shape()
    trunk = bent((0.0, -0.3, 0.0), UP, height + 0.1, (0.05, 0.0, 0.04), 5, rng, 0.015)
    wood.tube(trunk, tapered(0.30, 0.025, len(trunk)), 9, flare=0.3)
    tiers = 17
    for tier in range(tiers):
        t = tier / (tiers - 1)
        y = height * (0.13 + 0.80 * t ** 0.92 + rng.uniform(-0.008, 0.008))
        place = y / height * 5
        k = min(int(place), 4)
        stem = mix(trunk[k], trunk[k + 1], place - k)
        stem = (stem[0], y, stem[2])
        reach = spread * ((1 - t) ** 0.85 * 0.92 + 0.11)
        count = 7 if t < 0.4 else 6 if t < 0.75 else 5
        offset = rng.uniform(0, 6.28)
        for i in range(count):
            a = offset + 2 * math.pi * (i + rng.uniform(-0.2, 0.2)) / count
            out = (math.cos(a), 0.0, math.sin(a))
            length = reach * rng.uniform(0.75, 1.2)
            rise = -0.16 + 0.95 * t + rng.uniform(-0.14, 0.14)  # drooping below, reaching up at the top
            side = (-out[2], 0.0, out[0])
            foot = add(stem, (0.0, rng.uniform(-0.2, 0.2) * (1 - t), 0.0))
            for roll in (0.5, -0.5):
                wide = add(mul(side, math.cos(roll)), mul(UP, math.sin(roll)))
                rows, normals = [], []
                for at in (0.0, 1.0):
                    lift = rise * at - 0.22 * at * at
                    p = add(foot, add(mul(out, length * at), mul(UP, length * lift)))
                    row = [sub(p, mul(wide, length * 0.42)), add(p, mul(wide, length * 0.42))]
                    rows.append(row)
                    normals.append([unit(add(mul(unit((q[0] - stem[0], 0.0, q[2] - stem[2])), 0.9), (0.0, 0.65, 0.0))) for q in row])
                outer.strip(rows, normals)
    # The tip
    for a in (0.0, math.pi / 3, 2 * math.pi / 3):
        side = mul((math.cos(a), 0.0, math.sin(a)), 0.28)
        low, high = (trunk[-1][0], height * 0.89, trunk[-1][2]), (trunk[-1][0], height * 1.04, trunk[-1][2])
        rows = [[sub(p, side), add(p, side)] for p in (low, high)]
        normals = [[unit(add(mul(s, 2.0), (0.0, 0.5, 0.0))) for s in (mul(side, -1), side)] for _ in rows]
        outer.strip(rows, normals)
    return [("bark", wood), ("needles", outer)]


# --- The file -----------------------------------------------------------------------------------------------------


def write(name, parts, materials, pictures):
    data, views, accessors, primitives = bytearray(), [], [], []

    def view(content, target=None):
        while len(data) % 4:
            data.append(0)
        views.append({"buffer": 0, "byteOffset": len(data), "byteLength": len(content)})
        if target:
            views[-1]["target"] = target
        data.extend(content)
        return len(views) - 1

    def accessor(values, kind, component, code, target):
        flat = [x for v in values for x in v] if kind != "SCALAR" else values
        entry = {"bufferView": view(struct.pack("<%d%s" % (len(flat), code), *flat), target), "componentType": component,
                 "count": len(values), "type": kind}
        if kind == "VEC3":
            entry["min"] = [min(v[i] for v in values) for i in range(3)]
            entry["max"] = [max(v[i] for v in values) for i in range(3)]
        accessors.append(entry)
        return len(accessors) - 1

    order = [material["name"] for material in materials]
    triangles = 0
    for material, shape in parts:
        triangles += len(shape.indices) // 3
        primitives.append({
            "attributes": {"POSITION": accessor(shape.positions, "VEC3", 5126, "f", 34962),
                           "NORMAL": accessor(shape.normals, "VEC3", 5126, "f", 34962),
                           "TEXCOORD_0": accessor(shape.uvs, "VEC2", 5126, "f", 34962)},
            "indices": accessor(shape.indices, "SCALAR", 5123, "H", 34963), "material": order.index(material)})
    document = {
        "asset": {"version": "2.0", "generator": "modular-engine tools/generateTreeModels.py"},
        "scene": 0, "scenes": [{"nodes": [0]}], "nodes": [{"name": name, "mesh": 0}],
        "meshes": [{"name": name, "primitives": primitives}], "materials": materials,
        "textures": [{"source": i} for i in range(len(pictures))],
        "images": [{"mimeType": "image/png", "bufferView": view(picture)} for picture in pictures],
        "accessors": accessors, "bufferViews": views, "buffers": [{"byteLength": 0}],
    }
    while len(data) % 4:
        data.append(0)
    document["buffers"][0]["byteLength"] = len(data)
    text = json.dumps(document, separators=(",", ":")).encode()
    text += b" " * (-len(text) % 4)
    OUT.mkdir(parents=True, exist_ok=True)
    with open(OUT / (name + ".glb"), "wb") as file:
        file.write(struct.pack("<III", 0x46546C67, 2, 12 + 8 + len(text) + 8 + len(data)))
        file.write(struct.pack("<II", len(text), 0x4E4F534A) + text)
        file.write(struct.pack("<II", len(data), 0x004E4942) + data)
    print("%s: %d triangles, %d KB" % (name, triangles, (OUT / (name + ".glb")).stat().st_size // 1024))


def material(name, texture, cut=False):
    result = {"name": name, "pbrMetallicRoughness": {"metallicFactor": 0.0, "roughnessFactor": 0.95,
                                                     "baseColorTexture": {"index": texture}}}
    if cut:
        result.update({"alphaMode": "MASK", "alphaCutoff": 0.35})
    return result


def main():
    trunk = bark()
    twig = oak_twig()
    oaks = [material("bark", 0), material("leaves", 1, cut=True)]
    write("oak_a", oak(11, 7.6, 2.5, 0.25), oaks, [trunk, twig])
    write("oak_b", oak(29, 8.4, 2.2, 0.5), oaks, [trunk, twig])
    write("pine", pine(4, 9.5, 2.3), [material("bark", 0), material("needles", 1, cut=True)],
          [bark(base=(88, 64, 50)), pine_twig()])


if __name__ == "__main__":
    main()
