#!/usr/bin/env python3
"""Makes the scale test level: a level the size of a few interconnected areas of an action RPG, to measure the engine
with (tools/scale_level/measure.py). It is original, made of procedural meshes and textures, and nothing of it is
committed: everything goes to examples/assets/games/scale_test/ (ignored by git), a project of its own that plays the
knight of examples/assets/games/knight.

  burg        120 x 120 units under the sun: a walled yard with nine two-storey buildings
  catacombs   100 x 100 units, 8 below: 25 rooms lit by baked and mixed torches
  cathedral    80 x 100 units, 16 high: columns, pews and the boss
  links       the stairs and the bridge that join them in a loop (always loaded)

Three scenes are made of them: scale.json streams the areas by distance, all.json keeps them all loaded (the worst case,
and what the lighting is baked in), and empty.json is the links alone. The same seed makes the same level.

  python3 tools/scale_level/generate.py [--texture-size 2048]
Standard library and a C compiler (cc) only.
"""
import argparse
import json
import math
import os
import random
import subprocess
from concurrent.futures import ThreadPoolExecutor

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
OUT = os.path.join(ROOT, "examples", "assets", "games", "scale_test")
GAME = "games/scale_test"
KNIGHT = "../assets/models/knight/knight.glb"
TILE = 2.0  # units a texture covers

random.seed(7)


# ------------------------------------------------------------------------------------------------ meshes

class Mesh:
    def __init__(self):
        self.positions, self.uvs, self.normals, self.faces = [], [], [], []

    def vertex(self, p, uv, n):
        self.positions.append(p)
        self.uvs.append(uv)
        self.normals.append(n)
        return len(self.positions)

    def quad(self, a, b, c, d):  # counterclockwise seen from outside
        self.faces += [(a, b, c), (a, c, d)]

    def grid(self, origin, u, v, nu, nv, relief=0.0, seed=0):
        """A rectangle from `origin` along u and v, pushed out along u x v by a smooth noise that is 0 at its edges."""
        rng = random.Random(seed)
        waves = [(rng.uniform(1, 5), rng.uniform(1, 5), rng.uniform(0, 6.28), rng.uniform(0.3, 1)) for _ in range(6)]
        lu, lv = math.dist((0, 0, 0), u), math.dist((0, 0, 0), v)
        normal = cross(u, v)
        length = math.dist((0, 0, 0), normal)
        normal = [c / length for c in normal]

        def push(s, t):
            edge = min(1.0, 6 * min(s, 1 - s, t, 1 - t))
            return relief * edge * sum(w * math.sin(a * s * 6 + b * t * 6 + c) for a, b, c, w in waves) / 3

        ids = []
        for j in range(nv + 1):
            row = []
            for i in range(nu + 1):
                s, t = i / nu, j / nv
                h = push(s, t)
                e = 0.01
                ds = (push(min(s + e, 1), t) - push(max(s - e, 0), t)) / (2 * e * lu) if relief else 0
                dt = (push(s, min(t + e, 1)) - push(s, max(t - e, 0))) / (2 * e * lv) if relief else 0
                n = [normal[k] - ds * u[k] / lu - dt * v[k] / lv for k in range(3)]
                l = math.dist((0, 0, 0), n)
                row.append(self.vertex([origin[k] + u[k] * s + v[k] * t + normal[k] * h for k in range(3)],
                                       (s * lu / TILE, t * lv / TILE), [c / l for c in n]))
            ids.append(row)
        for j in range(nv):
            for i in range(nu):
                self.quad(ids[j][i], ids[j][i + 1], ids[j + 1][i + 1], ids[j + 1][i])

    def box(self, lo, hi, detail=1, relief=0.0, seed=0):
        x0, y0, z0 = lo
        x1, y1, z1 = hi
        w, h, d = x1 - x0, y1 - y0, z1 - z0

        def count(length):
            return max(1, round(length * detail)) if detail else 1
        for k, (o, u, v) in enumerate((((x0, y0, z1), (w, 0, 0), (0, h, 0)), ((x1, y0, z0), (-w, 0, 0), (0, h, 0)),
                                       ((x1, y0, z1), (0, 0, -d), (0, h, 0)), ((x0, y0, z0), (0, 0, d), (0, h, 0)),
                                       ((x0, y1, z1), (w, 0, 0), (0, 0, -d)), ((x0, y0, z0), (w, 0, 0), (0, 0, d)))):
            lu, lv = math.dist((0, 0, 0), u), math.dist((0, 0, 0), v)
            big = min(lu, lv) > 1
            self.grid(o, u, v, count(lu) if big else 1, count(lv) if big else 1, relief if big else 0, seed + k)

    def lathe(self, profile, sides, wobble=0.0, seed=0, flutes=0):
        """Turns a profile of (radius, height), bottom first, around y."""
        rng = random.Random(seed)
        waves = [(rng.randint(1, 5), rng.uniform(1, 4), rng.uniform(0, 6.28)) for _ in range(5)]

        def radius(r, h, a):
            r *= 1 + (wobble * sum(math.sin(k * a + m * h + p) for k, m, p in waves) / 3)
            return r * (1 - 0.06 * (0.5 + 0.5 * math.cos(flutes * a))) if flutes else r
        along = 0.0
        ids = []
        for j, (r, h) in enumerate(profile):
            if j:
                along += math.dist(profile[j - 1], profile[j])
            r0, h0 = profile[max(j - 1, 0)]
            r1, h1 = profile[min(j + 1, len(profile) - 1)]
            out, up = h1 - h0, r0 - r1
            l = math.hypot(out, up) or 1
            row = []
            for i in range(sides + 1):
                a = 2 * math.pi * i / sides
                rr = radius(r, h, a)
                row.append(self.vertex((math.cos(a) * rr, h, -math.sin(a) * rr),
                                       (i / sides * max(1, round(2 * math.pi * max(p[0] for p in profile) / TILE)),
                                        along / TILE),
                                       (math.cos(a) * out / l, up / l, -math.sin(a) * out / l)))
            ids.append(row)
        for j in range(len(profile) - 1):
            for i in range(sides):
                self.quad(ids[j][i], ids[j][i + 1], ids[j + 1][i + 1], ids[j + 1][i])

    def write(self, name):
        with open(os.path.join(OUT, "models", name + ".obj"), "w") as f:
            for p in self.positions:
                f.write("v %.4f %.4f %.4f\n" % tuple(p))
            for t in self.uvs:
                f.write("vt %.4f %.4f\n" % tuple(t))
            for n in self.normals:
                f.write("vn %.4f %.4f %.4f\n" % tuple(n))
            for a, b, c in self.faces:
                f.write(f"f {a}/{a}/{a} {b}/{b}/{b} {c}/{c}/{c}\n")
        TRIANGLES[name] = len(self.faces)


