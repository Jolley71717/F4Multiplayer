#!/usr/bin/env python3
"""Which rig plans and fast lanes a change needs, from what each one ran of our code.

  pick-plans.py <old commit> <new commit> [--pr <number>]... [--also <plan>]...
                                                               the plans to run, why, and the minutes
  pick-plans.py record <plan> --dll <F4Multiplayer.dll> --commit <its commit> --minutes <n> <run map>...
                                                               a plan's record, from the files `runmap write` made in its run
  pick-plans.py selftest

A record says which lines of our code a plan ran (tools/rig/plan-runs/<plan>.txt). It comes from a build made with
`xmake f --runmap=y` (common/RunMap.h): `runmap clear` as the plan begins, `runmap write <name>` in both games as it ends. The
DLL's PDB lies beside it; llvm-symbolizer is found on PATH, in Homebrew's llvm or by $LLVM_SYMBOLIZER.

The choice: each changed line is looked up in the records, and the cheapest plans are picked in which every changed line runs
once. A plan that ran a line has not checked what it does, so these are always picked: a plan the change itself adds or alters,
the plans with the change's own number (--pr, and each "(#number)" its commits' first lines end in or name a merge by), and those
named by --also. Comments, texts, docs and tests pick nothing. The code every plan stands on (CORE) and the scripts every plan runs
(RIG) mean the whole set, once. A source file no record knows is listed as not known: nothing is picked for it. This is advice;
whoever plans the run decides.
"""
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
from bisect import bisect_right
from pathlib import Path

HERE = Path(__file__).resolve().parent
RECORDS = HERE / "plan-runs"
CORE = ("common/SessionFile.h", "src/main.cpp")
RIG = ("tools/rig/runplan.sh", "tools/rig/rigops.sh", "tools/rig/env.sh", "tools/rig/assert.sh", "tools/rig/held.sh", "tools/rig/repro/lib.sh")
CODE = re.compile(r"^(src|common)/.*\.(cpp|h|inl)$")


# ---- git --------------------------------------------------------------------------------------------------------------------
def git(repo, *args):
    return subprocess.run(["git", "-C", str(repo), *args], check=True, capture_output=True, text=True, encoding="utf-8", errors="replace").stdout


def hunks(repo, old, new):
    """{path: [(old start, old lines, new start, new lines, [removed], [added])]}, by the new path (the old one of a deleted file)."""
    out, path, was = {}, None, None
    for line in git(repo, "diff", "-U0", "--no-color", "--no-ext-diff", "-M", old, new).split("\n"):
        if line.startswith("diff --git "):
            path = was = None
        elif path is None and line.startswith("rename to "):
            out.setdefault(line[10:], [])
        elif path is None and line.startswith("--- "):
            was = line[6:].rstrip("\t") if line[4:] != "/dev/null" else None
        elif path is None and line.startswith("+++ "):
            path = line[6:].rstrip("\t") if line[4:] != "/dev/null" else was
            out.setdefault(path, [])
        elif line.startswith("@@ "):
            a, an, b, bn = re.match(r"@@ -(\d+)(?:,(\d+))? \+(\d+)(?:,(\d+))? @@", line).groups()
            out[path].append((int(a), int(an if an is not None else 1), int(b), int(bn if bn is not None else 1), [], []))
        elif path and out.get(path) and line[:1] in "-+" and line:
            out[path][-1][4 if line[0] == "-" else 5].append(line[1:])
    return out


def says_nothing(line):
    """A line without code: empty, or a // comment."""
    line = line.strip()
    return not line or line.startswith("//")


def old_lines(file_hunks):
    """The old side's lines a file's changes touch: each changed line, and for lines only added the one they follow."""
    lines = set()
    for start, count, _, _, removed, added in file_hunks:
        if all(says_nothing(x) for x in removed + added):
            continue
        lines.update(range(start, start + count) if count else [max(start, 1)])
        if count and len(added) > len(removed):
            lines.add(start + count - 1)
    return sorted(lines)


