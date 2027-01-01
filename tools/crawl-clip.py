#!/usr/bin/env python3
"""Writes src/game/CrawlClip.h, the crawl a downed player is shown in: on hands and knees, a hand and the other side's knee
together, slowly.

    python -I tools/crawl-clip.py > src/game/CrawlClip.h

The motion is this project's own. It is worked out here from the numbers below (where the hands and knees are set down, how
long they stay, how the hips and the chest sway) and from nothing else: no animation file, of the game's or of anybody's,
is read, fitted or copied. Needs numpy.

Each bone's turn is written in the axes the game's human skeleton has (x along the bone; y the way an elbow bends and the
front of everything else, the back of a hand, the top of a foot; z = x cross y), in the space of a character looking along
+Y with +Z up, +X to their right, who is at the ground's height. Lengths are game units.

A round is told by u, 0 to 1. The body goes STRIDE ahead in one, at an even pace, so what lies on the ground goes back by
STRIDE * u here. Every setting down and lifting is on a key, so between two keys a limb either lies or swings.
"""
import math
import sys

import numpy as np

KEYS = 32
STRIDE = 42.0  # units a round: DownRules::CRAWL_SPEED is 40 a second, so a round takes about a second

# The skeleton the motion is solved for: each bone's place below its parent, in the parent's axes. A grown human's, about
# (tests/CrawlPoseTests.cpp has the same). The game's keeps its own lengths: the turns, the hips' place and the wrists'
# places are written, and CrawlPose::Lay fits them to the skeleton it is given.
SPINE1, SPINE2, CHEST = 4.0, 9.0, 10.0
NECK, HEAD = (22.0, -4.0, 0.0), 8.0
COLLAR, SHOULDER = (19.0, 0.0, 2.0), 12.0  # the left one; the right one's z is the other way
UPPER_ARM, FOREARM = 18.0, 18.0
HIP = 7.0  # to the left of the hips' middle, and to the right
THIGH, CALF = 32.0, 32.0

# Where the joints are over the ground when what is around them lies on it. CrawlPose::LOWEST is 3: no joint is under it.
KNEE_UP = 4.0
ANKLE_UP = 3.2
WRIST_UP = 3.1

