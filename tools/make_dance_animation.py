#!/usr/bin/env python3
"""Generates assets/custom/Rig_Medium_Dance.glb: what a bard's song does to
everyone who hears it.

Two looping clips on the heroes' skeleton. "Dance" stays where it is: a step
from side to side with the hips, a bounce on every beat, and the arms pumping in
turn. "Dance_Walk" has the legs of the running clip that heroes walk with, and
the upper body of the dance, so a hero can go on dancing while it moves. Both
are as long as a whole number of beats and hold the same pose of the arms at the
same beat, so changing from one to the other does not lose the rhythm.

Needs numpy. Run from the repository root:  python tools/make_dance_animation.py
"""

import math
from pathlib import Path

import numpy as np

from make_push_animation import (
    BASE_GLB, ROOT, append_accessor, load_glb, read_accessor, write_glb,
)

OUTPUT_GLB = ROOT / "assets/custom/Rig_Medium_Dance.glb"
IDLE_GLB = BASE_GLB.parent / "Rig_Medium_General.glb"
IDLE_CLIP = "Idle_B"
WALK_CLIP = "Running_B"

# The tempo of the bard's music, config::songBeatsPerSecond in the game.
BEATS_PER_SECOND = 130.0 / 60.0
DANCE_BEATS = 4
WALK_BEATS = 2
KEYS_PER_BEAT = 12

# The dance, in the rig's units (a hero is about two tall) and in degrees.
SWAY = 0.11           # hips to each side
BOUNCE = 0.065        # how far the knees give on a beat
HIP_ROLL = 7.0
HIP_TWIST = 12.0
CHEST_TWIST = 20.0    # against the hips
CHEST_ROLL = 7.0
HEAD_TILT = 11.0
HEAD_NOD = 7.0
STEP_LIFT = 0.10      # the foot that carries no weight


# ---------------------------------------------------------------- quaternions

def qmul(a, b):
    av, aw, bv, bw = a[:3], a[3], b[:3], b[3]
    return np.append(aw * bv + bw * av + np.cross(av, bv), aw * bw - av @ bv)


def qconj(q):
    return np.append(-q[:3], q[3])


def qrotate(q, v):
    return v + 2.0 * np.cross(q[:3], np.cross(q[:3], v) + q[3] * v)


def turn(axis, degrees):
    half = math.radians(degrees) * 0.5
    return np.append(np.array(axis, float) * math.sin(half), math.cos(half))


def between(a, b):
    a, b = a / np.linalg.norm(a), b / np.linalg.norm(b)
    q = np.append(np.cross(a, b), 1.0 + a @ b)
    return q / np.linalg.norm(q)


X, Y, Z = (1, 0, 0), (0, 1, 0), (0, 0, 1)


# ------------------------------------------------------------------- the rig

class Pose:
    """Local rotations and translations of one moment, and where that puts
    every bone. Faces +Z, with the left side at +X and +Y up."""

    def __init__(self, nodes):
        self.nodes = nodes
        self.index = {node["name"]: i for i, node in enumerate(nodes)}
        self.parent = {c: i for i, node in enumerate(nodes) for c in node.get("children", [])}
        self.rotation = [np.array(n.get("rotation", (0, 0, 0, 1)), float) for n in nodes]
        self.translation = [np.array(n.get("translation", (0, 0, 0)), float) for n in nodes]

    def copy(self):
        other = Pose(self.nodes)
        other.rotation = [q.copy() for q in self.rotation]
        other.translation = [t.copy() for t in self.translation]
        return other

    def world(self, bone):
        chain = []
        node = self.index[bone]
        while node is not None:
            chain.append(node)
            node = self.parent.get(node)
        q, p = np.array((0.0, 0, 0, 1)), np.zeros(3)
        for node in reversed(chain):
            p = p + qrotate(q, self.translation[node])
            q = qmul(q, self.rotation[node])
        return q, p

    def parent_rotation(self, bone):
        return self.world(self.nodes[self.parent[self.index[bone]]]["name"])[0]

    def set_world(self, bone, q):
        q = qmul(qconj(self.parent_rotation(bone)), q)
        self.rotation[self.index[bone]] = q / np.linalg.norm(q)

    def turn_world(self, bone, q):
        self.set_world(bone, qmul(q, self.world(bone)[0]))

    def aim(self, bone, child, direction):
        self.turn_world(bone, between(self.world(child)[1] - self.world(bone)[1], direction))

    def reach(self, side, target, foot_rotation):
        """Bends the knee so that the foot is where it should be."""
        upper, lower, foot = f"upperleg.{side}", f"lowerleg.{side}", f"foot.{side}"
        hip, knee, ankle = (self.world(b)[1] for b in (upper, lower, foot))
        a, b = np.linalg.norm(knee - hip), np.linalg.norm(ankle - knee)
        line = target - hip
        c = min(np.linalg.norm(line), (a + b) * 0.9995)
        line = line / np.linalg.norm(line)
        ahead = np.array((0.25 if side == "l" else -0.25, 0.0, 1.0))
        ahead = ahead - line * (ahead @ line)
        ahead /= np.linalg.norm(ahead)
        cosine = (a * a + c * c - b * b) / (2 * a * c)
        self.aim(upper, lower, line * cosine + ahead * math.sqrt(max(0.0, 1 - cosine ** 2)))
        self.aim(lower, foot, hip + line * c - self.world(lower)[1])
        self.set_world(foot, foot_rotation)


