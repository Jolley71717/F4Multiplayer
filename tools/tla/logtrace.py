#!/usr/bin/env python3
"""Does a real run fit the TLA+ model of item pickups? (specs/tla/README.md, "Checking a real run")

Reads the "[tla]" lines of a run's logs (each game's plugin log; the server's lines are in the host's plugin log when a
game hosts, or in the dedicated server's log), writes them as a TLA+ module of per-process event sequences
(ItemPickupTraceLog.tla) and has TLC look for a behaviour of specs/tla/ItemPickup.tla that takes exactly those steps
(specs/tla/ItemPickupTrace.tla), with any of the steps no log shows in between.

    tools/tla/logtrace.py host.log vm.log            # the games in that order: game 1, game 2
    tools/tla/logtrace.py host.log vm.log server.log # a dedicated server's log as well
    tools/tla/logtrace.py --samples                  # the hand-written logs of specs/tla/trace (CI runs this)

It says one of:
    pass    the run fits the model, and ends clean (no item keepable in two games; at rest, none in two places or none)
    misfit  no behaviour of the model takes these steps: the first event that doesn't fit is named (a code change the
            model doesn't know, a bug, or a log line missing)
    dupe    the run fits, but every behaviour that fits ends with an item in two places (or lost): a dupe the model
            explains, step by step (--keep DIR keeps the module, and TLC's trace with -trace)
Exit code 0 for pass (or what --expect says), 1 otherwise, 2 for logs it can't read.

Environment: TLA2TOOLS (the jar, default specs/tla/tla2tools.jar), JAVA (default java). Standard library only.

What it leaves out (the model has none of it): gifts (a drop given to one player), a drop the game didn't give (a quest
item), a scrapped drop, and anything after a load (the game's record is sent again: the model has no loads). Each
drop of the run is one model item, carried on by lineage: a drop of a form our game took earlier is that item again.
"""

import argparse
import os
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))
SPECS = os.path.join(ROOT, "specs", "tla")
SAMPLES = os.path.join(SPECS, "trace")

LINE = re.compile(r"\[(\d{1,2}):(\d{2}):(\d{2})(?:[.,](\d{1,3}))?\].*?\[tla\] ([gs]) (\w+)(.*)$")
FIELD = re.compile(r"(\w+)=(\S+)")
DAY = 24 * 3600 * 1000


class LogError(Exception):
    pass


class Ev:
    """One "[tla]" line: who logged it (0: the server, g: game g), where, what."""

    def __init__(self, proc, ts, kind, fields, src):
        self.proc, self.ts, self.kind, self.f, self.src = proc, ts, kind, fields, src
        # what goes to TLC
        self.e, self.n, self.i, self.p, self.a, self.b, self.r = kind, 0, 0, 0, (), (), ""

    def where(self):
        who = "the server" if self.proc == 0 else f"game {self.proc}"
        return f"{who}, {self.src}"


def read(paths):
    """The [tla] lines of each log: (game files in order, server events)."""
    games, server = [], []
    server_file = None
    for path in paths:
        mine, last, wrap = [], None, 0
        name = os.path.basename(path)
        with open(path, encoding="utf-8", errors="replace") as fh:
            for no, line in enumerate(fh, 1):
                m = LINE.search(line)
                if not m:
                    continue
                h, mi, s, ms, who, kind, rest = m.groups()
                ts = ((int(h) * 60 + int(mi)) * 60 + int(s)) * 1000 + int((ms or "0").ljust(3, "0"))
                if last is not None and ts + wrap < last - DAY // 2:
                    wrap += DAY  # past midnight
                ts += wrap
                last = ts
                fields = dict(FIELD.findall(rest))
                ev = Ev(None, ts, kind, fields, f"{name}:{no}")
                if who == "g":
                    mine.append(ev)
                else:
                    if server_file not in (None, name):
                        raise LogError(f"server lines in two logs ({server_file}, {name}): one server per run")
                    server_file = name
                    ev.proc = 0
                    server.append(ev)
        if mine:
            for ev in mine:
                ev.proc = len(games) + 1
            games.append(mine)
    if not games:
        raise LogError("no game's [tla] lines in these logs (a build from before the TLA+ check?)")
    if not server:
        raise LogError("no server [tla] lines: give the host's plugin log, or the dedicated server's log")
    return games, server


