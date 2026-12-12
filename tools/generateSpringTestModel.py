#!/usr/bin/env python3
"""Writes examples/assets/models/banner/banner.glb: a hanging cloth banner for testing spring bones.

A flat cloth strip 1.2 m tall and 0.6 m wide skinned to a chain of five joints (banner_0 at the top down to banner_4),
hanging from a short pole root joint (banner_root) above it, with no animation clips. Everything is computed here, so
the file has no license attached beyond the engine's.

    python3 tools/generateSpringTestModel.py
"""

import argparse
import json
import struct
from pathlib import Path

OUTPUT = Path(__file__).resolve().parent.parent / "examples" / "assets" / "models" / "banner" / "banner.glb"

WIDTH = 0.6
HEIGHT = 1.2
POLE_DROP = 0.15   # distance from banner_root down to banner_0 (the top of the cloth)
JOINTS = 5         # banner_0 .. banner_4
SEGMENT = HEIGHT / (JOINTS - 1)  # 0.3 m between consecutive cloth joints
ROWS = 16
COLS = 4


class Writer:
    """Collects binary data into one buffer, with an accessor per array."""

    def __init__(self):
        self.binary = bytearray()
        self.views = []
        self.accessors = []

    def add(self, data, component, count, kind, target=None, minimum=None, maximum=None):
        while len(self.binary) % 4:
            self.binary.append(0)
        view = {"buffer": 0, "byteOffset": len(self.binary), "byteLength": len(data)}
        if target:
            view["target"] = target
        self.binary += data
        self.views.append(view)
        accessor = {"bufferView": len(self.views) - 1, "componentType": component, "count": count, "type": kind}
        if minimum is not None:
            accessor["min"], accessor["max"] = minimum, maximum
        self.accessors.append(accessor)
        return len(self.accessors) - 1


def floats(values):
    return struct.pack(f"<{len(values)}f", *values)


def bounds(positions):
    xs, ys, zs = positions[0::3], positions[1::3], positions[2::3]
    return [min(xs), min(ys), min(zs)], [max(xs), max(ys), max(zs)]


def cloth():
    """Positions, normals, joints, weights and indices of the two-sided banner strip hanging along -Y."""
    positions, normals, joints, weights, indices = [], [], [], [], []
    # Front face (+Z) and back face (-Z) so lighting is clean from either side
    for side in (1.0, -1.0):
        base = len(positions) // 3
        z = 0.004 * side
        for r in range(ROWS + 1):
            frac = r / ROWS
            y = -POLE_DROP - HEIGHT * frac
            # Skin indices: 0 is banner_root, 1..5 are banner_0..banner_4
            along = frac * (JOINTS - 1)
            lower = min(int(along), JOINTS - 1)
            upper = min(lower + 1, JOINTS - 1)
            blend = along - lower if upper != lower else 0.0
            for c in range(COLS + 1):
                x = -WIDTH * 0.5 + WIDTH * (c / COLS)
                positions += [x, y, z]
                normals += [0.0, 0.0, side]
                joints += [1 + lower, 1 + upper, 0, 0]
                weights += [1.0 - blend, blend, 0.0, 0.0]
        stride = COLS + 1
        for r in range(ROWS):
            for c in range(COLS):
                a = base + r * stride + c
                b = a + 1
                d = a + stride
                e = d + 1
                if side > 0.0:
                    indices += [a, d, b, b, d, e]
                else:
                    indices += [a, b, d, b, e, d]
    return positions, normals, joints, weights, indices


def pole_bar():
    """A thin horizontal rod at banner_root so the top attachment is visible."""
    positions, normals, indices = [], [], []
    hx, hy, hz = WIDTH * 0.55, 0.03, 0.03
    faces = [
        ((1, 0, 0), (0, 1, 0), (0, 0, 1)), ((-1, 0, 0), (0, 1, 0), (0, 0, -1)),
        ((0, 1, 0), (0, 0, 1), (1, 0, 0)), ((0, -1, 0), (0, 0, -1), (1, 0, 0)),
        ((0, 0, 1), (1, 0, 0), (0, 1, 0)), ((0, 0, -1), (-1, 0, 0), (0, 1, 0)),
    ]
    extents = (hx, hy, hz)
    for normal, u, v in faces:
        base = len(positions) // 3
        for su, sv in [(-1, -1), (1, -1), (1, 1), (-1, 1)]:
            positions += [extents[i] * (normal[i] + su * u[i] + sv * v[i]) for i in range(3)]
            normals += list(normal)
        indices += [base, base + 1, base + 2, base, base + 2, base + 3]
    return positions, normals, indices


