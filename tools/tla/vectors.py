#!/usr/bin/env python3
"""Test vectors for the real code from a TLA+ spec's behaviours (specs/tla/README.md, "Model-driven tests of the code").

TLC simulates the spec's generator module (specs/tla/<Spec>Gen.tla: the spec's Next plus a history of the steps the code
under test takes, printed as <<"VECTOR", history>> when a behaviour ends), and a formatter of this script turns each
distinct history into lines of a replay file that a unit test reads and replays against the real code, checking after
every step that the code agrees with the model.

    tools/tla/vectors.py ItemPickup                 # tests/ItemPickupVectors.h, the committed set F4MPTests replays
    tools/tla/vectors.py ItemPickup --traces 20000 --seed 7 --out big.txt
        # a bigger set as a text file: F4MP_TLA_VECTORS_ItemPickup=big.txt F4MPTests.exe ItemPickup replays it instead
    tools/tla/vectors.py ItemPickup --check         # exit 1 if the committed header isn't what the model gives now

Environment: TLA2TOOLS (the jar, default specs/tla/tla2tools.jar), JAVA (default java), TLC_WORKERS is ignored (one
worker, so a seed gives the same vectors on every machine). Standard library only.

Adding a spec: write specs/tla/<Spec>Gen.tla and .cfg (see ItemPickupGen.tla) and a formatter below, registered in
FORMATTERS; the replay test is the code's side (tests/ItemPickupReplayTests.cpp is the pattern).
"""

import argparse
import hashlib
import os
import subprocess
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import tlcvalue  # noqa: E402

ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))
SPECS = os.path.join(ROOT, "specs", "tla")


def configs(spec):
    """The generator's models: specs/tla/<Spec>Gen.cfg and <Spec>Gen_*.cfg."""
    return sorted(f for f in os.listdir(SPECS) if f.startswith(f"{spec}Gen") and f.endswith(".cfg")
                  and (f == f"{spec}Gen.cfg" or f.startswith(f"{spec}Gen_")))


def run_tlc(spec, cfg, traces, seed, depth):
    jar = os.environ.get("TLA2TOOLS") or os.path.join(SPECS, "tla2tools.jar")
    java = os.environ.get("JAVA") or "java"
    with tempfile.TemporaryDirectory() as meta:
        cmd = [java, "-XX:+UseParallelGC", "-Xmx1g", "-cp", jar, "tlc2.TLC", "-simulate", f"num={traces}",
               "-seed", str(seed), "-depth", str(depth), "-workers", "1", "-nowarning", "-metadir",
               os.path.join(meta, "states"), "-config", cfg, f"{spec}Gen.tla"]
        out = subprocess.run(cmd, cwd=SPECS, capture_output=True, text=True)
    text = out.stdout + out.stderr
    if "Error:" in text or out.returncode not in (0,):
        sys.stderr.write(text[-4000:])
        raise SystemExit(f"TLC failed (exit {out.returncode})")
    return tlcvalue.find_all(text, "VECTOR")


# ---- ItemPickup: the server's side (common/DropStore.h, common/Server.cpp) ----
#
# One trace per behaviour: "trace <k> <model>", then one line per server step:
#   <act> <g> <n> <made> <took> | <sIn> | <reach> | <book> | <sent to 1> ; <sent to 2>
# act    hello report placed kept take giveback record leave ignore (the message the server read, or leave: it stopped
#        hearing g); g the player (1, 2); n the drop the message names (0: none); made, took a record's sets ("-": none)
# sIn    before the step, whom the server had welcomed ("10": player 1 only)
# reach  after the step, whose game hears what the server sent in it (welcomed there, its game in the session, and no
#        hello of it waiting: what goes to a game whose new hello the server hasn't read is lost on the old connection)
# book   after the step, each drop 1..MaxDrops: n (none), o<owner> (an offer to its owner), l (lying), t<taker> (taken)
# sent   what each game was sent in the step, in order: w (welcome), p<n> (kDropPlaced), g<n>:<taker> (kDropGone, 0:
#        no taker), L<n,...> or L- (kDropList)