TRIANGLES = {}


def cross(a, b):
    return [a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]]


def rounded(points, steps):
    """A profile through `points` with smooth curves between them (Catmull-Rom)."""
    result = []
    for i in range(len(points) - 1):
        p = [points[max(i - 1, 0)], points[i], points[i + 1], points[min(i + 2, len(points) - 1)]]
        for s in range(steps):
            t = s / steps
            result.append(tuple(max(0.001 if k == 0 else -99, 0.5 * (2 * p[1][k] + (p[2][k] - p[0][k]) * t
                          + (2 * p[0][k] - 5 * p[1][k] + 4 * p[2][k] - p[3][k]) * t * t
                          + (3 * p[1][k] - p[0][k] - 3 * p[2][k] + p[3][k]) * t ** 3)) for k in range(2)))
    return result + [points[-1]]


def make_meshes():
    for i in range(3):
        m = Mesh()
        m.box((-2, 0, -0.3), (2, 4, 0.3), 4, 0.05, i * 10)
        m.write(f"wall_{i}")
    m = Mesh()
    m.box((-4, -0.4, -4), (4, 0, 4), 0)
    m.write("floor")
    m = Mesh()  # over a doorway: what is left of a wall segment above an arch
    for i in range(16):
        a0, a1 = math.pi * i / 16, math.pi * (i + 1) / 16
        x0, x1 = -1.8 * math.cos(a0), -1.8 * math.cos(a1)
        y0, y1 = 2.4 + 1.2 * math.sin(a0), 2.4 + 1.2 * math.sin(a1)
        for z, side in ((0.3, 1), (-0.3, -1)):
            ring = [(x0, y0, z), (x1, y1, z), (x1, 4, z), (x0, 4, z)]
            ids = [m.vertex(p, (p[0] / TILE, p[1] / TILE), (0, 0, side)) for p in (ring if side > 0 else ring[::-1])]
            m.quad(*ids)
        n = (-math.cos((a0 + a1) / 2) * -1, -math.sin((a0 + a1) / 2), 0)
        ids = [m.vertex(p, ((x0 if k in (0, 1) else x1) / TILE, p[2] / TILE), n)
               for k, p in enumerate(((x0, y0, 0.3), (x0, y0, -0.3), (x1, y1, -0.3), (x1, y1, 0.3)))]
        m.quad(*ids)
    m.box((-2, 0, -0.3), (-1.8, 4, 0.3), 0)
    m.box((1.8, 0, -0.3), (2, 4, 0.3), 0)
    m.write("arch")
    m = Mesh()
    for i in range(3):
        m.box((-2 + i * 1.6, 0, -0.3), (-1.2 + i * 1.6, 1, 0.3), 4)
    m.write("battlement")
    m = Mesh()
    base = [(0.9, 0), (0.9, 0.4), (0.7, 0.5), (0.75, 0.7), (0.6, 0.8)]
    top = [(0.6, 15.0), (0.7, 15.2), (0.65, 15.3), (1.0, 15.8), (1.0, 16)]
    m.lathe(base + [(0.6 - 0.05 * i / 12, 0.8 + 14.2 * i / 12) for i in range(1, 12)] + top, 48, flutes=16)
    m.write("column_tall")
    m = Mesh()
    m.lathe([(0.6, 0), (0.6, 0.3), (0.45, 0.4)] + [(0.42, 0.4 + 3.2 * i / 8) for i in range(9)] + [(0.6, 3.8), (0.6, 4)], 32,
            flutes=12)
    m.write("column")
    for i in range(3):
        m = Mesh()
        m.lathe(rounded([(0.001, 0), (0.28, 0.01), (0.33, 0.25), (0.36, 0.5), (0.33, 0.8), (0.29, 1.0), (0.001, 1.0)], 5), 32,
                0.01, i)
        m.write(f"barrel_{i}")
        m = Mesh()
        m.lathe(rounded([(0.001, 0), (0.18, 0.0), (0.32, 0.25), (0.26, 0.5), (0.12, 0.62), (0.18, 0.72), (0.14, 0.7),
                         (0.001, 0.4)], 5), 28, 0.02, i + 5)
        m.write(f"pot_{i}")
        m = Mesh()
        m.lathe([(max(math.sin(math.pi * k / 20) * 0.8, 0.001), 0.5 - 0.55 * math.cos(math.pi * k / 20)) for k in range(21)], 32,
                0.18, i + 20)
        m.write(f"rock_{i}")
        m = Mesh()  # a robed figure on a plinth
        m.box((-0.6, 0, -0.6), (0.6, 0.7, 0.6), 4)
        m.lathe(rounded([(0.5, 0.7), (0.42, 1.2), (0.3, 1.9), (0.42, 2.4), (0.36, 2.65), (0.12, 2.75), (0.13, 2.82), (0.2, 3.0),
                         (0.17, 3.2), (0.001, 3.3)], 9), 64, 0.07, i + 40)
        m.write(f"statue_{i}")
    m = Mesh()
    m.box((-0.45, 0, -0.45), (0.45, 0.9, 0.45), 0)
    for x in (-0.48, 0.36):
        for z in (-0.48, 0.36):
            m.box((x, 0, z), (x + 0.12, 0.94, z + 0.12), 0)
    for y in (0.0, 0.8):
        m.box((-0.5, y, -0.5), (0.5, y + 0.12, 0.5), 0)
    m.write("crate")
    m = Mesh()
    m.box((-0.5, 0, -1.1), (0.5, 0.6, 1.1), 4, 0.02)
    m.box((-0.58, 0.6, -1.2), (0.58, 0.75, 1.2), 4, 0.02, 9)
    m.write("coffin")
    m = Mesh()
    m.box((-1.5, 0.4, -0.25), (1.5, 0.48, 0.25), 3)
    m.box((-1.5, 0.48, 0.2), (1.5, 1.0, 0.27), 3)
    for x in (-1.5, -0.04, 1.42):
        m.box((x, 0, -0.25), (x + 0.08, 0.4, 0.25), 0)
    m.write("pew")
    m = Mesh()
    m.lathe(rounded([(0.3, 0), (0.08, 0.1), (0.06, 0.9), (0.1, 1.0), (0.32, 1.2), (0.36, 1.25), (0.28, 1.2), (0.001, 1.1)], 4), 24)
    m.write("brazier")
    m = Mesh()
    m.box((-3, -0.25, -0.4), (3, 0, 0.4), 0)
    m.write("step")


