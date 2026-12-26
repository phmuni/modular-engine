#!/usr/bin/env python3
"""Adds a "Climb" animation to the knight (examples/assets/models/knight), whose pack has none: up a ladder, hand over
hand, worked out here with inverse kinematics on the bones of KayKit's characters.

  python3 tools/addClimbClip.py knight.glb knight.glb

One lap takes it up RISE of the model's units, two rungs: played by how high it has climbed and not by time (a state's
"time" in the animation state machine), the hands and the feet stay on the rungs. A ladder for it has its rungs RISE / 2
apart, the first one FIRST_RUNG above the ground, LADDER in front of the character; all three times the model's scale.
"""

import argparse
import math
import struct

from trimGlb import read_glb, write_glb

RISE = 0.5
FIRST_RUNG = 0.15
LADDER = 0.6
SECONDS = 1.0
KEYS = 32
HELD = 0.62  # the share of a lap a hand or a foot stays on its rung
GRIP_TOP = FIRST_RUNG + 5 * RISE / 2  # where a hand takes a rung, and a sole
SOLE_TOP = FIRST_RUNG + RISE / 2
HIPS_FORWARD = 0.2
LEAN = math.radians(-12)  # the back away from the ladder, the arms take the weight


def add(a, b):
    return tuple(x + y for x, y in zip(a, b))


def sub(a, b):
    return tuple(x - y for x, y in zip(a, b))


def scaled(a, s):
    return tuple(x * s for x in a)


def dot(a, b):
    return sum(x * y for x, y in zip(a, b))


def cross(a, b):
    return (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0])


def unit(a):
    return scaled(a, 1 / math.sqrt(dot(a, a)))


def times(a, b):
    """The product of two quaternions (x, y, z, w)."""
    ax, ay, az, aw = a
    bx, by, bz, bw = b
    return (aw * bx + ax * bw + ay * bz - az * by, aw * by - ax * bz + ay * bw + az * bx,
            aw * bz + ax * by - ay * bx + az * bw, aw * bw - ax * bx - ay * by - az * bz)


def inverse(q):
    return (-q[0], -q[1], -q[2], q[3])


def turned(q, v):
    return times(times(q, (*v, 0.0)), inverse(q))[:3]


def about(axis, angle):
    return (*scaled(axis, math.sin(angle / 2)), math.cos(angle / 2))


def between(a, b):
    """The shortest turn that takes the direction `a` to `b`."""
    a, b = unit(a), unit(b)
    return unit((*cross(a, b), 1 + dot(a, b)))


def bend(root, target, first, second, pole):
    """Where the middle joint of a limb goes, on the side of `pole`, and its end (short of a target out of reach)."""
    way = sub(target, root)
    distance = min(max(math.sqrt(dot(way, way)), abs(first - second) + 1e-3), (first + second) * 0.995)
    way = unit(way)
    along = (first * first - second * second + distance * distance) / (2 * distance)
    side = unit(sub(pole, scaled(way, dot(pole, way))))
    middle = add(add(root, scaled(way, along)), scaled(side, math.sqrt(max(first * first - along * along, 0.0))))
    return middle, add(root, scaled(way, distance))


class Skeleton:
    def __init__(self, nodes):
        self.nodes = nodes
        self.index = {node.get("name"): i for i, node in enumerate(nodes)}
        self.parent = {child: i for i, node in enumerate(nodes) for child in node.get("children", [])}

    def local(self, name):
        node = self.nodes[self.index[name]]
        return tuple(node.get("translation", (0, 0, 0))), tuple(node.get("rotation", (0, 0, 0, 1)))

    def above(self, name):
        parent = self.parent.get(self.index[name])
        return None if parent is None else self.nodes[parent]["name"]

    def rest(self, name):
        """Where a bone is in the model as it stands: its place and its turn."""
        place, turn = self.local(name)
        above = self.above(name)
        if above is None:
            return place, turn
        base, facing = self.rest(above)
        return add(base, turned(facing, place)), times(facing, turn)


class Pose:
    """One key: the bones that are turned, in the model's space, from which their own turns are worked out."""

    def __init__(self, skeleton):
        self.skeleton, self.turns, self.places = skeleton, {}, {}

    def of(self, name):
        if name in self.turns:
            return self.places[name], self.turns[name]
        place, turn = self.skeleton.local(name)
        above = self.skeleton.above(name)
        if above is None:
            return place, turn
        base, facing = self.of(above)
        return add(base, turned(facing, place)), times(facing, turn)

    def turn(self, name, by, place=None):
        """Turns a bone, as it is now, by a turn in the model's space."""
        now, facing = self.of(name)
        self.places[name] = place or now
        self.turns[name] = unit(times(by, facing))

    def aim(self, name, child, target):
        """Turns a bone so that the one below it comes to lie toward `target`."""
        base, _ = self.of(name)
        self.turn(name, between(sub(self.of(child)[0], base), sub(target, base)))

    def own(self, name):
        above = self.skeleton.above(name)
        return unit(times(inverse(self.of(above)[1]), self.of(name)[1]))