def _player(v):
    if v == "NoP":
        return 0
    if not str(v).startswith("p"):
        raise ValueError(f"not a player: {v!r}")
    return int(str(v)[1:])


def _ids(s):
    return ",".join(str(n) for n in sorted(s)) if s else "-"


def _msg(m):
    t = m["t"]
    if t == "welcome":
        return "w"
    if t == "dplaced":
        return f"p{m['n']}"
    if t == "gone":
        return f"g{m['n']}:{_player(m['p'])}"
    if t == "list":
        return "L" + _ids(m["a"])
    raise ValueError(f"a message the server doesn't send: {t}")


def _players(f):
    return sorted(f.keys(), key=_player)


def item_pickup(hist):
    lines = []
    for e in hist:
        m = e["m"]
        made, took = (m["a"], m["b"]) if m["t"] == "record" else (frozenset(), frozenset())
        players = _players(e["sIn"])
        sin = "".join("1" if e["sIn"][q] else "0" for q in players)
        reach = "".join("1" if e["reach"][q] else "0" for q in players)
        book = []
        for n, state in enumerate(e["book"]):
            if state == "none":
                book.append("n")
            elif state == "offer":
                book.append(f"o{_player(e['owner'][n])}")
            elif state == "lying":
                book.append("l")
            elif state == "taken":
                book.append(f"t{_player(e['taker'][n])}")
            else:
                raise ValueError(state)
        sent = " ; ".join(" ".join(_msg(x) for x in e["sent"][q]) for q in players)
        lines.append(f"{e['a']} {_player(e['g'])} {m['n']} {_ids(made)} {_ids(took)} | {sin} | {reach} | "
                     f"{' '.join(book)} | {sent}".rstrip())
    return lines


# ---- JoinSync: the games' ledger and LootSync (src/game/ContainerLedger.h, src/game/LootSync.h) and the server's
# numbering, welcome and world states (common/Server.cpp) ----
#
# One trace per behaviour: "trace <k> <model>", then one line per step of the model (every action, the games' and the
# server's):
#   <act> <g> <msg> | <sIn> | <game 1> ; <game 2> | <log> <saved> <owed> | <sent to 1> ; <sent to 2> | <reach>
# act    a game's step: make live welcome world ask cdrop rejoin; the server's: report hello gap pay write restart leave
#        (JoinSync.tla's Make RecvLive RecvWelcome RecvWorld AskGap ClientDrop Rejoin, SrvReport SrvHello SrvGap
#        SrvPayOwed SrvWrite SrvRestart ServerDrop); g the player (1 the host, 2)
# msg    what the step read, or what the game sent: R<c> (change c reported), L<i>:<c> (live: number i is change c), w
#        (welcome), W<f>:<i>=<c>,... or W<f>:- (a world state from number f), H<f> (a hello asking from f), G<f> (a gap's
#        request from f), - (none)
# sIn    before the step, whom the server had welcomed ("11": both)
# game   after the step: <state> <next> <waiting> <asked> <has>: state i (welcomed), j (hello sent), o (no link); next
#        the first number its world lacks; waiting the numbers that wait behind a gap (- none); asked the number its
#        request asked from (- none out); has the changes its world got, each as often as it got it (- none)
# log    after the step, the server's log: the change of each number from 0 (- empty); saved how much of it the session
#        file holds; owed whose world state is owed ("01": player 2's)
# sent   what each game was sent in the step, in order (a server's step only), as msg
# reach  after the step, whose game hears what the server sends


def _js_msg(m):
    t = m["t"]
    if t == "report":
        return f"R{m['c']}"
    if t == "live":
        return f"L{m['i']}:{m['c']}"
    if t == "welcome":
        return "w"
    if t == "world":
        return f"W{m['i']}:" + (",".join(f"{x[0]}={x[1]}" for x in m["s"]) or "-")
    if t == "hello":
        return f"H{m['i']}"
    if t == "gap":
        return f"G{m['i']}"
    if t == "none":
        return "-"
    raise ValueError(f"a message JoinSync doesn't have: {t}")