def sample_clip(nodes, gltf, binary, name, seconds):
    clip = next(a for a in gltf["animations"] if a["name"] == name)
    pose = Pose(nodes)
    for channel in clip["channels"]:
        bone = gltf["nodes"][channel["target"]["node"]]["name"]
        path = channel["target"]["path"]
        if path == "scale":
            continue
        sampler = clip["samplers"][channel["sampler"]]
        times = np.array(read_accessor(gltf, binary, sampler["input"]))[:, 0]
        values = np.array(read_accessor(gltf, binary, sampler["output"]))
        k = int(np.clip(np.searchsorted(times, seconds, "right") - 1, 0, len(times) - 2))
        f = np.clip((seconds - times[k]) / (times[k + 1] - times[k]), 0.0, 1.0)
        a, b = values[k], values[k + 1]
        if path == "rotation" and a @ b < 0:
            b = -b
        value = a + (b - a) * f
        if path == "rotation":
            value = value / np.linalg.norm(value)
        getattr(pose, path)[pose.index[bone]] = value
    return pose


def clip_length(gltf, binary, name):
    clip = next(a for a in gltf["animations"] if a["name"] == name)
    return max(read_accessor(gltf, binary, s["input"])[-1][0] for s in clip["samplers"])


# ----------------------------------------------------------------- the dance

def side(beat):
    """Where the weight is: +1 on the left at beat 0, -1 on the right at beat 1.
    Held for a moment on each side, which reads as a step and not as a swing."""
    return math.tanh(1.7 * math.cos(math.pi * beat)) / math.tanh(1.7)


def upper_body(pose, beat):
    s = side(beat)
    # Lags the hips a little, as a body does.
    late = side(beat - 0.12)
    dip = 0.5 + 0.5 * math.cos(2 * math.pi * beat)
    pose.turn_world("spine", qmul(turn(Y, CHEST_TWIST * 0.4 * late), turn(Z, CHEST_ROLL * 0.5 * late)))
    pose.turn_world("chest", qmul(turn(Y, CHEST_TWIST * 0.6 * late), turn(Z, CHEST_ROLL * 0.5 * late)))
    chest = pose.world("chest")[0]
    pose.set_world("head", qmul(turn(Y, CHEST_TWIST * 0.25 * late),
        qmul(turn(Z, -HEAD_TILT * side(beat - 0.2)), turn(X, HEAD_NOD * (dip - 0.3)))))
    for name, sign in (("l", 1.0), ("r", -1.0)):
        # One fist goes up while the other comes down, with a pump on the beat.
        up = 0.5 + 0.5 * sign * late
        up = up + 0.10 * (1.0 - dip)
        upper = np.array((sign * (0.86 - 0.16 * up), -0.62 + 0.62 * up, 0.30 + 0.28 * up))
        lower = np.array((sign * (0.30 - 0.38 * up), -0.02 + 0.92 * up, 0.92 - 0.42 * up))
        pose.aim(f"upperarm.{name}", f"lowerarm.{name}", qrotate(chest, upper))
        pose.aim(f"lowerarm.{name}", f"wrist.{name}", qrotate(chest, lower))