def moved(line, file_hunks):
    """Where the old side's line is on the new side; for a line changed since, the start of what took its place."""
    shift = 0
    for start, count, new_start, new_count, _, _ in file_hunks:
        if count == 0:
            if line <= start:
                break
        elif line < start:
            break
        elif line < start + count:
            return max(new_start, 1)
        shift += new_count - count
    return line + shift


# ---- records ----------------------------------------------------------------------------------------------------------------
class Record:
    def __init__(self, plan, commit, minutes, files):
        self.plan, self.commit, self.minutes = plan, commit, minutes
        self.files = files  # {path: ({line: ran})}, a line each block of ours starts at
        self.sorted = {p: sorted(b) for p, b in files.items()}

    def ran(self, path, line):
        """Whether the plan ran the block this line is in: the last that starts at it or before."""
        starts = self.sorted.get(path)
        if not starts:
            return False
        i = bisect_right(starts, line)
        return self.files[path][starts[max(i - 1, 0)]]

    def text(self):
        out = [f"plan {self.plan}", f"commit {self.commit}", f"minutes {self.minutes}"]
        for path in sorted(self.files):
            marks, last = [], None
            for line in self.sorted[path]:  # +<line>: from here on it ran; -<line>: from here on it didn't
                ran = self.files[path][line]
                if ran != last:
                    marks.append(("+" if ran else "-") + str(line))
                    last = ran
            out.append(f"{path} {' '.join(marks)}")
        return "\n".join(out) + "\n"

    @staticmethod
    def parse(text):
        head, files = {}, {}
        for line in text.splitlines():
            key, _, rest = line.partition(" ")
            if key in ("plan", "commit", "minutes"):
                head[key] = rest
            elif key:
                files[key] = {int(m[1:]): m[0] == "+" for m in rest.split()}
        return Record(head["plan"], head["commit"], int(head["minutes"]), files)


def load_records(folder):
    return [Record.parse(p.read_text(encoding="utf-8")) for p in sorted(Path(folder).glob("*.txt"))]


# ---- the choice --------------------------------------------------------------------------------------------------------------
def cheapest(wanted, runs, minutes, already=()):
    """Plans in which each of `wanted` runs once: the most new lines for a minute first, then any no longer needed left out."""
    left = set(wanted) - set().union(*(runs[p] for p in already if p in runs), set())
    picked = []
    while left:
        best = max(sorted(runs), key=lambda p: (len(runs[p] & left) / max(minutes[p], 1), -minutes[p]))
        if not runs[best] & left:
            break
        picked.append(best)
        left -= runs[best]
    for plan in sorted(picked, key=lambda p: -minutes[p]):
        others = set().union(*(runs[p] for p in [*picked, *already] if p != plan and p in runs), set())
        if set(wanted) & runs[plan] <= others:
            picked.remove(plan)
    return picked, left


def uses(repo, new, script):
    """The plans at that commit that run a script of tools/rig/repro."""
    found = subprocess.run(["git", "-C", str(repo), "grep", "-lF", f"run repro/{script}", new, "--", "tools/rig/plans"], capture_output=True, text=True).stdout
    return [Path(x.split(":", 1)[1]).stem for x in found.splitlines()]


def numbered(repo, old, new, numbers=()):
    """{plan: number}: the plans at `new` named after the change's pull requests (1091.plan, 1091-moves.plan)."""
    numbers = {str(n) for n in numbers}
    for subject in git(repo, "log", "--format=%s", f"{old}..{new}").splitlines():
        numbers.update(m[1] for m in re.finditer(r"\(#(\d+)\)(?=:|$)", subject))
    names = [Path(p).stem for p in git(repo, "ls-tree", "--name-only", new, "tools/rig/plans/").splitlines() if p.endswith(".plan")]
    return {n: m[0] for n in names if (m := re.match(r"\d+", n)) and m[0] in numbers}


