#!/bin/bash
# stop-on-death.sh <ref>...: the VM's game kills these creatures of a quest's aliases in turn (the console's kill) and is stopped the moment
# the session's list of the dead holds it: the quest makes a new one 0.3 s to 10 s after a death, which takes the alias off the list
# again, faster than two commands from the host PC can be sent (2026-12-23: three runs of 1013-midway.plan found the list empty).
# The VM watches its own plugin log for "the session has <n> quest alias(es) whose creature died" and stops Fallout4 on a line with
# n > 0. The caller holds the rig (runplan.sh). Exit 0: stopped so; 1: no such line in time (the game goes on).
cd "$(dirname "$0")" || exit 2
. ./env.sh; . ./rigops.sh
SECS=20
[ $# -ge 1 ] || { echo "usage: stop-on-death.sh <ref>..."; exit 2; }
OUT=$(mktemp); trap 'rm -f "$OUT"' EXIT
vmssh "\$f=[IO.File]::Open('$(_vm_win "$VM_F4SE")\\F4Multiplayer.log','Open','Read','ReadWrite,Delete'); [void]\$f.Seek(0,'End'); \$r=New-Object IO.StreamReader(\$f); [Console]::Out.WriteLine('watching'); [Console]::Out.Flush(); \$end=(Get-Date).AddSeconds($((SECS + 10))); \$s=''; while ((Get-Date) -lt \$end) { \$s+=\$r.ReadToEnd(); if (\$s -match 'the session has [1-9][0-9]* quest alias') { Stop-Process -Name Fallout4 -Force; 'stopped at '+(Get-Date -Format HH:mm:ss.fff); exit }; if (\$s.Length -gt 4000) { \$s=\$s.Substring(\$s.Length-200) }; Start-Sleep -Milliseconds 15 }; 'no death heard'" > "$OUT" 2>&1 &
for _ in $(seq 1 40); do grep -q watching "$OUT" && break; sleep 0.25; done
# A late watcher is waited for: left alone, it could stop the game in a later step.
grep -q watching "$OUT" || { echo "the VM did not start watching its log in 10 s"; wait; cat "$OUT"; exit 1; }
for ref in "$@"; do   # one shared plain (a friend's copy of its alias is the session's) goes on no list: the next then
	[[ $ref =~ ^[0-9A-Fa-f]{8}$ && $ref != 00000000 ]] || continue   # 00000000: that alias is empty now
	dc vm "console $ref.kill" | sed "s/^/$ref.kill: /"; for _ in 1 2 3 4 5 6; do grep -q "^stopped at" "$OUT" && break 2; sleep 0.25; done
done
wait
tr -d '\r' < "$OUT"; grep -q '^stopped at' "$OUT"