def _seq(f):
    """A TLC function over 1..n (printed as a sequence or a :> function) as a list."""
    if isinstance(f, list):
        return f
    return [f[k] for k in sorted(f)]


def join_sync(hist):
    lines = []
    for e in hist:
        players = _players(e["sIn0"])
        sin = "".join("1" if e["sIn0"][q] else "0" for q in players)
        games = []
        for q in players:
            state = {"in": "i", "joining": "j", "out": "o"}[e["cState"][q]]
            req = e["req"][q]
            asked = "-" if req == "NoReq" else str(req)
            has = []
            for c, k in enumerate(_seq(e["has"][q]), 1):
                has += [str(c)] * k
            games.append(f"{state} {e['next'][q]} {_ids(e['ahead'][q])} {asked} {','.join(has) or '-'}")
        log = ",".join(str(c) for c in e["log"]) or "-"
        owed = "".join("1" if e["owed"][q] else "0" for q in players)
        sent = " ; ".join(" ".join(_js_msg(x) for x in e["sent"][q]) for q in players)
        reach = "".join("1" if e["reach"][q] else "0" for q in players)
        lines.append(f"{e['a']} {_player(e['g'])} {_js_msg(e['m'])} | {sin} | {' ; '.join(games)} | {log} {e['saved']} {owed} | "
                     f"{sent} | {reach}")
    return lines


# ---- ContainerDoor: an ordinary container's moves (src/game/LootSync.h, the server's numbering) and a door's state
# (src/game/DoorShare.h, the server's refStates) ----
#
# One trace per behaviour: "trace <k> <model>", then one line per step of the model (every action, the games' and the
# server's):
#   <act> <g> <msg> | <cnt> | <inv> | <door> | <said> | <heard> | <server> | <sent to 1> ; <sent to 2>
# act    a game's step: take put changed toggle look refuse door; the server's: move report repeat (ContainerDoor.tla's
#        Take Put RecvChanged Toggle Look, RecvDoor refused or taken, SrvMove SrvReport SrvRepeat); g the player (1, 2)
# msg    what the step read, or what the game sent: m<d> (a move reported, -1 a take, +1 a put), c<d>:<p> (player p's
#        move, numbered), r<s> (a door state reported), d<s>:<p> (a door's state naming its reporter p, 0: nobody), -
# cnt    after the step, how many each game's copy of the container holds; inv how many each player carries
# door   after the step, each game's door (1 open); said what its watcher last said or took; heard what it last heard
#        (- nothing); server the server's door (- none)
# sent   what each game was sent in the step, in order (a server's step only), as msg


def _cd_who(p):
    return 0 if p == "None" else _player(p)


def _cd_msg(m):
    t = m["t"]
    if t == "move":
        return f"m{m['d']:+d}"
    if t == "changed":
        return f"c{m['d']:+d}:{_cd_who(m['p'])}"
    if t == "report":
        return f"r{m['d']}"
    if t == "door":
        return f"d{m['d']}:{_cd_who(m['p'])}"
    if t == "none":
        return "-"
    raise ValueError(f"a message ContainerDoor doesn't have: {t}")


def _cd_state(v):
    return "-" if v == "None" else str(v)


def container_door(hist):
    lines = []
    for e in hist:
        players = _players(e["cnt"])
        each = lambda f, sep=" ": sep.join(_cd_state(e[f][q]) for q in players)
        sent = " ; ".join(" ".join(_cd_msg(x) for x in e["sent"][q]) for q in players)
        lines.append(f"{e['a']} {_player(e['g'])} {_cd_msg(e['m'])} | {each('cnt')} | {each('inv')} | {each('door', '')} | "
                     f"{each('lastSent', '')} | {each('heard', '')} | {_cd_state(e['sDoor'])} | {sent}")
    return lines