def pick(repo, old, new, records, also=(), numbers=()):
    """{"plans": {plan: [reasons]}, "whole": [reasons], "unrun" and "not known": [(path, line)], "minutes": n}"""
    changes = hunks(repo, old, new)
    by_plan = {r.plan: r for r in records}
    since = {r.commit: None for r in records}
    for commit in since:
        since[commit] = hunks(repo, old, commit)  # from the change's old side to the record's lines
    plans, whole, wanted, not_known = {}, [], set(), set()
    for plan in also:
        plans.setdefault(plan, []).append("asked for")
    for plan, number in numbered(repo, old, new, numbers).items():
        plans.setdefault(plan, []).append(f"it is #{number}'s own")
    for path, file_hunks in changes.items():
        gone = subprocess.run(["git", "-C", str(repo), "cat-file", "-e", f"{new}:{path}"], capture_output=True).returncode != 0
        if path in RIG:
            whole.append(f"{path}: every plan runs it")
        elif m := re.match(r"tools/rig/plans/(.+)\.plan$", path):
            if not gone:
                plans.setdefault(m[1], []).append("the change adds or alters it")
        elif m := re.match(r"tools/fastlane/(.+\.lane)$", path):
            if not gone:
                plans.setdefault(m[1], []).append("the change adds or alters it")
        elif m := re.match(r"tools/rig/repro/(.+\.sh)$", path):
            for plan in uses(repo, new, m[1]):
                plans.setdefault(plan, []).append(f"runs {m[1]}, which changed")
        elif CODE.match(path):
            lines = old_lines(file_hunks)
            if not lines:
                continue
            if path in CORE:
                whole.append(f"{path}: every plan stands on it")
            elif not any(path in r.files for r in records):
                not_known.update((path, line) for line in lines)
            else:
                wanted.update((path, line) for line in lines)
    runs = {r.plan: {(p, n) for p, n in wanted if r.ran(p, moved(n, since[r.commit].get(p, [])))} for r in records}
    minutes = {r.plan: r.minutes for r in records}
    picked, unrun = cheapest(wanted, runs, minutes, [p for p in plans if p in by_plan])
    for plan in picked:
        files = sorted({p for p, _ in runs[plan]})
        plans.setdefault(plan, []).append("runs the change in " + ", ".join(files))
    if whole:
        for plan in by_plan:
            plans.setdefault(plan, []).append("the whole set")
    return {"plans": plans, "whole": whole, "unrun": sorted(unrun), "not known": sorted(not_known), "minutes": sum(minutes.get(p, 0) for p in plans),
            "unknown": sorted(p for p in plans if p not in minutes)}


def say(repo, new, result, records, out=print):
    if result["whole"]:
        out("The whole set, once:")
        for why in result["whole"]:
            out(f"  {why}")
        if not records:
            out("  (no records yet: every plan of tools/rig/plans that a release runs)")
    if not result["plans"] and not result["whole"]:
        out("No plan picked." if result["unrun"] or result["not known"] else "No plan: nothing a plan runs has changed.")
    minutes = {r.plan: r.minutes for r in records}
    for plan, why in sorted(result["plans"].items()):
        out(f"  {plan:<20} {str(minutes.get(plan, '?')) + ' min':>8}  {'; '.join(why)}")
    if result["plans"]:
        out(f"{len(result['plans'])} to run, {result['minutes']} minutes" + (f", and {', '.join(result['unknown'])} (no time known)" if result["unknown"] else ""))
    for key, title in (("unrun", "Changed code that no plan with a record runs:"), ("not known", "Not known, no record covers it (whoever plans the run decides):")):
        by_file = {}
        for path, line in result[key]:
            by_file.setdefault(path, []).append(line)
        if by_file:
            out(title)
        for path, lines in by_file.items():
            out(f"  {path}, the old line{'s' if len(lines) > 1 else ''} {', '.join(map(str, lines[:12]))}{' ...' if len(lines) > 12 else ''}")
    for commit in sorted({r.commit for r in records}):
        behind = subprocess.run(["git", "-C", str(repo), "rev-list", "--count", f"{commit}..{new}"], capture_output=True, text=True).stdout.strip()
        out(f"Records of {commit[:10]} are {behind or '?'} commits behind: {sum(r.commit == commit for r in records)} plan(s)")