# ------------------------------------------------------------------------------------------------ materials

SETS = {  # name: (kind, color): the texture sets each area has for itself, as levels do
    "burg": {"wall_a": (0, (.62, .58, .50)), "wall_b": (0, (.55, .50, .44)), "wall_c": (0, (.66, .60, .48)),
             "ground": (1, (.50, .48, .42)), "roof": (3, (.42, .26, .20)), "stone": (2, (.58, .56, .52)),
             "wood": (3, (.46, .33, .22)), "clay": (2, (.60, .38, .27))},
    "catacombs": {"wall_a": (0, (.40, .40, .38)), "wall_b": (0, (.36, .38, .34)), "wall_c": (0, (.44, .41, .36)),
                  "ground": (1, (.34, .34, .33)), "roof": (0, (.32, .32, .31)), "stone": (2, (.46, .46, .43)),
                  "wood": (3, (.32, .24, .18)), "clay": (2, (.42, .34, .28))},
    "cathedral": {"wall_a": (0, (.70, .68, .63)), "wall_b": (0, (.64, .63, .61)), "wall_c": (0, (.72, .67, .58)),
                  "ground": (1, (.56, .54, .52)), "roof": (3, (.36, .30, .26)), "stone": (2, (.74, .72, .68)),
                  "wood": (3, (.38, .24, .15)), "clay": (2, (.62, .56, .44))},
}


