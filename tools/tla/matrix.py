#!/usr/bin/env python3
"""The TLC jobs of .github/workflows/tla.yml: one per spec, run side by side.

    python3 tools/tla/matrix.py [--max MINUTES] [--since REF] [MODEL ...] [--files PATH ...]

Reads specs/tla/models.txt and prints a JSON list for the workflow's matrix, one entry per spec:
{"spec": "ItemPickup", "models": "ItemPickup ItemPickup_Calm ...", "minutes": 160}. "minutes" is the job's time limit:
the spec's models' limits added up (each may take its whole limit, one after another) plus MARGIN for the job's set-up.
With MODEL names (config names, with or without .cfg), only those models, and only the specs that have one. Exits 1 when
a spec's limit is over --max (the most a job may take; the workflow passes its own), when a name matches no model, or
when models.txt has a line it can't read. tools/check-files.sh runs it too, so a spec that would not fit fails before CI.

With --since REF (a pull request's base), only the specs the change since REF touches: a spec's own .tla and .cfg files
(specs/tla/<Spec>*.tla, <Spec>_*.cfg), and the specs named on the lines of models.txt it changed. Its traces, the
README and PLAN.md touch none (an empty list: the workflow runs no TLC job). Anything else it reads (tools/tla, the
workflow, runall.sh, the test vectors, a file of specs/tla no spec owns) touches every spec. --files PATH ... does the
same for a list of changed paths (models.txt among them touches every spec, as there are no lines to read); it takes
every argument after it, so it comes last. A spec whose module EXTENDS or INSTANCEs a touched spec's module is touched
too. A renamed file counts as both its old and its new path.
"""
import json
import re
import subprocess
import sys
from collections import OrderedDict
from pathlib import Path

MARGIN = 10  # minutes for the checkout, Java and the jar's download
NAME = re.compile(r"^[A-Za-z][A-Za-z0-9_]*$")
QUIET = re.compile(r"^specs/tla/(traces/.*|[^/]*\.md)$")  # read by no TLC job
OWNED = re.compile(r"^specs/tla/([A-Za-z][A-Za-z0-9_]*)\.(tla|cfg)$")


def touched(paths, spec_names):
    """The specs a change of these paths touches; None: every spec. "spec:Name" stands for a changed line of
    models.txt naming that spec."""
    out = set()
    for path in paths:
        path = path.strip().replace("\\", "/")
        if not path or QUIET.match(path):
            continue
        if path.startswith("spec:"):
            out.add(path[5:])
            continue
        m = OWNED.match(path)
        owner = None
        if m:
            stem = m.group(1)
            # the longest spec name the file's name starts with: ItemPickupGen.tla and ItemPickup_Calm.cfg are ItemPickup's
            for name in sorted(spec_names, key=len, reverse=True):
                if stem == name or stem.startswith(name):
                    owner = name
                    break
        if owner is None:
            return None
        out.add(owner)
    return out


USES = re.compile(r"\b(?:EXTENDS\s+([A-Za-z0-9_]+(?:\s*,\s*[A-Za-z0-9_]+)*)|INSTANCE\s+([A-Za-z0-9_]+))")


def with_users(keep, spec_names, folder):
    """keep and every spec whose module (or a module it uses) EXTENDS or INSTANCEs one of keep's modules."""
    def uses(module, seen):
        path = folder / f"{module}.tla"
        if module in seen or not path.exists():
            return set()
        seen.add(module)
        out = set()
        for m in USES.finditer(path.read_text(encoding="utf-8")):
            for name in re.split(r"[,\s]+", (m.group(1) or m.group(2)).strip()):
                out.add(name)
                out |= uses(name, seen)
        return out
    def owner(module):
        for name in sorted(spec_names, key=len, reverse=True):
            if module == name or module.startswith(name):
                return name
        return None
    return keep | {spec for spec in spec_names if any(owner(m) in keep for m in uses(spec, set()))}


def changed_since(ref):
    """The paths changed since ref, with models.txt replaced by the specs its changed lines name."""
    git = ["git", "-c", "core.quotepath=off"]
    paths = subprocess.run(git + ["diff", "--name-only", "--no-renames", ref, "HEAD", "--"], check=True, capture_output=True,
                           text=True).stdout.splitlines()
    out = [p for p in paths if p != "specs/tla/models.txt"]
    if len(out) != len(paths):
        diff = subprocess.run(git + ["diff", "-U0", ref, "HEAD", "--", "specs/tla/models.txt"], check=True,
                              capture_output=True, text=True).stdout.splitlines()
        for line in diff:
            if line[:1] not in "+-" or line.startswith(("+++", "---")):
                continue
            words = line[1:].split()
            if not words or words[0].startswith("#"):
                continue
            out.append("spec:" + words[1] if len(words) > 1 else "specs/tla/models.txt")
    return out


def main(argv):
    limit = None
    picked = []
    changed = None
    args = list(argv)
    while args:
        a = args.pop(0)
        if a == "--since":
            if not args:
                print("matrix.py: --since needs a git revision", file=sys.stderr)
                return 1
            changed = changed_since(args.pop(0))
        elif a == "--files":
            changed, args = args, []
        elif a == "--max":
            if not args or not args[0].isdigit():
                print("matrix.py: --max needs a number of minutes", file=sys.stderr)
                return 1
            limit = int(args.pop(0))
        else:
            picked.append(Path(a).name.removesuffix(".cfg"))
    manifest = Path(__file__).resolve().parents[2] / "specs" / "tla" / "models.txt"
    specs = OrderedDict()
    seen = set()
    bad = 0
    for n, line in enumerate(manifest.read_text(encoding="utf-8").splitlines(), 1):
        words = line.split()
        if not words or words[0].startswith("#"):
            continue
        if len(words) < 4 or not words[2].isdigit():
            print(f"matrix.py: models.txt:{n}: can't read '{line.strip()}'", file=sys.stderr)
            bad = 1
            continue
        cfg, spec, minutes = words[0], words[1], int(words[2])
        name = cfg.removesuffix(".cfg")
        if not NAME.match(name) or not NAME.match(spec):
            print(f"matrix.py: models.txt:{n}: not a model or spec name: {cfg} {spec}", file=sys.stderr)
            bad = 1
            continue
        if picked and name not in picked:
            continue
        seen.add(name)
        entry = specs.setdefault(spec, {"spec": spec, "models": [], "minutes": MARGIN})
        entry["models"].append(name)
        entry["minutes"] += minutes
    if changed is not None:
        keep = touched(changed, set(specs))
        if keep is not None:
            keep = with_users(keep, set(specs), manifest.parent)
            unknown = sorted(keep - set(specs))
            if unknown:
                print(f"matrix.py: models.txt names no spec {', '.join(unknown)} any longer: every spec runs", file=sys.stderr)
            else:
                for spec in list(specs):
                    if spec not in keep:
                        del specs[spec]
    for name in picked:
        if name not in seen:
            print(f"matrix.py: no model of models.txt is called {name}", file=sys.stderr)
            bad = 1
    if not specs and not bad and changed is None:
        print("matrix.py: no model to run", file=sys.stderr)
        bad = 1
    for entry in specs.values():
        if limit is not None and entry["minutes"] > limit:
            print(f"matrix.py: {entry['spec']}'s models' limits add up to {entry['minutes'] - MARGIN} minutes, "
                  f"over a job's {limit - MARGIN} (split the spec's models or lower their limits)", file=sys.stderr)
            bad = 1
        entry["models"] = " ".join(entry["models"])
    print(json.dumps(list(specs.values())))
    return bad


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