def ids(text):
    """A list of ids as logged ("-": none); None if the line was capped."""
    if text in (None, "-"):
        return []
    parts = text.split(",")
    if any(p.startswith("+") for p in parts):
        return None
    return parts


def build(paths, tol):
    games, server = read(paths)
    notes = []

    # Each game from its first hello on (a load before it is the game starting).
    for g, evs in enumerate(games, 1):
        first = next((k for k, ev in enumerate(evs) if ev.kind == "hello"), len(evs))
        games[g - 1] = evs[first:]

    # Players: the server's player id of each game, from its welcomes.
    player = {}
    for g, evs in enumerate(games, 1):
        for ev in evs:
            if ev.kind == "welcome":
                pid = ev.f.get("me")
                if player.get(pid, g) != g:
                    raise LogError(f"player {pid} welcomed in two games ({ev.where()})")
                player[pid] = g

    # Stop at the first event outside the model: a load (or the record sent after one), a record from another session
    # or without the list that answers it, or a capped list.
    stop = None

    def stop_at(ev, why):
        nonlocal stop
        if stop is None or ev.ts < stop[0].ts:
            stop = (ev, why)

    for evs in games:
        for ev in evs:
            if ev.kind in ("load", "record"):
                stop_at(ev, "a load (outside the model)")
                break
            if ev.kind in ("welcome", "list") and (ids(ev.f.get("made")) is None or ids(ev.f.get("took")) is None
                                                    or ids(ev.f.get("drops")) is None):
                stop_at(ev, "a list too long to log")
                break
    for ev in server:
        if ev.kind == "record":
            made, took = ids(ev.f.get("made")), ids(ev.f.get("took"))
            if made is None or took is None:
                stop_at(ev, "a record too long to log")
                break
            if ev.f.get("list") == "0":
                stop_at(ev, "a record answered without a list (sooner than DROP_LIST_INTERVAL: outside the model)")
                break
            if ev.f.get("session") == "0" and (made or took):
                stop_at(ev, "a record from another session (outside the model)")
                break
    if stop:
        cut = stop[0].ts
        games = [[ev for ev in evs if ev.ts < cut] for evs in games]
        server = [ev for ev in server if ev.ts < cut]
        notes.append(f"stopped at {stop[0].where()}: {stop[1]}")

    def game_of(pid, ev):
        if pid in (None, "0"):
            return 0
        if pid not in player:
            raise LogError(f"{ev.where()}: player {pid} has no log here (give every game's plugin log)")
        return player[pid]

    # Server lines: a leave then a hello again from the same player is one step (the hello again leaves first).
    folded = []
    for k, ev in enumerate(server):
        nxt = server[k + 1] if k + 1 < len(server) else None
        if (ev.kind == "leave" and nxt is not None and nxt.kind == "hello" and nxt.f.get("again") == "1"
                and nxt.f.get("player") == ev.f.get("player")):
            continue
        folded.append(ev)
    server = folded

    # Drops: the server's drop id of each nonce, and the drops the model leaves out.
    nonce_of = {}
    out = set()
    for ev in server:
        if ev.kind == "report":
            if ev.f.get("drop", "0") != "0":
                nonce_of[ev.f["drop"]] = ev.f["nonce"]
            if ev.f.get("gift") == "1" or ev.f.get("result") in ("refused", "invalid"):
                out.add(ev.f["nonce"])
    for evs in games:
        for ev in evs:
            if ev.kind == "placed" and ev.f.get("drop", "0") != "0":
                nonce_of.setdefault(ev.f["drop"], ev.f["nonce"])
            if ev.kind == "unreported" and ev.f.get("why") == "notgiven":
                out.add(ev.f["nonce"])
    for evs in games:
        for ev in evs:
            if ev.kind == "scrap" and ev.f.get("drop") in nonce_of:
                out.add(nonce_of[ev.f["drop"]])

    timeline = sorted((ev for evs in games + [server] for ev in evs), key=lambda ev: ev.ts)
    model = {}
    for ev in timeline:
        if ev.kind == "drop" and ev.f["nonce"] not in out:
            if ev.f["nonce"] in model:
                raise LogError(f"{ev.where()}: nonce {ev.f['nonce']} dropped twice")
            model[ev.f["nonce"]] = len(model) + 1
    unknown = {d for d, nonce in nonce_of.items() if nonce not in model and nonce not in out}
    if unknown:
        notes.append(f"{len(unknown)} drop(s) no game's log shows being dropped (before the logs?): left out")

    def mid_nonce(nonce):
        return model.get(nonce)

    def mid_drop(drop):
        return model.get(nonce_of.get(drop)) if drop not in (None, "0") else None

    def mids_nonce(text):
        return tuple(sorted(x for x in (mid_nonce(v) for v in ids(text)) if x))

    def mids_drop(text):
        return tuple(sorted(x for x in (mid_drop(v) for v in ids(text)) if x))

    # Items by lineage: a drop of a form a game holds (it took it, or it came back) is that item again.
    items = []  # (form, first owner)
    holder = {}  # item -> game holding it, or None while it is dropped
    item_of = {}  # model drop -> item
    for ev in timeline:
        if ev.kind == "drop" and ev.f["nonce"] in model:
            g, form = ev.proc, ev.f.get("base")
            mine = [k for k, (f, _) in enumerate(items, 1) if f == form and holder.get(k) == g]
            if mine:
                item = mine[0]
            else:
                items.append((form, g))
                item = len(items)
            holder[item] = None
            item_of[model[ev.f["nonce"]]] = item
        elif ev.kind == "unreported" and ev.f.get("why") == "gone" and ev.f["nonce"] in model:
            holder[item_of[model[ev.f["nonce"]]]] = ev.proc
        elif ev.kind == "placed" and ev.f.get("result") == "kept" and mid_drop(ev.f.get("drop")):
            holder[item_of[mid_drop(ev.f["drop"])]] = ev.proc
        elif ev.kind == "claim" and ev.f.get("op") == "take" and ev.f.get("result") == "granted" \
                and mid_drop(ev.f.get("drop")):
            holder[item_of[mid_drop(ev.f["drop"])]] = game_of(ev.f.get("player"), ev)

    # The events TLC matches.
    logs = []
    for g, evs in enumerate(games, 1):
        seq = []
        for ev in evs:
            k = ev.kind
            if k == "hello":
                if ev.f.get("proof") == "1":
                    continue
            elif k == "welcome":
                ev.a, ev.b = mids_nonce(ev.f.get("made")), mids_drop(ev.f.get("took"))
            elif k == "drop":
                if ev.f["nonce"] not in model:
                    continue
                ev.n = model[ev.f["nonce"]]
                ev.i = item_of[ev.n]
            elif k in ("report", "unreported"):
                if ev.f["nonce"] not in model or (k == "unreported" and ev.f.get("why") != "gone"):
                    continue
                ev.n = model[ev.f["nonce"]]
            elif k == "press":
                if not mid_drop(ev.f.get("drop")):
                    continue
                ev.n = mid_drop(ev.f["drop"])
                if ev.f.get("unblocked") == "1":
                    ev.e, ev.r = "unblocked", "claim" if ev.f.get("claim") == "1" else "noclaim"
                else:
                    ev.e = "claim"
            elif k in ("took", "takefail"):
                if not mid_drop(ev.f.get("drop")):
                    continue
                ev.n = mid_drop(ev.f["drop"])
            elif k == "placed":
                if ev.f.get("result") == "refused" or not mid_drop(ev.f.get("drop")):
                    continue
                ev.n, ev.r = mid_drop(ev.f["drop"]), ev.f.get("result", "")
            elif k == "gone":
                if not mid_drop(ev.f.get("drop")):
                    continue
                ev.n, ev.p = mid_drop(ev.f["drop"]), game_of(ev.f.get("taker"), ev)
            elif k == "take":
                # StartTake's answer to the kDropGone just logged
                if seq and seq[-1].kind == "gone" and seq[-1].f.get("drop") == ev.f.get("drop"):
                    seq[-1].r = ev.f.get("result", "")
                continue
            elif k == "list":
                ev.a = mids_drop(ev.f.get("drops"))
            elif k == "reset":
                t = mid_drop(ev.f.get("take"))
                ev.n, ev.r = (t, ev.f.get("result", "")) if t else (0, "none")
            else:
                continue  # scrap: left out above
            seq.append(ev)
        logs.append(seq)
    seq = []
    for ev in server:
        k = ev.kind
        ev.p = game_of(ev.f.get("player"), ev)
        if k in ("hello", "leave"):
            pass
        elif k == "report":
            if ev.f["nonce"] not in model:
                continue
            ev.n, ev.r = model[ev.f["nonce"]], ev.f.get("result", "")
        elif k == "claim":
            if not mid_drop(ev.f.get("drop")):
                continue
            ev.e, ev.n, ev.r = ev.f.get("op", ""), mid_drop(ev.f["drop"]), ev.f.get("result", "")
        elif k == "record":
            ev.a, ev.b = mids_nonce(ev.f.get("made")), mids_drop(ev.f.get("took"))
        else:
            continue
        seq.append(ev)
    logs.insert(0, seq)

    claims = sum(1 for s in logs[1:] for ev in s if ev.e == "claim" or (ev.e == "unblocked" and ev.r == "claim"))
    disc = sum(1 for s in logs for ev in s if ev.e in ("reset", "leave"))
    info = dict(games=len(games), items=items, drops=len(model), claims=claims + 1, disc=disc + 1, tol=tol)
    return logs, info, notes