def make_materials(size):
    tool = os.path.join(OUT, "textures", "make")
    subprocess.run(["cc", "-O3", "-I", os.path.join(ROOT, "external", "stb_image"), os.path.join(HERE, "textures.c"),
                    "-o", tool, "-lm"], check=True)
    jobs, seed = [], 1
    for area, sets in SETS.items():
        for name, (kind, color) in sets.items():
            full = f"{area}_{name}"
            jobs.append([tool, os.path.join(OUT, "textures"), str(size), full, str(kind), str(seed), *map(str, color)])
            seed += 100
            base = f"{GAME}/textures/{full}"
            with open(os.path.join(OUT, "materials", full + ".mat.json"), "w") as f:
                json.dump({"format": "keep-material", "version": 1, "color": [1, 1, 1, 1],
                           "textures": {"diffuse": base + "_color.jpg", "normal": base + "_normal.jpg",
                                        "metallicRoughness": base + "_orm.jpg", "occlusion": base + "_orm.jpg"},
                           "metallic": 1, "roughness": 1}, f, indent=2)
    with ThreadPoolExecutor(6) as pool:
        for done in pool.map(lambda job: subprocess.run(job), jobs):
            done.check_returncode()
    os.remove(tool)


# ------------------------------------------------------------------------------------------------ scenes