def dance_pose(rest, beat):
    pose = rest.copy()
    feet = {n: rest.world(f"foot.{n}") for n in "lr"}
    s = side(beat)
    dip = 0.5 + 0.5 * math.cos(2 * math.pi * beat)
    hips = pose.index["hips"]
    pose.translation[hips] = rest.translation[hips] + np.array((SWAY * s, -BOUNCE * dip - 0.01, 0.0))
    pose.turn_world("hips", qmul(turn(Y, -HIP_TWIST * s), turn(Z, -HIP_ROLL * s)))
    upright = rest.world("spine")[0]
    pose.set_world("spine", qmul(turn(Y, -HIP_TWIST * 0.3 * s), upright))
    upper_body(pose, beat)
    for name, sign in (("l", 1.0), ("r", -1.0)):
        rotation, at = feet[name]
        # The foot without the weight comes up on its toes and in a little.
        free = max(0.0, -sign * s) ** 1.5
        target = at + np.array((-sign * 0.05 * free, STEP_LIFT * free, 0.03 * free))
        pose.reach(name, target, qmul(turn(X, 24.0 * free), rotation))
    return pose


def walk_pose(rest, walk, beat):
    """The legs and hips of `walk`, under the dance."""
    pose = walk.copy()
    for bone, index in pose.index.items():
        if any(part in bone for part in ("arm", "wrist", "hand", "chest", "head")):
            pose.rotation[index] = rest.rotation[index].copy()
            pose.translation[index] = rest.translation[index].copy()
    # A little of the run's lean stays.
    lean = between(np.array((0.0, 1.0, 0.0)), np.array((0.0, 1.0, 0.16)))
    pose.set_world("spine", qmul(lean, rest.world("spine")[0]))
    pose.set_world("chest", qmul(lean, rest.world("chest")[0]))
    upper_body(pose, beat)
    return pose


# -------------------------------------------------------------------- output

def add_clip(gltf, binary, name, poses, seconds):
    times = append_accessor(gltf, binary,
        [(seconds * i / (len(poses) - 1),) for i in range(len(poses))], "SCALAR")
    samplers, channels = [], []
    for node in range(len(gltf["nodes"])):
        if gltf["nodes"][node]["name"].startswith(("Mannequin", "Rig")):
            continue
        for path, kind in (("rotation", "VEC4"), ("translation", "VEC3")):
            values = [getattr(p, path)[node] for p in poses]
            if path == "rotation":
                for i in range(1, len(values)):
                    if values[i] @ values[i - 1] < 0:
                        values[i] = -values[i]
            output = append_accessor(gltf, binary, [tuple(map(float, v)) for v in values], kind)
            channels.append({"sampler": len(samplers), "target": {"node": node, "path": path}})
            samplers.append({"input": times, "output": output, "interpolation": "LINEAR"})
    gltf["animations"].append({"name": name, "samplers": samplers, "channels": channels})


def build():
    gltf, binary = load_glb(BASE_GLB)
    idle_gltf, idle_binary = load_glb(IDLE_GLB)
    rest = sample_clip(gltf["nodes"], idle_gltf, idle_binary, IDLE_CLIP, 0.0)
    walk_seconds = clip_length(gltf, binary, WALK_CLIP)
    dance = [dance_pose(rest, i / KEYS_PER_BEAT) for i in range(DANCE_BEATS * KEYS_PER_BEAT + 1)]
    steps = WALK_BEATS * KEYS_PER_BEAT
    walk = [walk_pose(rest, sample_clip(gltf["nodes"], gltf, binary, WALK_CLIP,
                walk_seconds * i / steps), i / KEYS_PER_BEAT) for i in range(steps + 1)]
    return gltf, rest, dance, walk


def main():
    gltf, _, dance, walk = build()
    # Nothing of the source file is kept but its skeleton.
    out = {"asset": gltf["asset"], "scene": 0, "scenes": gltf["scenes"],
           "nodes": [{k: v for k, v in n.items() if k not in ("mesh", "skin")} for n in gltf["nodes"]],
           "buffers": [{}], "bufferViews": [], "accessors": [], "animations": []}
    binary = bytearray()
    add_clip(out, binary, "Dance", dance, DANCE_BEATS / BEATS_PER_SECOND)
    add_clip(out, binary, "Dance_Walk", walk, WALK_BEATS / BEATS_PER_SECOND)
    while len(binary) % 4:
        binary.append(0)
    out["buffers"] = [{"byteLength": len(binary)}]
    write_glb(OUTPUT_GLB, out, binary)
    print(f"wrote {OUTPUT_GLB} ({OUTPUT_GLB.stat().st_size} bytes): "
          f"Dance {DANCE_BEATS / BEATS_PER_SECOND:.6f} s, Dance_Walk {WALK_BEATS / BEATS_PER_SECOND:.6f} s")


if __name__ == "__main__":
    main()