# ---- making a record ----------------------------------------------------------------------------------------------------------
def read_map(text):
    """{address: ran} of a file `runmap write` made; refused when it was cut short."""
    lines = text.splitlines()
    head = re.fullmatch(r"runmap 1 blocks=(\d+)", lines[0] if lines else "")
    if not head or len(lines) - 1 != int(head[1]):
        raise SystemExit("not a whole run map")
    out = {}
    for line in lines[1:]:
        at, ran, *_ = line.split()
        out[int(at, 16)] = out.get(int(at, 16), False) or ran == "1"
    return out


def our_path(path):
    m = re.search(r"(?:^|/)((?:src|common)/[^:]*)$", path.replace("\\", "/"))
    return m[1] if m and "/lib/" not in path.replace("\\", "/") else None


def symbolizer():
    for path in (os.environ.get("LLVM_SYMBOLIZER"), shutil.which("llvm-symbolizer"), "/opt/homebrew/opt/llvm/bin/llvm-symbolizer", r"C:\Program Files\LLVM\bin\llvm-symbolizer.exe"):
        if path and Path(path).is_file():
            return path
    raise SystemExit("llvm-symbolizer isn't found (set LLVM_SYMBOLIZER)")


def places(dll, addresses):
    """[(address, [(path, line)])]: where each address is in our sources, the functions it was inlined into as well."""
    done = subprocess.run([symbolizer(), f"--obj={dll}", "--relative-address", "--output-style=JSON"], input="\n".join(f"0x{a:x}" for a in addresses) + "\n",
                          check=True, capture_output=True, text=True, encoding="utf-8", errors="replace")
    for address, line in zip(addresses, done.stdout.splitlines()):
        frames = json.loads(line).get("Symbol", [])
        yield address, [(p, f["Line"]) for f in frames if (p := our_path(f.get("FileName", ""))) and f.get("Line")]


def make_record(plan, commit, minutes, maps, where):
    ran = {}
    for one in maps:
        for address, yes in one.items():
            ran[address] = ran.get(address, False) or yes
    files = {}
    for address, spots in where(sorted(ran)):
        for path, line in spots:
            blocks = files.setdefault(path, {})
            blocks[line] = blocks.get(line, False) or ran[address]
    if not files:
        raise SystemExit("no address is in our sources: is the DLL's PDB beside it, and is it the DLL that ran?")
    return Record(plan, commit, minutes, files)