def main():
    w = Writer()
    FLOAT, USHORT, UINT = 5126, 5123, 5125
    ARRAY, ELEMENTS = 34962, 34963

    positions, normals, joints, weights, indices = cloth()
    low, high = bounds(positions)
    cloth_attributes = {
        "POSITION": w.add(floats(positions), FLOAT, len(positions) // 3, "VEC3", ARRAY, low, high),
        "NORMAL": w.add(floats(normals), FLOAT, len(normals) // 3, "VEC3", ARRAY),
        "JOINTS_0": w.add(struct.pack(f"<{len(joints)}H", *joints), USHORT, len(joints) // 4, "VEC4", ARRAY),
        "WEIGHTS_0": w.add(floats(weights), FLOAT, len(weights) // 4, "VEC4", ARRAY),
    }
    cloth_indices = w.add(struct.pack(f"<{len(indices)}I", *indices), UINT, len(indices), "SCALAR", ELEMENTS)

    pole_positions, pole_normals, pole_indices = pole_bar()
    low, high = bounds(pole_positions)
    pole_attributes = {
        "POSITION": w.add(floats(pole_positions), FLOAT, len(pole_positions) // 3, "VEC3", ARRAY, low, high),
        "NORMAL": w.add(floats(pole_normals), FLOAT, len(pole_normals) // 3, "VEC3", ARRAY),
    }
    pole_index_accessor = w.add(struct.pack(f"<{len(pole_indices)}I", *pole_indices), UINT, len(pole_indices),
                                "SCALAR", ELEMENTS)

    # Inverse bind matrices (column-major): banner_root at y = 0, banner_k at y = -POLE_DROP - SEGMENT * k
    inverse_binds = [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1]
    for k in range(JOINTS):
        y = POLE_DROP + SEGMENT * k
        inverse_binds += [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, y, 0, 1]
    inverse_bind_accessor = w.add(floats(inverse_binds), FLOAT, 1 + JOINTS, "MAT4")

    # Nodes: 0 cloth (skinned), 1 banner_root (with pole bar), 2..6 banner_0..banner_4
    nodes = [
        {"name": "Banner", "mesh": 0, "skin": 0},
        {"name": "banner_root", "mesh": 1, "translation": [0.0, 0.0, 0.0], "children": [2]},
    ]
    for k in range(JOINTS):
        node = {
            "name": f"banner_{k}",
            "translation": [0.0, -POLE_DROP if k == 0 else -SEGMENT, 0.0],
        }
        if k + 1 < JOINTS:
            node["children"] = [3 + k]
        nodes.append(node)

    gltf = {
        "asset": {"version": "2.0", "generator": "modular-engine tools/generateSpringTestModel.py"},
        "scene": 0,
        "scenes": [{"nodes": [0, 1]}],
        "nodes": nodes,
        "meshes": [
            {"name": "Banner", "primitives": [{"attributes": cloth_attributes, "indices": cloth_indices, "material": 0}]},
            {"name": "Pole", "primitives": [{"attributes": pole_attributes, "indices": pole_index_accessor, "material": 1}]},
        ],
        "materials": [
            {"name": "Cloth", "doubleSided": True,
             "pbrMetallicRoughness": {"baseColorFactor": [0.72, 0.14, 0.16, 1.0], "roughnessFactor": 0.85}},
            {"name": "Pole",
             "pbrMetallicRoughness": {"baseColorFactor": [0.35, 0.32, 0.28, 1.0], "metallicFactor": 0.4, "roughnessFactor": 0.6}},
        ],
        "skins": [{"name": "BannerSkin", "joints": [1, 2, 3, 4, 5, 6],
                   "inverseBindMatrices": inverse_bind_accessor, "skeleton": 1}],
        "accessors": w.accessors,
        "bufferViews": w.views,
        "buffers": [{"byteLength": len(w.binary)}],
    }

    text = json.dumps(gltf, separators=(",", ":")).encode()
    text += b" " * ((4 - len(text) % 4) % 4)
    binary = bytes(w.binary) + b"\0" * ((4 - len(w.binary) % 4) % 4)
    total = 12 + 8 + len(text) + 8 + len(binary)
    OUTPUT.parent.mkdir(parents=True, exist_ok=True)
    with open(OUTPUT, "wb") as f:
        f.write(struct.pack("<III", 0x46546C67, 2, total))
        f.write(struct.pack("<II", len(text), 0x4E4F534A) + text)
        f.write(struct.pack("<II", len(binary), 0x004E4942) + binary)
    print(f"wrote {OUTPUT} ({total} bytes)")


if __name__ == "__main__":
    argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter).parse_args()
    main()