class Area:
    def __init__(self, name, sets):
        self.name, self.sets, self.entities, self.count = name, sets, [], 0

    def add(self, name, components):
        self.entities.append({"name": name, "components": components})
        return len(self.entities) - 1

    def model(self, mesh, material, position, yaw=0.0, scale=(1, 1, 1), body="box", lightmap=1.0):
        self.count += 1
        components = {
            "Transform": {"position": [round(c, 3) for c in position], "rotation": [0, round(yaw, 2), 0], "scale": list(scale)},
            "Model": {"path": f"../assets/{GAME}/models/{mesh}.obj", "lightmapScale": lightmap,
                      "parts": [{"part": 0, "material": f"{GAME}/materials/{self.sets}_{material}.mat.json"}]}}
        if body:
            components["RigidBody"] = {"type": "static", "shape": body}
        return self.add(f"{self.name} {mesh} {self.count}", components)

    def wall_line(self, start, end, y, storeys, gaps=(), arches=True, battlements=False):
        """4-unit segments from start to end (x, z); gaps: distances of the segments left out for a way through."""
        length = math.dist(start, end)
        dx, dz = (end[0] - start[0]) / length, (end[1] - start[1]) / length
        yaw = math.degrees(math.atan2(-dz, dx))
        for i in range(round(length / 4)):
            at = i * 4 + 2
            x, z = start[0] + dx * at, start[1] + dz * at
            for storey in range(storeys):
                if storey == 0 and any(abs(at - g) < 0.5 for g in gaps):
                    if arches and not any(0.5 < abs(at - g) < 4.5 for g in gaps):  # two in a row are one wide gate
                        self.model("arch", "wall_a", (x, y, z), yaw, body="mesh")
                else:
                    self.model(f"wall_{random.randrange(3)}", random.choice(("wall_a", "wall_b", "wall_c")), (x, y + storey * 4, z), yaw)
            if battlements:
                self.model("battlement", "wall_a", (x, y + storeys * 4, z), yaw)

    def floor(self, lo, hi, y, material="ground", body="box"):
        nx, nz = round((hi[0] - lo[0]) / 8 + 0.49), round((hi[1] - lo[1]) / 8 + 0.49)
        sx, sz = (hi[0] - lo[0]) / nx / 8, (hi[1] - lo[1]) / nz / 8
        for i in range(nx):
            for j in range(nz):
                self.model("floor", material, (lo[0] + (i + 0.5) * sx * 8, y, lo[1] + (j + 0.5) * sz * 8), 0, (sx, 1, sz), body)

    def prop(self, x, z, y, kinds):
        mesh, material = random.choice(kinds)
        s = random.uniform(0.8, 1.25)
        self.model(mesh, material, (x, y, z), random.uniform(0, 360), (s, s, s), "convexHull", 0.0)  # lit by the probes

    def light(self, position, color, intensity, reach, mode, shadows=False, flicker=False):
        light = {"type": "point", "color": color, "intensity": intensity, "range": reach, "mode": mode, "castShadows": shadows,
                 "shadowRange": reach}
        if flicker:
            light["flicker"] = "torch"
        self.add(f"{self.name} light {len(self.entities)}", {"Transform": {"position": list(position)}, "Light": light})

    def baked(self, center, size, spacing, texels):
        folder = f"../examples/assets/{GAME}/lighting/"
        self.add(f"{self.name} lightmap", {"Lightmap": {"texelsPerUnit": texels, "samples": 128, "bounces": 3,
                                                       "bakedPath": folder + self.name + ".lightmap"}})
        self.add(f"{self.name} probes", {"Transform": {"position": list(center)},
                                         "LightProbeVolume": {"size": list(size), "spacing": spacing, "blendDistance": 1,
                                                              "bakedPath": folder + self.name + ".lightprobes"}})

    def cubemap(self, position, size, blend=1.0):
        name = f"{self.name} cubemap {sum('Cubemap' in e['components'] for e in self.entities)}"  # its file's name too
        self.add(name, {"Transform": {"position": list(position)}, "Cubemap": {
            "size": list(size), "blendDistance": blend, "bakedPath": f"{GAME}/probes/{name.replace(' ', '_')}.probe"}})

    def enemy(self, name, x, z, y, points, tint, boss=False):
        k = 2.0 if boss else 1.0
        for i, (px, pz) in enumerate(points):
            self.add(f"{name} point {i}", {"Transform": {"position": [px, y, pz]}})
        properties = {"tint": tint}
        values = {"patrol": ", ".join(f"{name} point {i}" for i in range(len(points)))}
        if boss:
            properties.update(hitsToDie=40, attackDamage=40)
            values.update(attackRange=2.6, sightRange=30, chaseSpeed=3.0)
        height = 1.8 * k
        body = self.add(name, {
            "Hurtboxes": {"scale": 1.0}, "Transform": {"position": [x, y + height / 2 + 0.05, z]},
            "CharacterController": {"radius": 0.35 * k, "height": height},
            "NavAgent": {"maxSpeed": 3.0 if boss else 2.4, "stoppingDistance": 0.4}, "Tags": ["enemy"],
            "Behavior": {"path": "games/knight/ai/enemy.behavior.json", "values": values},
            "Script": {"path": "games/knight/scripts/enemy_knight.lua", "properties": properties}})
        s = [0.8 * k] * 3
        model = self.add(name + " Model", {
            "Transform": {"position": [x, y + 0.05, z], "rotation": [0, 180, 0], "scale": s}, "Model": {"path": KNIGHT},
            "Parent": {"parent": body, "local": {"position": [0, -0.9 * k, 0], "rotation": [0, 180, 0], "scale": s}},
            "AnimationStateMachine": {"path": "games/knight/animators/knight.json"}})
        self.add(name + " Sword", {"Transform": {}, "Hitbox": {"start": [0, 0.43, 0], "tip": [0, 1.4, 0], "radius": 0.3},
                                   "Parent": {"parent": model, "bone": "handslot.r", "local": {}}})

    def write(self):
        write_scene(self.name, {"kind": "area", "entities": self.entities})


def write_scene(name, data):
    with open(os.path.join(OUT, "scenes", name + ".json"), "w") as f:
        json.dump({"format": "keep-scene", "version": 4, **data}, f, indent=1)


TORCH, CANDLE = [1.0, 0.62, 0.30], [1.0, 0.80, 0.55]