# ---- selftest -------------------------------------------------------------------------------------------------------------------
def selftest():
    failed = 0

    def check(name, got, want):
        nonlocal failed
        ok = got == want
        failed += not ok
        print(("ok     " if ok else "FAILED ") + name + ("" if ok else f": {got!r}, not {want!r}"))

    with tempfile.TemporaryDirectory() as tmp:
        repo = Path(tmp)
        git(repo, "init", "-q")

        def commit(**files):
            for name, text in files.items():
                path = repo / name.replace("__", "/").replace("_DOT_", ".").replace("_DASH_", "-")
                path.parent.mkdir(parents=True, exist_ok=True)
                if text is None:
                    path.unlink()
                else:
                    path.write_text(text, encoding="utf-8")
            git(repo, "add", "-A")
            git(repo, "-c", "user.name=t", "-c", "user.email=t@example.com", "-c", "commit.gpgsign=false", "commit", "-qm", "x", "--allow-empty")
            return git(repo, "rev-parse", "HEAD").strip()

        body = [f"line {n};" for n in range(1, 41)]
        text = lambda lines: "\n".join(lines) + "\n"
        a = commit(src__A_DOT_cpp=text(body), src__B_DOT_cpp=text(body), common__Protocol_DOT_h="x;\n", tools__rig__plans__one_DOT_plan="run repro/x.sh\n",
                   tools__rig__repro__x_DOT_sh="a\n")
        # blocks begin at 1, 11, 21 and 31
        block = lambda *ran: {n: n in ran for n in (1, 11, 21, 31)}
        one = Record("one", a, 10, {"src/A.cpp": block(1, 11), "src/B.cpp": block()})
        two = Record("two", a, 5, {"src/A.cpp": block(11), "src/B.cpp": block(21)})
        three = Record("three", a, 30, {"src/A.cpp": block(1, 11, 21), "src/B.cpp": block(1, 11, 21)})
        records = [one, two, three]
        chosen = lambda old, new, **more: sorted(pick(repo, old, new, records, **more)["plans"])
        edit = lambda n, with_="other;": body[:n - 1] + [with_] + body[n:]

        check("a record reads back as it was written", Record.parse(one.text()).ran("src/A.cpp", 15), True)
        check("a record's first block that didn't run", Record.parse(one.text()).ran("src/A.cpp", 25), False)

        b = commit(src__A_DOT_cpp=text(edit(15)))
        check("the cheapest plan that ran the line", chosen(a, b), ["two"])
        check("a plan asked for that ran it is enough", chosen(a, b, also=["one"]), ["one"])
        c = commit(src__A_DOT_cpp=text(edit(5)))
        check("only what changed between the two", chosen(a, c), ["one"])
        d = commit(src__A_DOT_cpp=text(edit(35)))
        r = pick(repo, a, d, records)
        check("a line no plan ran picks none, and is named", (sorted(r["plans"]), r["unrun"]), ([], [("src/A.cpp", 35)]))
        e = commit(src__A_DOT_cpp=text(body[:15] + ["added;"] + body[15:]))
        check("a line only added goes by the one before it", chosen(a, e), ["two"])
        f = commit(src__A_DOT_cpp=text(["new;"] * 20 + body))
        g = commit(src__A_DOT_cpp=text(["new;"] * 20 + edit(15)))
        check("lines that moved since the record", chosen(f, g), ["two"])
        h = commit(src__A_DOT_cpp=text(["new;"] * 20 + edit(15, "// said"))); i = commit(src__A_DOT_cpp=text(["new;"] * 20 + edit(15, "// said else")))
        check("a comment picks nothing", (chosen(h, i), pick(repo, h, i, records)["unrun"]), ([], []))
        j = commit(src__A_DOT_cpp=text(edit(25)), src__B_DOT_cpp=text(edit(25)))
        k = commit(src__A_DOT_cpp=text(body), src__B_DOT_cpp=text(body))
        check("one dear plan that runs it all, not two", chosen(k, j), ["three"])
        m = commit(common__SessionFile_DOT_h="y;\n")
        check("the core means the whole set", (chosen(k, m), pick(repo, k, m, records)["minutes"]), (["one", "three", "two"], 45))
        n = commit(src__New_DOT_cpp="x;\n")
        r = pick(repo, m, n, records)
        check("a file no record knows is named, and picks nothing", (sorted(r["plans"]), r["whole"], r["not known"]), ([], [], [("src/New.cpp", 1)]))
        check("without any record the code is not known", (lambda x: (x["plans"], x["whole"], len(x["not known"])))(pick(repo, a, b, [])), ({}, [], 1))
        said = []
        say(repo, n, r, records, said.append)
        check("and it says so", [x for x in said if "ot known" in x or "whole" in x], ["Not known, no record covers it (whoever plans the run decides):"])
        four = Record("four", a, 1, {"common/Protocol.h": {1: True}})
        proto = commit(common__Protocol_DOT_h="y;\n")
        check("the protocol goes by its records", sorted(pick(repo, n, proto, [*records, four])["plans"]), ["four"])
        commit(tools__rig__plans__77_DOT_plan="x\n", tools__rig__plans__77_DASH_far_DOT_plan="x\n", tools__rig__plans__771_DOT_plan="x\n")
        n = commit()
        check("the plans with the change's number", chosen(n, commit(docs__Y_DOT_md="x\n"), numbers=["77"]), ["77", "77-far"])
        git(repo, "-c", "user.name=t", "-c", "user.email=t@example.com", "-c", "commit.gpgsign=false", "commit", "-qm", "Merge x (#77): y", "--allow-empty")
        check("the number out of a merge's first line", chosen(n, "HEAD"), ["77", "77-far"])
        n = git(repo, "rev-parse", "HEAD").strip()
        o = commit(docs__X_DOT_md="x\n", tests__T_DOT_cpp="x;\n")
        check("docs and tests pick nothing", chosen(n, o), [])
        p = commit(tools__rig__repro__x_DOT_sh="b\n")
        check("a script's plans run when it changes", chosen(o, p), ["one"])
        q = commit(tools__rig__plans__new_DOT_plan="x\n", tools__rig__plans__one_DOT_plan=None)
        r = pick(repo, p, q, records)
        check("a new plan runs, one taken out doesn't", (sorted(r["plans"]), r["unknown"]), (["new"], ["new"]))

        maps = [read_map("runmap 1 blocks=3\n10 1 f\n20 0\n30 0 f\n"), read_map("runmap 1 blocks=3\n10 0 f\n20 0\n30 1 f\n")]
        spots = {0x10: [("src/A.cpp", 1)], 0x20: [("src/A.cpp", 11)], 0x30: [("common/C.h", 3), ("src/A.cpp", 21)]}
        r = make_record("x", a, 1, maps, lambda addresses: [(x, spots[x]) for x in addresses])
        check("both games' maps make one record", r.files, {"src/A.cpp": {1: True, 11: False, 21: True}, "common/C.h": {3: True}})
        try:
            read_map("runmap 1 blocks=3\n10 1 f\n")
            check("a map cut short is refused", False, True)
        except SystemExit:
            check("a map cut short is refused", True, True)
        check("our sources by any path", (our_path(r"C:\x\src\game\A.cpp"), our_path("src/A.cpp"), our_path("/x/lib/commonlibf4/src/A.cpp"), our_path("/x/include/vector")),
              ("src/game/A.cpp", "src/A.cpp", None, None))
    print(f"{failed} failed")
    return 1 if failed else 0