def tla_set(xs):
    return "{" + ", ".join(str(x) for x in xs) + "}"


def tla_module(logs, info, upto, sources):
    base = min((s[0].ts for s in logs if s), default=0)
    procs = range(len(logs))

    def rec(ev):
        return (f'[e |-> "{ev.e}", n |-> {ev.n}, i |-> {ev.i}, p |-> {ev.p}, a |-> {tla_set(ev.a)}, '
                f'b |-> {tla_set(ev.b)}, r |-> "{ev.r}", ts |-> {ev.ts - base}]')

    def per_proc(values):
        arms = " [] ".join(f"p = {p} -> {values[p]}" for p in procs)
        return f"[p \\in 0..{len(logs) - 1} |-> CASE {arms}]"

    seqs = []
    for p in procs:
        last = len(logs[p]) - 1
        body = "\n      ".join(f"{rec(ev)}{'' if k == last else ','}   \\* {ev.where()}"
                               for k, ev in enumerate(logs[p]))
        seqs.append(f"<<\n      {body}\n    >>" if logs[p] else "<< >>")
    out = [
        "---------------------------- MODULE ItemPickupTraceLog ----------------------------",
        f"\\* Written by tools/tla/logtrace.py from {', '.join(sources)}: one sequence of events per process",
        "\\* (0: the server, g: game g). Read by ItemPickupTrace.tla.",
        "EXTENDS Naturals, Sequences",
        "",
        f"TrPlayers == 1..{info['games']}",
        f"TrItems == 1..{len(info['items'])}",
        f"TrOwner == <<{', '.join(str(g) for _, g in info['items'])}>>   \\* forms: "
        + (", ".join(f or "?" for f, _ in info["items"]) or "none"),
        f"TrDrops == {info['drops']}",
        f"TrClaims == {info['claims']}",
        f"TrDisc == {info['disc']}",
        f"TrTol == {info['tol']}",
        f"TrUpto == {per_proc([upto[p] for p in procs])}",
        "TrLog == [p \\in 0..%d |->\n    CASE %s]" % (
            len(logs) - 1, "\n      [] ".join(f"p = {p} -> {seqs[p]}" for p in procs)),
        "=" * 84,
        "",
    ]
    return "\n".join(out)