FORMATTERS = {"ItemPickup": item_pickup, "JoinSync": join_sync, "ContainerDoor": container_door}


def build(spec, traces, seed, depth):
    """[(model, [lines of one trace]), ...]: each model's distinct histories, shortest first."""
    fmt = FORMATTERS[spec]
    seen = set()
    out = []
    for cfg in configs(spec):
        mine = []
        for hist in run_tlc(spec, cfg, traces, seed, depth):
            lines = fmt(hist)
            key = "\n".join(lines)
            if not lines or key in seen:
                continue
            seen.add(key)
            mine.append(lines)
        # a fixed order: the same vectors whatever order TLC printed them in
        mine.sort(key=lambda ls: (len(ls), hashlib.sha256("\n".join(ls).encode()).hexdigest()))
        out.extend((cfg[:-4], lines) for lines in mine)
    return out


def write(spec, traces_out, args):
    text = [f"# {spec}: {len(traces_out)} traces from the models specs/tla/{', '.join(configs(spec))}, each simulated by TLC "
            f"(-simulate num={args.traces}, seed {args.seed}, depth {args.depth}).",
            "# Generated by tools/tla/vectors.py; the format is described there. Not to be edited by hand."]
    for k, (cfg, lines) in enumerate(traces_out, 1):
        text.append(f"trace {k} {cfg}")
        text.extend(lines)
    return "\n".join(text) + "\n"


def as_header(spec, text):
    """The vectors as a C++ header (tests/<Spec>Vectors.h): one string per line, so the test needs no file at run time."""
    out = ["#pragma once", "",
           f"// {spec}'s test vectors: generated by tools/tla/vectors.py {spec} (the format is described there); not to be",
           "// edited by hand.", "", "#include <string_view>", "", "namespace TlaVectors", "{",
           f"\tinline constexpr std::string_view {spec}[] = {{"]
    for line in text.rstrip("\n").split("\n"):
        if '"' in line or "\\" in line:
            raise ValueError(f"a line the header can't hold: {line!r}")
        out.append(f'\t\t"{line}",')
    out += ["\t};", "}", ""]
    return "\n".join(out)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("spec", choices=sorted(FORMATTERS))
    ap.add_argument("--traces", type=int, default=400, help="behaviours TLC simulates for each model (default 400)")
    ap.add_argument("--seed", type=int, default=1)
    ap.add_argument("--depth", type=int, default=400, help="TLC's -depth: steps in a behaviour at most")
    ap.add_argument("--out", help="write the vectors as plain text to this file (for F4MP_TLA_VECTORS_<Spec>) instead of the "
                                  "committed header tests/<Spec>Vectors.h")
    ap.add_argument("--check", action="store_true", help="compare with the committed header instead of writing it")
    args = ap.parse_args()
    text = write(args.spec, build(args.spec, args.traces, args.seed, args.depth), args)
    traces = text.count("\ntrace ")
    if args.out:
        with open(args.out, "w", encoding="utf-8", newline="\n") as f:
            f.write(text)
        print(f"wrote {args.out}: {traces} traces")
        return 0
    path = os.path.join(ROOT, "tests", f"{args.spec}Vectors.h")
    header = as_header(args.spec, text)
    if args.check:
        try:
            with open(path, encoding="utf-8", newline="") as f:
                old = f.read().replace("\r\n", "\n")
        except FileNotFoundError:
            old = ""
        if old != header:
            print(f"tests/{args.spec}Vectors.h is not what the model gives now: run tools/tla/vectors.py {args.spec} and "
                  "commit it (F4MPTests then says whether the code still agrees with the model)", file=sys.stderr)
            return 1
        print(f"tests/{args.spec}Vectors.h is what the model gives ({traces} traces)")
        return 0
    with open(path, "w", encoding="utf-8", newline="\n") as f:
        f.write(header)
    print(f"wrote tests/{args.spec}Vectors.h: {traces} traces, {len(header)} bytes")
    return 0


if __name__ == "__main__":
    sys.exit(main())