def main(args):
    def option(name, needed=False):
        if name in args:
            i = args.index(name)
            value = args[i + 1]
            del args[i:i + 2]
            return value
        if needed:
            raise SystemExit(f"{name} is needed\n\n{__doc__}")
        return None

    if args[:1] == ["selftest"]:
        return selftest()
    repo = Path(option("--repo") or HERE.parent.parent)
    folder = Path(option("--records") or RECORDS)
    if args[:1] == ["record"] and len(args) > 2:
        dll, commit, minutes = option("--dll", True), option("--commit", True), int(option("--minutes", True))
        commit = git(repo, "rev-parse", "--verify", commit + "^{commit}").strip()
        record = make_record(args[1], commit, minutes, [read_map(Path(p).read_text(encoding="utf-8")) for p in args[2:]], lambda addresses: places(dll, addresses))
        folder.mkdir(parents=True, exist_ok=True)
        (folder / f"{args[1]}.txt").write_text(record.text(), encoding="utf-8", newline="\n")
        ran = sum(sum(b.values()) for b in record.files.values())
        print(f"{args[1]}: {ran} of {sum(map(len, record.files.values()))} lines a block starts at ran, in {len(record.files)} files")
        return 0
    also, numbers = [], []
    while (plan := option("--also")) is not None:
        also.append(plan)
    while (number := option("--pr")) is not None:
        numbers.append(number.lstrip("#"))
    if len(args) != 2 or args[0].startswith("-"):
        raise SystemExit(__doc__)
    old, new = (git(repo, "rev-parse", "--verify", a + "^{commit}").strip() for a in args)
    records = load_records(folder)
    say(repo, new, pick(repo, old, new, records, also, numbers), records)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