def tlc(work, invariant, timeout):
    jar = os.environ.get("TLA2TOOLS") or os.path.join(SPECS, "tla2tools.jar")
    java = os.environ.get("JAVA") or "java"
    cfg = os.path.join(work, f"{invariant}.cfg")
    with open(os.path.join(SPECS, "ItemPickupTrace.cfg"), encoding="utf-8") as fh:
        text = fh.read()
    with open(cfg, "w", encoding="utf-8") as fh:
        fh.write(text.replace("INVARIANT TraceDone", f"INVARIANT {invariant}"))
    cmd = [java, "-XX:+UseParallelGC", "-Xmx2g", "-cp", jar, "tlc2.TLC", "-workers", "auto", "-nowarning",
           "-metadir", os.path.join(work, "states"), "-config", cfg, "ItemPickupTrace.tla"]
    try:
        res = subprocess.run(cmd, cwd=work, capture_output=True, text=True, timeout=timeout)
    except subprocess.TimeoutExpired:
        raise LogError(f"TLC took longer than {timeout} s (try a smaller --tol, or a shorter run)")
    text = res.stdout + res.stderr
    with open(os.path.join(work, f"{invariant}.out"), "w", encoding="utf-8") as fh:
        fh.write(text)
    if f"Invariant {invariant} is violated" in text:
        return True
    if "No error has been found" in text:
        return False
    sys.stderr.write(text[-4000:])
    raise LogError(f"TLC failed (exit {res.returncode})")