def on_rung(phase, top):
    """How high a hand or a foot is, against the body, and how far it is off the ladder (0 to 1)."""
    phase %= 1.0
    if phase < HELD:
        return top - RISE * phase, 0.0
    part = (phase - HELD) / (1 - HELD)
    ease = part * part * (3 - 2 * part)
    return top - RISE * HELD * (1 - ease), math.sin(math.pi * part)


def key(skeleton, phase):
    pose = Pose(skeleton)
    sway = math.sin(2 * math.pi * (phase + 0.05))
    hips = add(skeleton.rest("hips")[0], (0.025 * sway, 0.0, HIPS_FORWARD))
    pose.turn("hips", about((0, 0, 1), 0.05 * sway), hips)
    pose.turn("spine", times(about((1, 0, 0), LEAN), about((0, 0, 1), -0.06 * sway)))
    pose.turn("chest", about((0, 1, 0), 0.10 * sway))
    pose.turn("head", times(about((1, 0, 0), -LEAN - 0.16), about((0, 1, 0), -0.10 * sway)))
    for side, out, hand_from, foot_from in (("l", 1.0, 0.0, 0.5), ("r", -1.0, 0.5, 0.0)):
        # The arm: the wrist behind the grip, the elbow down and out
        height, off = on_rung(phase - hand_from, GRIP_TOP)
        pointing = unit((0.0, 0.5 + 0.3 * off, 0.85))
        grip = (out * 0.29, height, LADDER - 0.10 * off)
        upper, lower, wrist, hand = (f"{bone}.{side}" for bone in ("upperarm", "lowerarm", "wrist", "hand"))
        slot = f"handslot.{side}"
        reach = [math.dist(skeleton.rest(a)[0], skeleton.rest(b)[0]) for a, b in ((upper, lower), (lower, wrist))]
        palm = math.dist(skeleton.rest(wrist)[0], skeleton.rest(slot)[0]) * 0.85
        elbow, end = bend(pose.of(upper)[0], sub(grip, scaled(pointing, palm)), *reach, (out * 0.7, -0.8, -0.1))
        pose.aim(upper, lower, elbow)
        pose.aim(lower, wrist, end)
        pose.aim(wrist, hand, add(end, pointing))
        # The leg: the ball of the foot on the rung, the knee up and out
        height, off = on_rung(phase - foot_from, SOLE_TOP)
        thigh, shin, foot, toes = (f"{bone}.{side}" for bone in ("upperleg", "lowerleg", "foot", "toes"))
        ankle = skeleton.rest(foot)[0]
        ball = skeleton.rest(toes)[0]
        place = (out * 0.15, height + ankle[1], LADDER - (ball[2] - ankle[2]) - 0.02 - 0.12 * off)
        reach = [math.dist(skeleton.rest(a)[0], skeleton.rest(b)[0]) for a, b in ((thigh, shin), (shin, foot))]
        knee, end = bend(pose.of(thigh)[0], place, *reach, (out * 0.55, 0.35, 1.0))
        pose.aim(thigh, shin, knee)
        pose.aim(shin, foot, end)
        there, facing = pose.of(foot)
        pose.places[foot], pose.turns[foot] = there, skeleton.rest(foot)[1]  # level
        pose.turn(foot, about((1, 0, 0), 0.35 * off))
    return pose


def add_clip(gltf, binary, name):
    skeleton = Skeleton(gltf["nodes"])
    data = bytearray(binary)
    gltf["animations"] = [each for each in gltf["animations"] if each.get("name") != name]

    def accessor(rows, kind):
        flat = [value for row in rows for value in row]
        data.extend(b"\0" * (-len(data) % 4))
        gltf["bufferViews"].append({"buffer": 0, "byteOffset": len(data), "byteLength": len(flat) * 4})
        data.extend(struct.pack(f"<{len(flat)}f", *flat))
        item = {"bufferView": len(gltf["bufferViews"]) - 1, "componentType": 5126, "count": len(rows), "type": kind}
        if kind == "SCALAR":
            item.update(min=[min(flat)], max=[max(flat)])
        gltf["accessors"].append(item)
        return len(gltf["accessors"]) - 1

    poses = [key(skeleton, (i % KEYS) / KEYS) for i in range(KEYS + 1)]
    times_at = accessor([(SECONDS * i / KEYS,) for i in range(KEYS + 1)], "SCALAR")
    samplers, channels = [], []

    def channel(bone, path, rows, kind):
        samplers.append({"input": times_at, "output": accessor(rows, kind), "interpolation": "LINEAR"})
        channels.append({"sampler": len(samplers) - 1, "target": {"node": skeleton.index[bone], "path": path}})

    channel("hips", "translation", [pose.places["hips"] for pose in poses], "VEC3")
    for bone in poses[0].turns:
        rows = [poses[0].own(bone)]
        for pose in poses[1:]:
            turn = pose.own(bone)
            rows.append(turn if dot(turn, rows[-1]) >= 0 else scaled(turn, -1))
        channel(bone, "rotation", rows, "VEC4")
    gltf["animations"].append({"name": name, "samplers": samplers, "channels": channels})
    gltf["buffers"] = [{"byteLength": len(data)}]
    return gltf, bytes(data)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("input")
    parser.add_argument("output")
    args = parser.parse_args()
    write_glb(args.output, *add_clip(*read_glb(args.input), "Climb"))


if __name__ == "__main__":
    main()
