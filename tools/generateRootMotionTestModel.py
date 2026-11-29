#!/usr/bin/env python3
"""Writes tests/fixtures/models/rootwalker.glb: a small animated glTF for testing root motion.

A cube skinned to the joint "Hip", which hangs from the joint "Root" (both under the scene, no "Rig" above them), and
four clips of one second each:

    Walk   the root moves exactly 2 units forward (+Z); the hip sways
    Idle   the root stays at the origin; the hip sways the same way
    Spin   the root turns 90 degrees about the vertical axis, staying in place
    Drift  the root moves 1 unit along +X and 2 along +Y (the vertical part is never taken as motion)

    python3 tools/generateRootMotionTestModel.py
"""

import argparse
import json
import math
import struct
from pathlib import Path

import generateAnimatedTestModel as base

OUTPUT = Path(__file__).resolve().parent.parent / "tests" / "fixtures" / "models" / "rootwalker.glb"


def main():
    w = base.Writer()
    FLOAT, USHORT, UINT = 5126, 5123, 5125
    ARRAY, ELEMENTS = 34962, 34963

    positions, normals, indices = base.cube(0.5)
    positions = [v + 0.5 if i % 3 == 1 else v for i, v in enumerate(positions)]  # standing on the origin
    count = len(positions) // 3
    low, high = base.bounds(positions)
    attributes = {
        "POSITION": w.add(base.floats(positions), FLOAT, count, "VEC3", ARRAY, low, high),
        "NORMAL": w.add(base.floats(normals), FLOAT, count, "VEC3", ARRAY),
        "JOINTS_0": w.add(struct.pack(f"<{count * 4}H", *([1, 0, 0, 0] * count)), USHORT, count, "VEC4", ARRAY),
        "WEIGHTS_0": w.add(base.floats([1.0, 0.0, 0.0, 0.0] * count), FLOAT, count, "VEC4", ARRAY),
    }
    index_accessor = w.add(struct.pack(f"<{len(indices)}I", *indices), UINT, len(indices), "SCALAR", ELEMENTS)
    # Root at the origin, Hip half a unit up: its inverse bind moves back down (column-major)
    inverse_binds = [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, -0.5, 0, 1]
    ibm = w.add(base.floats(inverse_binds), FLOAT, 2, "MAT4")

    nodes = [{"name": "Body", "mesh": 0, "skin": 0},
             {"name": "Root", "children": [2]},
             {"name": "Hip", "translation": [0.0, 0.5, 0.0]}]

    ends = w.add(base.floats([0.0, 1.0]), FLOAT, 2, "SCALAR", None, [0.0], [1.0])
    thirds = w.add(base.floats([0.0, 0.5, 1.0]), FLOAT, 3, "SCALAR", None, [0.0], [1.0])

    def sway():
        rotations = []
        for degrees in (0.0, 20.0, 0.0):
            rotations += base.quaternion((0, 0, 1), degrees)
        return w.add(base.floats(rotations), FLOAT, 3, "VEC4")

    def clip(name, root_path, root_times, root_values, kind):
        output = w.add(base.floats(root_values), FLOAT, len(root_values) // (4 if kind == "VEC4" else 3), kind)
        return {"name": name,
                "samplers": [{"input": root_times, "output": output, "interpolation": "LINEAR"},
                             {"input": thirds, "output": sway(), "interpolation": "LINEAR"}],
                "channels": [{"sampler": 0, "target": {"node": 1, "path": root_path}},
                             {"sampler": 1, "target": {"node": 2, "path": "rotation"}}]}

    animations = [
        clip("Walk", "translation", ends, [0, 0, 0, 0, 0, 2], "VEC3"),
        clip("Idle", "translation", ends, [0, 0, 0, 0, 0, 0], "VEC3"),
        clip("Spin", "rotation", thirds,
             [v for degrees in (0.0, 45.0, 90.0) for v in base.quaternion((0, 1, 0), degrees)], "VEC4"),
        clip("Drift", "translation", ends, [0, 0, 0, 1, 2, 0], "VEC3"),
    ]

    gltf = {
        "asset": {"version": "2.0", "generator": "modular-engine tools/generateRootMotionTestModel.py"},
        "scene": 0,
        "scenes": [{"nodes": [0, 1]}],
        "nodes": nodes,
        "meshes": [{"name": "Body", "primitives": [{"attributes": attributes, "indices": index_accessor,
                                                    "material": 0}]}],
        "materials": [{"name": "Body", "pbrMetallicRoughness": {"baseColorFactor": [0.3, 0.7, 0.4, 1.0]}}],
        "skins": [{"name": "Rig", "joints": [1, 2], "inverseBindMatrices": ibm, "skeleton": 1}],
        "animations": animations,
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
