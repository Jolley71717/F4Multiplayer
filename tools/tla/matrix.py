#!/usr/bin/env python3
"""The TLC jobs of .github/workflows/tla.yml: one per spec, run side by side.

    python3 tools/tla/matrix.py [--max MINUTES] [MODEL ...]

Reads specs/tla/models.txt and prints a JSON list for the workflow's matrix, one entry per spec:
{"spec": "ItemPickup", "models": "ItemPickup ItemPickup_Calm ...", "minutes": 160}. "minutes" is the job's time limit:
the spec's models' limits added up (each may take its whole limit, one after another) plus MARGIN for the job's set-up.
With MODEL names (config names, with or without .cfg), only those models, and only the specs that have one. Exits 1 when
a spec's limit is over --max (the most a job may take; the workflow passes its own), when a name matches no model, or
when models.txt has a line it can't read. tools/check-files.sh runs it too, so a spec that would not fit fails before CI.
"""
import json
import re
import sys
from collections import OrderedDict
from pathlib import Path

MARGIN = 10  # minutes for the checkout, Java and the jar's download
NAME = re.compile(r"^[A-Za-z][A-Za-z0-9_]*$")


def main(argv):
    limit = None
    picked = []
    args = list(argv)
    while args:
        a = args.pop(0)
        if a == "--max":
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
    for name in picked:
        if name not in seen:
            print(f"matrix.py: no model of models.txt is called {name}", file=sys.stderr)
            bad = 1
    if not specs and not bad:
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