def check(paths, tol, keep=None, timeout=1800, quiet=False):
    """("pass" | "misfit" | "dupe", what to say)."""
    logs, info, notes = build(paths, tol)
    sources = [os.path.basename(p) for p in paths]
    order = sorted((ev for s in logs for ev in s), key=lambda ev: ev.ts)
    work = keep or tempfile.mkdtemp(prefix="logtrace-")
    os.makedirs(work, exist_ok=True)
    try:
        for f in ("ItemPickup.tla", "ItemPickupTrace.tla"):
            shutil.copy(os.path.join(SPECS, f), work)

        def upto(k):
            u = [0] * len(logs)
            for ev in order[:k]:
                u[ev.proc] += 1
            return u

        def fits(k, invariant="TraceDone"):
            with open(os.path.join(work, "ItemPickupTraceLog.tla"), "w", encoding="utf-8") as fh:
                fh.write(tla_module(logs, info, upto(k), sources))
            return tlc(work, invariant, timeout)

        counts = ", ".join([f"server {len(logs[0])}"] + [f"game {g} {len(logs[g])}" for g in range(1, len(logs))])
        head = (f"{len(order)} events ({counts}), {info['drops']} drops, {len(info['items'])} items"
                + "".join(f"; {n}" for n in notes))
        if fits(len(order)):
            if fits(len(order), "NoCleanEnd"):
                return "pass", f"pass: the run fits the model and ends clean ({head})"
            return "dupe", (f"dupe: the run fits the model, and every behaviour of the model that fits it ends with "
                            f"an item in two places or in none ({head}). --keep DIR keeps the module to trace it")
        lo, hi = 0, len(order)  # order[:lo] fits, order[:hi] doesn't
        while hi - lo > 1:
            mid = (lo + hi) // 2
            if fits(mid):
                lo = mid
            else:
                hi = mid
        bad = order[hi - 1]
        return "misfit", (f"misfit: the first {lo} events fit the model; event {hi} doesn't: {bad.where()}: "
                          f"{bad.kind} {' '.join(f'{k}={v}' for k, v in bad.f.items())} ({head})")
    finally:
        if not keep:
            shutil.rmtree(work, ignore_errors=True)


def samples(tol):
    """specs/tla/trace/samples.txt: "<dir> <pass|misfit|dupe>" per line; each dir's *.log, games in name order."""
    bad = 0
    with open(os.path.join(SAMPLES, "samples.txt"), encoding="utf-8") as fh:
        rows = [line.split() for line in fh if line.strip() and not line.startswith("#")]
    for name, want in rows:
        d = os.path.join(SAMPLES, name)
        logs = sorted(os.path.join(d, f) for f in os.listdir(d) if f.endswith(".log"))
        got, say = check(logs, tol)
        ok = got == want
        bad += not ok
        print(f"{'ok  ' if ok else 'FAIL'} {name}: expected {want}, got {say}")
    return 1 if bad else 0


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("logs", nargs="*", help="each game's plugin log (games in this order), and the server's if apart")
    ap.add_argument("--samples", action="store_true", help="check specs/tla/trace's sample logs")
    ap.add_argument("--tol", type=int, default=1000, help="how far apart the logs' clocks may be, ms (default 1000)")
    ap.add_argument("--expect", choices=["pass", "misfit", "dupe"], default="pass")
    ap.add_argument("--keep", help="keep the TLA+ module and TLC's output in this directory")
    ap.add_argument("--timeout", type=int, default=1800, help="seconds for each TLC run")
    args = ap.parse_args()
    try:
        if args.samples:
            return samples(args.tol)
        if not args.logs:
            ap.error("give the run's logs, or --samples")
        got, say = check(args.logs, args.tol, args.keep, args.timeout)
    except LogError as err:
        print(f"logtrace: {err}", file=sys.stderr)
        return 2
    print(say)
    return 0 if got == args.expect else 1


if __name__ == "__main__":
    sys.exit(main())
