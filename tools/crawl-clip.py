#!/usr/bin/env python3
"""Writes src/game/CrawlClip.h, the crawl a downed player is shown in, from Crawl_Fwd_Loop of the Universal Animation
Library by Quaternius (https://quaternius.com/packs/universalanimationlibrary.html, CC0 1.0).

    python -I tools/crawl-clip.py UAL1.glb > src/game/CrawlClip.h

Needs numpy, and the library's GLB (Unreal bone names, with its A_TPose). No file of the game's is read: each bone's turn is
written in the axes the game's human skeleton has (x along the bone; y the way an elbow bends and the front of everything
else, the back of a hand, the top of a foot; z = x cross y), in the space of a character looking along +Y with +Z up.
"""
import json
import struct
import sys

import numpy as np

CLIP, REST, KEYS = "Crawl_Fwd_Loop", "A_TPose", 16
# The bones, as CrawlPose.h's Part has them: the library's bone, and what its x points at in the rest pose (another bone, or
# a direction the game's skeleton rests in where the library's differs) with the rest pose's y.
FRONT, UP = (0, 1, 0), (0, 0, 1)
PARTS = [
    ("pelvis", (0, 0, 1), FRONT), ("spine_01", (0, 0.12, 0.99), FRONT), ("spine_02", (0, -0.05, 1), FRONT), ("spine_03", (0, -0.03, 1), FRONT),
    ("neck_01", (0, 0.38, 0.93), FRONT), ("Head", (0, 0.06, 1), FRONT),
    ("clavicle_l", (-0.88, -0.25, -0.41), FRONT), ("upperarm_l", "lowerarm_l", FRONT), ("lowerarm_l", "hand_l", FRONT), ("hand_l", "middle_01_l", UP),
    ("clavicle_r", (0.88, -0.25, -0.41), FRONT), ("upperarm_r", "lowerarm_r", FRONT), ("lowerarm_r", "hand_r", FRONT), ("hand_r", "middle_01_r", UP),
    ("thigh_l", "calf_l", FRONT), ("calf_l", "foot_l", FRONT), ("foot_l", "ball_l", UP),
    ("thigh_r", "calf_r", FRONT), ("calf_r", "foot_r", FRONT), ("foot_r", "ball_r", UP),
]

data = open(sys.argv[1], "rb").read()
length = struct.unpack_from("<I", data, 12)[0]
gltf = json.loads(data[20:20 + length])
nodes = gltf["nodes"]
parent = {c: i for i, n in enumerate(nodes) for c in n.get("children", [])}
index = {n.get("name", ""): i for i, n in enumerate(nodes)}


def accessor(i):
    a = gltf["accessors"][i]
    v = gltf["bufferViews"][a["bufferView"]]
    if a["componentType"] != 5126:
        sys.exit("only float tracks are read")
    width = {"SCALAR": 1, "VEC3": 3, "VEC4": 4}[a["type"]]
    at = 20 + length + 8 + v.get("byteOffset", 0) + a.get("byteOffset", 0)
    return np.frombuffer(data, "<f4", a["count"] * width, at).reshape(-1, width).astype(float)


def matrix(q):
    x, y, z, w = q / np.linalg.norm(q)
    return np.array([[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
                     [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
                     [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]])


def tracks(name):
    clip = next(a for a in gltf["animations"] if a["name"] == name)
    out = {}
    for c in clip["channels"]:
        s = clip["samplers"][c["sampler"]]
        out[c["target"]["node"], c["target"]["path"]] = accessor(s["input"])[:, 0], accessor(s["output"])
    return out


def world(clip, t):
    places, turns = {}, {}

    def value(i, path, rest):
        if (i, path) not in clip:
            return np.array(nodes[i].get(path, rest), float)
        times, values = clip[i, path]
        k = int(np.clip(np.searchsorted(times, t, "right") - 1, 0, len(times) - 1))
        n = min(k + 1, len(times) - 1)
        f = 0.0 if n == k else float(np.clip((t - times[k]) / (times[n] - times[k]), 0, 1))
        a, b = values[k], values[n]
        return a * (1 - f) + (-b if path == "rotation" and a @ b < 0 else b) * f

    def walk(i):
        if i in places:
            return
        place, turn = value(i, "translation", [0, 0, 0]), matrix(value(i, "rotation", [0, 0, 0, 1]))
        if i in parent:
            walk(parent[i])
            place, turn = places[parent[i]] + turns[parent[i]] @ place, turns[parent[i]] @ turn
        places[i], turns[i] = place, turn

    for i in range(len(nodes)):
        walk(i)
    return places, turns


TO_GAME = np.array([[-1, 0, 0], [0, 0, 1], [0, 1, 0]], float)  # the library looks along +Z with +Y up


def unit(v):
    return np.asarray(v, float) / np.linalg.norm(v)


def quaternion(m):
    k = np.array([[m[0, 0] - m[1, 1] - m[2, 2], 0, 0, 0], [m[0, 1] + m[1, 0], m[1, 1] - m[0, 0] - m[2, 2], 0, 0],
                  [m[0, 2] + m[2, 0], m[1, 2] + m[2, 1], m[2, 2] - m[0, 0] - m[1, 1], 0],
                  [m[2, 1] - m[1, 2], m[0, 2] - m[2, 0], m[1, 0] - m[0, 1], m[0, 0] + m[1, 1] + m[2, 2]]])
    values, vectors = np.linalg.eigh(k)  # reads the lower half
    return vectors[:, -1]


rest_places, rest_turns = world(tracks(REST), 0.0)
at = lambda places, name: TO_GAME @ places[index[name]]
axes = {}
for name, along, front in PARTS:
    x = unit(at(rest_places, along) - at(rest_places, name) if isinstance(along, str) else along)
    y = unit(np.array(front, float) - x * (x @ np.array(front, float)))
    axes[name] = np.column_stack([x, y, np.cross(x, y)])

clip = tracks(CLIP)
seconds = max(times[-1] for times, _ in clip.values())
leg = sum(np.linalg.norm(at(rest_places, a) - at(rest_places, b)) for a, b in (("thigh_l", "calf_l"), ("calf_l", "foot_l")))
rows, before = [], {}
for key in range(KEYS):
    places, turns = world(clip, seconds * key / KEYS)
    row = [int(round(v / leg * 10000)) for v in at(places, "pelvis")]
    for name, _, _ in PARTS:
        q = quaternion(TO_GAME @ turns[index[name]] @ rest_turns[index[name]].T @ TO_GAME.T @ axes[name])
        q = -q if name in before and before[name] @ q < 0 else q
        before[name] = q
        row += [int(round(v * 10000)) for v in q]
    rows.append(row)

print(f"""#pragma once

#include <array>
#include <cstdint>

// The crawl a downed player is shown in (CrawlPose.h). Written by tools/crawl-clip.py: don't change it by hand.
// Source: {CLIP} of the Universal Animation Library by Quaternius, CC0 1.0 (public domain),
// https://quaternius.com/packs/universalanimationlibrary.html
namespace CrawlClip
{{
	inline constexpr std::size_t KEYS = {KEYS};
	inline constexpr std::size_t PARTS = {len(PARTS)};

	// A key: the hips' place in ten thousandths of a leg's length, then each part's turn (x, y, z, w) in ten thousandths.
	inline constexpr std::array<std::array<std::int16_t, 3 + PARTS * 4>, KEYS> TABLE{{ {{""")
for row in rows:
    print("\t\t{ " + ", ".join(map(str, row)) + " },")
print("""	} };
}""")