def burg():
    a = Area("burg", "burg")
    a.floor((-60, -60), (60, 60), 0)
    a.wall_line((-60, -60), (60, -60), 0, 2, battlements=True)
    a.wall_line((-60, 60), (60, 60), 0, 2, gaps=(90,), battlements=True)
    a.wall_line((-60, -60), (-60, 60), 0, 2, battlements=True)
    a.wall_line((60, -60), (60, 60), 0, 2, gaps=(58, 62), battlements=True)
    houses = [(-40, -40), (-40, -12), (-40, 16), (-40, 44), (-16, -40), (16, -40), (42, -40), (-16, -14), (34, 28)]
    for n, (x, z) in enumerate(houses):
        for side, (p, q) in enumerate((((-8, -8), (8, -8)), ((8, -8), (8, 8)), ((8, 8), (-8, 8)), ((-8, 8), (-8, -8)))):
            a.wall_line((x + p[0], z + p[1]), (x + q[0], z + q[1]), 0, 2, gaps=(6,) if side in (n % 4, (n + 2) % 4) else ())
        for y in (4.0, 8.0):
            a.floor((x - 8.3, z - 8.3), (x + 8.3, z + 8.3), y + 0.4, "roof")
        for _ in range(8):
            a.prop(x + random.uniform(-6.5, 6.5), z + random.uniform(-6.5, 6.5), 0, PROPS)
    placed = 0
    while placed < 260:
        x, z = random.uniform(-57, 57), random.uniform(-57, 57)
        if any(abs(x - hx) < 9.5 and abs(z - hz) < 9.5 for hx, hz in houses) or near_route(x, z, 3.0):
            continue
        a.prop(x, z, 0, PROPS + [("rock_0", "stone"), ("rock_1", "stone"), ("statue_0", "stone"), ("statue_2", "stone")])
        placed += 1
    for x, z in ((-6, 40), (6, 20), (-6, 6), (20, -6), (50, 6), (24, 48)):
        a.model("brazier", "stone", (x, 0, z), lightmap=0)
        a.light((x, 1.7, z), TORCH, 25.0, 12, "mixed", shadows=x in (-6, 20))
    for n, (x, z) in enumerate(((0, 25), (8, 5), (-8, -25), (25, 5), (45, -8), (20, 45), (-25, 30), (50, 40))):
        a.enemy(f"Burg guard {n}", x, z, 0, [(x, z), (x + 4, z + 3), (x - 3, z + 4)], TINTS[n % 3])
    a.baked((0, 5, 0), (120, 11, 120), 4, 3)
    a.cubemap((0, 3, 20), (170, 30, 170))
    for x, z in houses[:7]:  # indoors, a capture of its own (its box goes a little into the walls, not past them)
        a.cubemap((x, 2, z), (16.4, 5, 16.4), 0.3)
    for x, z in houses:
        a.light((x, 3.0, z), CANDLE, 70.0, 14, "baked")
    return a


def catacombs():
    a, y = Area("catacombs", "catacombs"), -8.0
    a.floor((90, -50), (190, 50), y)
    a.floor((90, -50), (190, 50), y + 4.4, "roof")
    middles = (10, 30, 50, 70, 90)
    for i in range(6):
        at = 90 + i * 20
        a.wall_line((at, -50), (at, 50), y, 1, gaps=middles if 0 < i < 5 else (50,) if i == 0 else ())
        at = -50 + i * 20
        a.wall_line((90, at), (190, at), y, 1, gaps=middles if 0 < i < 5 else (50,) if i == 5 else ())
    for i in range(5):
        for j in range(5):
            x, z = 100 + i * 20, -40 + j * 20
            for sx, sz in ((-5, -5), (5, -5), (5, 5), (-5, 5)):
                a.model("column", "stone", (x + sx, y, z + sz))
            for _ in range(11):
                px, pz = x + random.uniform(-9, 9), z + random.uniform(-9, 9)
                if abs(px - x) > 3 and abs(pz - z) > 3 and min(math.hypot(abs(px - x) - 5, abs(pz - z) - 5), 9) > 1.2:
                    a.prop(px, pz, y, PROPS + [("coffin", "stone"), ("coffin", "stone"), ("statue_1", "stone")])
            mixed = (i, j) in ((0, 2), (1, 2), (1, 3), (2, 3), (2, 4), (3, 3))
            a.light((x + 4, y + 2.6, z + 4), TORCH, 110.0, 16, "mixed" if mixed else "baked", shadows=mixed, flicker=mixed)
            a.light((x - 7, y + 2.6, z - 7), TORCH, 70.0, 14, "baked")
    for n, (x, z) in enumerate(((103, 3), (120, 4), (123, 17), (140, 23), (143, 37), (160, 20), (120, 40))):
        a.enemy(f"Crypt guard {n}", x, z, y, [(x, z), (x - 3, z - 2), (x - 2, z + 1)], TINTS[n % 3])
    a.baked((140, y + 2.2, 0), (100, 4.6, 100), 2.5, 4)
    for x in (120, 160):  # past the walls, the floor and the ceiling: at its faces a box fades into the sky
        a.cubemap((x, y + 2, -10), (64, 9, 124))
    return a