# The gait, in keys. The left hand is set down at key 0 and the right knee a key before it; the other two half a round on.
HAND_LIES, KNEE_LIES = 16, 16  # keys of a round a hand, and a knee, is on the ground
HAND_AT = {-1: 0, 1: KEYS // 2}  # by side: -1 the left, 1 the right; a knee lies half the round, so one of them always does
KNEE_AT = {1: KEYS - 1, -1: KEYS // 2 - 1}

HIPS_AT = -15.0  # the hips' middle along the body: the actor's place is under the belly, so that they turn about it
KNEE_OUT, ANKLE_OUT = 8.5, 8.0  # to the side of the body's middle
HAND_OUT = 13.0
HAND_FAR = 36.0  # where a hand is set down, along the body
HAND_LIFT = 6.0
HAND_UP = math.radians(12)  # a lying hand's knuckles are higher than its wrist: the heel of the palm carries, and the
# fingers, which keep the game's own pose and are mostly bent, come down to the ground from there instead of going into it
HAND_HANGS = math.radians(18)  # how far the hand drops from that while it swings
HAND_IN = math.radians(8)  # the fingers point a little inward
ELBOW_OUT = math.radians(25)  # the elbows point back and this far outward
FOOT_UP = math.radians(8)  # the foot points back with its top down, its ball this much higher than the ankle: the toes,
# which keep the game's own pose too, bend toward the top of the foot

HIPS_SWAY = 1.3  # units toward the knee that carries
HIPS_ROLL = math.radians(3.0)  # the side whose knee swings is the higher
HIPS_YAW = math.radians(4.5)  # the side whose knee goes ahead goes with it
CHEST_YAW = math.radians(3.5)  # ... and the chest the other way, with the hand
CHEST_ROLL = math.radians(2.5)  # the shoulder whose hand swings sinks
CHEST_DIPS = math.radians(1.2)  # the chest nods as a hand takes the weight
HIPS_TILT, CHEST_TILT = math.radians(91.5), math.radians(95.0)  # from upright: the back is about level, and a little
# lower at the shoulders, which the arms, no longer than the thighs and the knees under them are high, hold up
NECK_TILT, HEAD_TILT = math.radians(63.0), math.radians(40.0)  # the face looks ahead and down
COLLAR_AT = (-0.30, -0.30, 0.90)  # in the chest's axes: out to the side, and toward the back, which the arms push up


def unit(v):
    v = np.asarray(v, float)
    return v / np.linalg.norm(v)


def about_z(a):
    c, s = math.cos(a), math.sin(a)
    return np.array([[c, -s, 0], [s, c, 0], [0, 0, 1.0]])


def about_y(a):
    c, s = math.cos(a), math.sin(a)
    return np.array([[c, 0, s], [0, 1.0, 0], [-s, 0, c]])


def axes(x, y):
    """A bone's axes as columns, from where it points and about where its y does."""
    x = unit(x)
    y = unit(np.asarray(y, float) - x * (x @ np.asarray(y, float)))
    return np.column_stack([x, y, np.cross(x, y)])


def trunk(tilt, yaw=0.0, roll=0.0):
    """A bone of the back: tilted forward from upright, then rolled about the way ahead (the right side down), then yawed
    (the right side ahead)."""
    s, c = math.sin(tilt), math.cos(tilt)
    return about_z(yaw) @ about_y(roll) @ np.array([[0, 0, -1.0], [s, c, 0], [c, -s, 0]])


def ease(a, b, slope, t):
    """From a to b over t = 0 to 1, with the same slope at both ends: what swings leaves and meets the ground at its pace."""
    return a * (2 * t**3 - 3 * t**2 + 1) + b * (3 * t**2 - 2 * t**3) + slope * (t**3 - 2 * t**2 + t) + slope * (t**3 - t**2)


def limb(u, first, lies, far):
    """Where along the body a hand or knee is that was set down at key `first` at `far` and lies for `lies` keys, and how
    far through its swing it is (0 while it lies)."""
    part = (u * KEYS - first) % KEYS
    if part <= lies:
        return far - STRIDE * part / KEYS, 0.0
    swing = (part - lies) / (KEYS - lies)
    return ease(far - STRIDE * lies / KEYS, far, -STRIDE * (KEYS - lies) / KEYS, swing), swing


def wave(u, key):
    """1 at that key, -1 half a round from it."""
    return math.cos(2 * math.pi * (u - key / KEYS))


def pose(u):
    """The joints' places and the 20 parts' axes (CrawlPose.h's JOINTS) at u."""
    out, at = {}, {}
    # The knees first. A thigh is as long as it is, so the knee that lies says how high its hip is: the hips go up and down
    # over it as they pass. The other hip is a little higher, and the knee under it comes off the ground by that and by
    # being behind or ahead of its hip. A knee's way on the ground is as far ahead of its hip as behind it, so where one is
    # lifted as the other is set down both hips are as high.
    carried = wave(u, KNEE_AT[1] + KNEE_LIES / 2)  # 1: the right knee is in the middle of its lying
    ahead = wave(u, KNEE_AT[1])  # 1: the right knee is set down, as far ahead as it gets
    roll = HIPS_ROLL * math.sin(2 * math.pi * (u - KNEE_AT[1] / KEYS))  # the right side down while the left knee swings
    hips = trunk(HIPS_TILT, HIPS_YAW * ahead, roll)
    knees, swings = {}, {}
    for side in (-1, 1):
        along, swings[side] = limb(u, KNEE_AT[side], KNEE_LIES, HIPS_AT + STRIDE * KNEE_LIES / KEYS / 2)
        knees[side] = np.array([side * KNEE_OUT, along, KNEE_UP])
    over = lambda side, high: np.array([HIPS_SWAY * carried, HIPS_AT, high]) + hips @ np.array([0, 0, -side * HIP])
    rise = lambda side, high: math.sqrt(THIGH**2 - np.hypot(*(knees[side] - over(side, high))[:2]) ** 2)
    lies = min((-1, 1), key=lambda side: swings[side])
    high = KNEE_UP + rise(lies, 0.0) - over(lies, 0.0)[2]
    knees[-lies][2] = over(-lies, high)[2] - rise(-lies, high)
    if knees[-lies][2] < KNEE_UP - 0.02:
        sys.exit(f"at {u:.3f} the knee that swings is {knees[-lies][2]:.2f} up: in the ground")
    at["hips"] = np.array([HIPS_SWAY * carried, HIPS_AT, high])
    out["hips"] = hips

    # The back: from the hips' turn to the chest's in even parts.
    loaded = wave(u, HAND_AT[-1] + HAND_LIES / 2)  # 1: the left hand is in the middle of its lying
    nod = CHEST_DIPS * math.cos(4 * math.pi * (u - 3 / KEYS))
    chest = (CHEST_TILT + nod, -CHEST_YAW * ahead, CHEST_ROLL * loaded)
    start = (HIPS_TILT, HIPS_YAW * ahead, roll)
    between = lambda a, b, t: tuple(x + (y - x) * t for x, y in zip(a, b))
    out["spine1"] = trunk(*between(start, chest, 1 / 3))
    out["spine2"] = trunk(*between(start, chest, 2 / 3))
    out["chest"] = trunk(*chest)
    at["spine1"] = at["hips"] + hips[:, 0] * SPINE1
    at["spine2"] = at["spine1"] + out["spine1"][:, 0] * SPINE2
    at["chest"] = at["spine2"] + out["spine2"][:, 0] * CHEST
    out["neck"] = trunk(NECK_TILT + nod * 0.5, -CHEST_YAW * ahead * 0.4, 0.0)
    out["head"] = trunk(HEAD_TILT - nod * 0.5, 0.0, 0.0)
    at["neck"] = at["chest"] + out["chest"] @ np.array(NECK)
    at["head"] = at["neck"] + out["neck"][:, 0] * HEAD

    for side, name in ((-1, "l"), (1, "r")):
        # The arm: the hand where it lies or swings, the elbow behind the line from the shoulder to it.
        collar = out["chest"] @ np.array([COLLAR_AT[0], COLLAR_AT[1], -side * COLLAR_AT[2]])
        out["collar_" + name] = axes(collar, out["chest"][:, 1])
        at["collar_" + name] = at["chest"] + out["chest"] @ np.array([COLLAR[0], COLLAR[1], -side * COLLAR[2]])
        shoulder = at["collar_" + name] + unit(collar) * SHOULDER
        along, swing = limb(u, HAND_AT[side], HAND_LIES, HAND_FAR)
        lift = math.sin(math.pi * swing) ** 2
        wrist = np.array([side * HAND_OUT, along, WRIST_UP + HAND_LIFT * lift])
        reach = wrist - shoulder
        far = np.linalg.norm(reach)
        if far > 0.985 * (UPPER_ARM + FOREARM):
            sys.exit(f"at {u:.3f} the {name} hand is {far:.1f} from its shoulder: out of the arm's reach")
        to = reach / far
        pole = np.array([side * math.sin(ELBOW_OUT), -math.cos(ELBOW_OUT), 0.0])
        pole = unit(pole - to * (to @ pole))
        bend = math.sqrt(UPPER_ARM**2 - (far / 2) ** 2)  # both bones are as long
        elbow = shoulder + to * far / 2 + pole * bend
        hinge = np.cross(pole, to)
        out["upperarm_" + name] = axes(elbow - shoulder, np.cross(hinge, elbow - shoulder))
        out["forearm_" + name] = axes(wrist - elbow, np.cross(hinge, wrist - elbow))
        up = HAND_UP - HAND_HANGS * lift
        turn = about_z(side * HAND_IN)
        out["hand_" + name] = axes(turn @ np.array([0, math.cos(up), math.sin(up)]), turn @ np.array([0, -math.sin(up), math.cos(up)]))
        at["upperarm_" + name], at["forearm_" + name], at["hand_" + name] = shoulder, elbow, wrist

        # The leg: the shin lies back along the ground from the knee, the foot on from it with its top down.
        hip = at["hips"] + hips @ np.array([0, 0, -side * HIP])
        knee = knees[side]
        drop = ANKLE_UP - KNEE_UP
        shin = np.array([side * (ANKLE_OUT - KNEE_OUT), 0.0, drop])
        shin[1] = -math.sqrt(CALF**2 - shin[0] ** 2 - drop**2)
        hinge = unit(np.cross(shin, knee - hip))
        out["thigh_" + name] = axes(knee - hip, np.cross(hinge, knee - hip))
        out["calf_" + name] = axes(shin, np.cross(hinge, shin))
        out["foot_" + name] = axes([0, -math.cos(FOOT_UP), math.sin(FOOT_UP)], [0, -math.sin(FOOT_UP), -math.cos(FOOT_UP)])
        at["thigh_" + name], at["calf_" + name], at["foot_" + name] = hip, knee, knee + shin
    return at, out


PARTS = ["hips", "spine1", "spine2", "chest", "neck", "head", "collar_l", "upperarm_l", "forearm_l", "hand_l", "collar_r", "upperarm_r",
         "forearm_r", "hand_r", "thigh_l", "calf_l", "foot_l", "thigh_r", "calf_r", "foot_r"]


def quaternion(m):
    k = np.array([[m[0, 0] - m[1, 1] - m[2, 2], 0, 0, 0], [m[0, 1] + m[1, 0], m[1, 1] - m[0, 0] - m[2, 2], 0, 0],
                  [m[0, 2] + m[2, 0], m[1, 2] + m[2, 1], m[2, 2] - m[0, 0] - m[1, 1], 0],
                  [m[2, 1] - m[1, 2], m[0, 2] - m[2, 0], m[1, 0] - m[0, 1], m[0, 0] + m[1, 1] + m[2, 2]]])
    values, vectors = np.linalg.eigh(k)  # reads the lower half
    return vectors[:, -1]


def table():
    """The keys: the hips' place in ten thousandths of a leg's length, each part's quaternion in ten thousandths, then the
    left wrist's place and the right one's in hundredths of a unit."""
    rows, before = [], {}
    for key in range(KEYS):
        at, out = pose(key / KEYS)
        row = [int(round(v / (THIGH + CALF) * 10000)) for v in at["hips"]]
        for name in PARTS:
            q = quaternion(out[name])
            q = -q if (before[name] @ q if name in before else q[3]) < 0 else q  # no key's is the far way round from the last
            before[name] = q
            row += [int(round(v * 10000)) for v in q]
        rows.append(row + [int(round(v * 100)) for name in ("hand_l", "hand_r") for v in at[name]])
    for i, name in enumerate(PARTS):
        first, last = (np.array(r[3 + i * 4:7 + i * 4]) for r in (rows[0], rows[-1]))
        if first @ last <= 0:
            sys.exit(f"{name} turns the far way round where the round closes")
    return rows


if __name__ == "__main__":
    sys.stdout.reconfigure(newline="\n")
    print(f"""#pragma once

#include <array>
#include <cstdint>

// The crawl a downed player is shown in (CrawlPose.h): on hands and knees. The motion is this project's own, worked out by
// tools/crawl-clip.py from a gait's numbers and from no animation file. Written by that script: don't change it by hand.
namespace CrawlClip
{{
	inline constexpr std::size_t KEYS = {KEYS};
	inline constexpr std::size_t PARTS = {len(PARTS)};
	inline constexpr float       STRIDE = {STRIDE:.1f}f;  // game units the body goes in one round: what lies on the ground goes back by it

	// How high a knee's joint and a wrist's are over the ground when what is around them lies on it. In every key one knee
	// and one wrist are that high and the others no lower, on the skeleton the script has. CrawlPose::Lay sees to it on the
	// game's own.
	inline constexpr float KNEE = {KNEE_UP:.1f}f;
	inline constexpr float WRIST = {WRIST_UP:.1f}f;
	inline constexpr float ANKLE = {ANKLE_UP:.1f}f;  // a shin lies back from its knee down to this

	// A key: the hips' place in ten thousandths of a leg's length, each part's turn (x, y, z, w) in ten thousandths, then
	// the left wrist's place and the right one's in hundredths of a unit. All in the actor's space.
	inline constexpr std::array<std::array<std::int16_t, 3 + PARTS * 4 + 6>, KEYS> TABLE{{ {{""")
    for row in table():
        print("\t\t{ " + ", ".join(map(str, row)) + " },")
    print("""	} };
}""")
