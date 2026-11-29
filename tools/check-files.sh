#!/usr/bin/env bash
# Every config and script file the repository tracks must parse: YAML (workflows, issue forms), JSON, TOML, shell and
# PowerShell. A file that doesn't parse often fails silently where it is used: GitHub hides an issue form that isn't
# valid YAML (the bug form was missing from the New issue page for a month over a colon in its text), and a broken
# workflow or rig script is only seen when it runs. Issue forms must also have their name, description and body.
# The plugin's ini and the language files are checked by the unit tests (IniFileTests, TextTests).
#
# Run by CI (tests.yml) and by hand: bash tools/check-files.sh. Needs python3 with PyYAML for YAML (Ubuntu:
# python3-yaml) and pwsh or powershell for .ps1; a checker that is missing is said, and fails the run under CI.
# Submodules (lib/) are not ours and are left out. Exit 1 when any file fails.
set -uo pipefail
cd "$(git rev-parse --show-toplevel)" || exit 1

bad=0
fail() { echo "::error file=$1::$2"; bad=1; }
missing_tool() {
	if [ -n "${CI:-}" ]; then fail "$1" "no $2 to check it with"; else echo "skipped $1: no $2 here"; fi
}
mapfile -t files < <(git ls-files -- '*.yml' '*.yaml' '*.json' '*.toml' '*.sh' '*.ps1' | grep -v '^lib/')

py=""
for p in python3 python; do
	if command -v "$p" >/dev/null 2>&1 && "$p" -c 'import sys; sys.exit(sys.version_info < (3, 11))' 2>/dev/null; then py=$p; break; fi
done
ps=""
for p in pwsh powershell; do command -v "$p" >/dev/null 2>&1 && { ps=$p; break; }; done

structured=()
scripts=()
for f in "${files[@]}"; do
	case "$f" in
		# the rig scripts are checked out with CRLF (they run on Windows): bash -n reads them as Git Bash runs them
		*.sh) out=$(tr -d '\r' < "$f" | bash -n 2>&1) || fail "$f" "shell syntax: ${out//$'\n'/ }" ;;
		*.ps1) scripts+=("$f") ;;
		*) structured+=("$f") ;;
	esac
done

# All PowerShell scripts in one run (a PowerShell start is slow); it prints "<file>|<line>: <error>" for each error
if [ ${#scripts[@]} -gt 0 ]; then
	if [ -z "$ps" ]; then
		for f in "${scripts[@]}"; do missing_tool "$f" "PowerShell"; done
	else
		# The files go in an environment variable and the code in -Command: no script file to run (a machine whose
		# execution policy runs none still parses), and Windows PowerShell would append -Command's further arguments
		# to the command text
		root=$(pwd); command -v cygpath >/dev/null 2>&1 && root=$(cygpath -w "$root")
		finished=0
		while IFS='|' read -r f why; do
			if [ "$f" = done ]; then finished=1; elif [ -n "$f" ]; then fail "$f" "PowerShell syntax: $why"; fi
		done < <(CHECK_ROOT=$root CHECK_FILES=$(printf '%s\n' "${scripts[@]}") "$ps" -NoProfile -NonInteractive -Command '
			foreach ($f in ($env:CHECK_FILES -split "`n" | Where-Object { $_ })) {
				$e = $null
				[void][System.Management.Automation.Language.Parser]::ParseFile((Join-Path $env:CHECK_ROOT $f), [ref]$null, [ref]$e)
				foreach ($x in $e) { "$f|line $($x.Extent.StartLineNumber): $($x.Message)" }
			}
			"done|"' 2>&1 | tr -d '\r')
		[ $finished -eq 1 ] || fail "${scripts[0]}" "the PowerShell parse did not run to its end"

		# The bug report script's scrub on the cases the plugin's is tested on (tests/ReportScrubCases.txt). Run from
		# its text, as the parse is, so no execution policy is in the way and none is changed.
		report=dist/F4Multiplayer-report.ps1
		out=$(CHECK_SCRIPT="$root/$report" CHECK_CASES="$root/tests/ReportScrubCases.txt" "$ps" -NoProfile -NonInteractive -Command '
			& ([scriptblock]::Create([System.IO.File]::ReadAllText($env:CHECK_SCRIPT))) -SelfTest $env:CHECK_CASES' 2>&1 | tr -d '\r')
		if ! grep -qE '^self-test: [0-9]+ cases, 0 failed$' <<<"$out"; then
			fail "$report" "the scrub's self-test failed: ${out//$'\n'/ | }"
		fi
	fi
fi

if [ ${#structured[@]} -gt 0 ]; then
	if [ -z "$py" ]; then
		for f in "${structured[@]}"; do missing_tool "$f" "python 3.11+"; done
	else
		"$py" - "${structured[@]}" <<'EOF' || bad=1
import json, pathlib, sys, tomllib
try:
    import yaml
except ImportError:
    yaml = None
import os
bad = 0
def fail(path, why):
    global bad
    print(f"::error file={path}::{why}")
    bad = 1
for name in sys.argv[1:]:
    path = pathlib.Path(name)
    text = path.read_text(encoding="utf-8-sig")
    try:
        if name.endswith((".yml", ".yaml")):
            if yaml is None:
                if os.environ.get("CI"):
                    fail(name, "no PyYAML to check it with")
                else:
                    print(f"skipped {name}: no PyYAML here")
                continue
            data = yaml.safe_load(text)
            if name.startswith(".github/ISSUE_TEMPLATE/") and path.name != "config.yml":
                missing = [k for k in ("name", "description", "body") if not (isinstance(data, dict) and data.get(k))]
                if missing:
                    fail(name, "issue form without " + ", ".join(missing))
            if name.startswith(".github/workflows/") and not (isinstance(data, dict) and data.get("jobs")):
                fail(name, "workflow without jobs")
        elif name.endswith(".json"):
            json.loads(text)
        elif name.endswith(".toml"):
            tomllib.loads(text)
    except Exception as error:
        fail(name, f"does not parse: {' '.join(str(error).split())}")
sys.exit(bad)
EOF
	fi
fi

[ $bad -eq 0 ] && echo "check-files: ${#files[@]} files parse"
exit $bad