def cathedral():
    a = Area("cathedral", "cathedral")
    a.floor((100, 80), (180, 180), 0)
    a.floor((100, 80), (180, 180), 16.4, "roof")
    a.wall_line((100, 80), (180, 80), 0, 4, gaps=(38, 42))
    a.wall_line((100, 180), (180, 180), 0, 4)
    for x in (100, 180):
        a.wall_line((x, 80), (x, 180), 0, 2, gaps=(18, 22) if x == 100 else ())
        for i in range(25):  # the upper half has tall windows: the sun comes in between the piers
            if i % 3:
                for y in (8, 12):
                    a.model(f"wall_{i % 3}", "wall_a", (x, y, 82 + i * 4), 90)
    for i in range(11):
        for x in (116, 128, 152, 164):
            a.model("column_tall", "stone", (x, 0, 88 + i * 8))
    for row in range(16):
        for x in (131, 134.5, 145.5, 149):
            a.model("pew", "wood", (x, 0, 96 + row * 2.2), 0, body="box", lightmap=0)
        for x in (107, 173):
            a.model(f"statue_{row % 3}", "stone", (x, 0, 86 + row * 5.8), 90 if x < 140 else 270, body="convexHull", lightmap=0)
    for _ in range(170):
        x, z = random.choice((random.uniform(101.5, 114), random.uniform(166, 178.5))), random.uniform(106, 178)
        a.prop(x, z, 0, PROPS)
    for i in range(10):
        for x in (122, 158):
            a.light((x, 4.5, 88 + i * 9), CANDLE, 130.0, 20, "baked")
        a.light((140, 6.5, 88 + i * 9), CANDLE, 160.0, 24, "baked")  # chandeliers over the aisle
    for x, z in ((128, 150), (152, 150), (128, 172), (152, 172)):
        a.model("brazier", "clay", (x + 2, 0, z), lightmap=0)
        a.light((x + 2, 1.8, z), TORCH, 90.0, 18, "mixed", shadows=True)
    for n, (x, z) in enumerate(((135, 90), (146, 92), (112, 100), (138, 140), (144, 140))):
        a.enemy(f"Choir guard {n}", x, z, 0, [(x, z), (x + 2, z + 2), (x - 2, z + 2)], TINTS[n % 3])
    a.enemy("Boss", 140, 168, 0, [(140, 168), (136, 164)], [0.25, 0.2, 0.3], boss=True)
    a.baked((140, 8, 130), (80, 16.4, 100), 4, 3)
    for z in (108, 158):
        a.cubemap((140, 7, z), (90, 28, 70))
    return a


def links():
    a = Area("links", "burg")
    a.floor((58, -6), (64, 6), 0)
    for i in range(32):  # down to the catacombs, along x, and up to the cathedral, along z
        a.model("step", "stone", (64.4 + i * 0.8, -0.25 * (i + 1), 0), 90)
        a.model("step", "stone", (140, -8 + 0.25 * (i + 1), 52.4 + i * 0.8), 0)
    a.floor((78, -4), (90, 4), -8, "stone")
    a.floor((136, 44), (144, 52), -8.02, "stone")
    a.floor((136, 78), (144, 80), 0, "stone")
    a.wall_line((60, -4), (90 - 2, -4), -8, 3)
    a.wall_line((60, 4), (90 - 2, 4), -8, 3)
    a.wall_line((136, 50), (136, 80 - 2), -8, 3)
    a.wall_line((144, 50), (144, 80 - 2), -8, 3)
    a.floor((26, 96), (100, 104), 0, "stone")  # the bridge back
    a.floor((26, 60), (34, 96), 0, "stone")
    for i in range(18):
        for z in (96.3, 103.7):
            if not (z < 100 and i < 2):
                a.model("battlement", "wall_a", (28 + i * 4, 0, z))
    return a


PROPS = [("barrel_0", "wood"), ("barrel_1", "wood"), ("barrel_2", "wood"), ("crate", "wood"), ("crate", "wood"),
         ("pot_0", "clay"), ("pot_1", "clay"), ("pot_2", "clay"), ("rock_2", "stone")]
TINTS = [[.55, .85, .5], [1, .45, .4], [.5, .65, 1]]
ROUTE = [(0, 50), (0, 0), (60, 0)], [(30, 60), (30, 50), (0, 50)]


def near_route(x, z, margin):
    for line in ROUTE:
        for (ax, az), (bx, bz) in zip(line, line[1:]):
            t = max(0, min(1, ((x - ax) * (bx - ax) + (z - az) * (bz - az)) / ((bx - ax) ** 2 + (bz - az) ** 2)))
            if math.hypot(x - ax - t * (bx - ax), z - az - t * (bz - az)) < margin:
                return True
    return False


BOUNDS = {"burg": ((-60, -1, -60), (60, 10, 60)), "catacombs": ((90, -9, -50), (190, -3, 50)),
          "cathedral": ((100, -1, 80), (180, 17, 180))}


def world(load):
    areas = [{"scene": f"{GAME}/scenes/links.json", "load": "always"}]
    for name, (lo, hi) in BOUNDS.items():
        areas.append({"scene": f"{GAME}/scenes/{name}.json", "load": load, "bounds": {"min": lo, "max": hi}})
    sun = {"type": "directional", "direction": [-0.55, -1.0, 0.35], "color": [1.0, 0.93, 0.80], "intensity": 2.2,
           "castShadows": True, "mode": "mixed"}
    return {"focus": "Knight", "loadDistance": 30, "unloadDistance": 50, "areas": areas, "entities": [
        {"name": "Sun", "components": {"Transform": {}, "Light": sun}},
        {"name": "Sky", "components": {"Skybox": {"path": "../assets/textures/skybox/sky_day.hdr", "ambientColor": [0.8, 0.85, 1.0], "ambientIntensity": 0.02}}},
        {"name": "Level", "components": {"Transform": {}, "Script": {"path": f"{GAME}/scripts/level.lua"}}}]}


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--texture-size", type=int, default=2048)
    parser.add_argument("--scenes-only", action="store_true", help="keep the textures there are")
    options = parser.parse_args()
    for folder in ("models", "textures", "materials", "scenes", "scripts", "lighting", "probes"):
        os.makedirs(os.path.join(OUT, folder), exist_ok=True)
    make_meshes()
    if not options.scenes_only:
        make_materials(options.texture_size)
    total = 0
    for area in (burg(), catacombs(), cathedral(), links()):
        area.write()
        triangles = sum(TRIANGLES[os.path.basename(e["components"]["Model"]["path"])[:-4]] for e in area.entities
                        if e["components"].get("Model", {}).get("path", "").endswith(".obj"))
        total += triangles
        print(f"{area.name}: {len(area.entities)} entities, {area.count} static models, {triangles} triangles")
    print(f"total: {total} static triangles")
    write_scene("scale", world("distance"))
    write_scene("all", world("always"))
    with open(os.path.join(OUT, "scripts", "level.lua"), "w") as f:
        f.write("-- The navigation map of the whole level, made once the first areas are in; the tiles of an area are made again\n"
                "-- as it streams in\n"
                "function onStart(self)\n"
                "  self:run(function()\n"
                "    while not engine.find(\"links step 4\") or not engine.find(\"Burg guard 0\") do\n"
                "      wait()\n"
                "    end\n"
                "    wait()\n"
                "    nav.build({ min = vec3(-62, -10, -62), max = vec3(192, 14, 182), agentRadius = 0.35, agentHeight = 1.8 })\n"
                "  end)\n"
                "end\n")
    with open(os.path.join(ROOT, "examples", "assets", "games", "knight", "game.json")) as f:
        game = json.load(f)
    camera, knight = game["entities"][0]["components"], game["entities"][1]["components"]
    camera["Camera"].update(viewDistance=300.0, shadowDistance=80.0, position=[0, 2.5, 54.5], yaw=0.0)
    knight["Transform"]["position"] = [0, 0.95, 50]
    with open(os.path.join(OUT, "game.json"), "w") as f:
        json.dump(game, f, indent=1)
    with open(os.path.join(OUT, "project.json"), "w") as f:
        json.dump({"name": "Scale test", "game": "games/scale_test/game.json", "scene": "games/scale_test/scenes/scale.json"}, f, indent=2)


if __name__ == "__main__":
    main()
