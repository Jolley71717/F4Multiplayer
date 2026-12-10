#!/bin/bash
# savescheck.sh <backup folder> [file...] | selftest
#
# A rig run's saves, checked against the TLA+ model of the rig's save guard (specs/tla/RigSaves.tla; specs/tla/README.md,
# "RigSaves: checking a real run") from what the run left behind. A check only reads (the backup, the run's output, the
# logs) and writes nothing; the selftest makes a temp folder of made-up backups, removed as it exits.
#   <backup folder>  $STAGE/backup/<name> as backup.sh save made it (the saves backup of pull request 914): for each machine m
#                    (host, vm) m-saves.list (every save in its Saves folder at the backup: name TAB size TAB time),
#                    m-saves.sha256 (each slot file's sha256 and name) and m-saves/ (the copies), and m-saves.check (the folder
#                    as backup.sh check or restore last listed it: name TAB size TAB time TAB sha256, the hash only of a slot)
#   file...          what else the run left: its output with backup.sh restore's lines ("saves vm: moved ...", "put back ...")
#                    and the steps' ("the host's save f4mpencf removed"), and each game's plugin log (F4Multiplayer.log: name
#                    it host*.log or vm*.log, or put it in a folder named host or vm)
# What it checks, by the model's invariants:
#   NoLossWithoutCopy   each slot file of the list has a byte-identical copy in the backup; each save of the list that the last
#                       check found missing or changed has one (a save that is no slot, the rig's own console saves among them,
#                       has none: said, and a failure)
#   HostUntouchedByRig  each save new, changed or missing in the host's folder at the last check, and each a step deleted there:
#                       said (the host's folder is the user's own; the rig should only read it)
#   NewKept             restore moved and never deleted: each "moved" names a slot file; a line that deleted a save is a failure
#   GuardTruthful       in a plugin log, "Save: the game's travel autosave setting is on" after the guard's
#                       `DevCommands: console setini "bSaveOnTravel..." 0` (and no setini of it to 1 between): the setini did not
#                       reach the setting, a failure. Read on before the guard's setini is only said.
#   saves begun         each save a plugin log says began ("Save: <save> begins (<whose>)"); the host's are said as writes into
#                       the user's folder
# Exit 0: every save the backup listed is as it was or has its copy; 1: a save lost or written over with no copy, restore
# deleted one, or the guard's off did not hold; 2: usage, or a backup folder with no saves lists (made before pull request 914).

is_slot() { local n=${1,,}; [[ $n =~ ^(autosave|quicksave).*\.(fos|f4se)$ ]]; }   # backup.sh's
when() { date -d "@$1" '+%F %T' 2>/dev/null || echo "$1"; }

# check_backup <folder> [file...]: the checks above, one line a finding, then the verdict; returns the exit code
check_backup() {
	local B=$1 bad=0 m n s t h c line who f l offAt ln
	shift
	[ -f "$B/host-saves.list" ] && [ -f "$B/vm-saves.list" ] || { echo "savescheck: $B has no saves lists (host-saves.list, vm-saves.list): not a saves backup"; return 2; }
	for m in host vm; do
		# NoLossWithoutCopy: the backup's copies
		while IFS=$'\t' read -r n s t; do
			[ -n "$n" ] && is_slot "$n" || continue
			h=$(awk -v n="$n" 'substr($0, 67) == n { print substr($0, 1, 64); exit }' "$B/$m-saves.sha256" 2>/dev/null)
			if [ -z "$h" ]; then echo "NoLossWithoutCopy: $m $n: listed, no hash in $m-saves.sha256: no copy"; bad=1; continue; fi
			if [ ! -f "$B/$m-saves/$n" ]; then echo "NoLossWithoutCopy: $m $n: no copy in $m-saves/"; bad=1; continue; fi
			c=$(sha256sum < "$B/$m-saves/$n" | cut -c1-64)
			[ "$c" = "$h" ] || { echo "NoLossWithoutCopy: $m $n: the copy's sha256 is not the one listed"; bad=1; }
		done < "$B/$m-saves.list"
		# the folder at the last check: what is missing or changed, and whether a copy covers it
		[ -f "$B/$m-saves.check" ] || { echo "saves $m: no $m-saves.check (no backup.sh check or restore after the run): the folder now is not known"; continue; }
		while IFS=$'\t' read -r who n s t c; do
			case "$who" in
			NEW) [ $m = host ] && echo "HostUntouchedByRig: host $n is new ($s bytes, $(when "$t")): a save written into the user's folder during the run" ;;
			MISSING | CHANGED)
				[ $m = host ] && echo "HostUntouchedByRig: host $n is $(tr A-Z a-z <<<"$who") since the backup"
				if is_slot "$n" && [ -f "$B/$m-saves/$n" ]; then echo "saves $m: $n $(tr A-Z a-z <<<"$who"); its copy is in $m-saves/"
				else echo "NoLossWithoutCopy: $m $n is $(tr A-Z a-z <<<"$who") and the backup holds no copy of it (no slot file)"; bad=1; fi ;;
			esac
		done < <(awk -F'\t' -v OFS='\t' '
			FILENAME == ARGV[1] { if ($1 != "") { os[$1] = $2; ot[$1] = $3 }; next }
			FILENAME == ARGV[2] { if (length($0) > 66) oh[substr($0, 67)] = substr($0, 1, 64); next }
			$1 == "" { next }
			{ seen[$1] = 1
			  if (!($1 in os)) { print "NEW", $1, $2, $3; next }
			  if (($1 in oh) && $4 != "") { if ($4 != oh[$1]) print "CHANGED", $1, $2, $3; next }
			  if (os[$1] != $2 || ot[$1] != $3) print "CHANGED", $1, $2, $3 }
			END { for (n in os) if (!(n in seen)) print "MISSING", n, os[n], ot[n] }' "$B/$m-saves.list" "$B/$m-saves.sha256" "$B/$m-saves.check" | LC_ALL=C sort -t$'\t' -k2,2)
	done
	# the run's output and the plugin logs
	for f in "$@"; do
		[ -f "$f" ] || { echo "savescheck: no file $f"; continue; }
		who=""
		case "$(basename "$f")" in host*) who=host ;; vm*) who=vm ;; esac
		case "$(basename "$(dirname "$f")")" in host) who=host ;; vm) who=vm ;; esac
		offAt=""; ln=0
		while IFS= read -r l; do
			l=${l%$'\r'}; ln=$((ln + 1))
			case "$l" in
			*"saves vm: moved "*)
				n=${l#*saves vm: moved }; n=${n%% into *}
				is_slot "$n" || { echo "NewKept: restore moved $n, which is no slot file"; bad=1; } ;;
			*"saves vm: could not move "*) echo "saves vm: restore $(sed -E 's/.*saves vm: //' <<<"$l")" ;;
			*"'s save "*" removed"*) echo "saves: a step deleted its own save: ${l##*: }"
				[[ $l == *"the host's save "* ]] && echo "HostUntouchedByRig: a step deleted a save in the host's folder: ${l##*: }" ;;
			# the guard's setini as the game's dev channel ran it, in the same plugin log: the order of the lines is the order
			*"DevCommands: console setini \"bSaveOnTravel"*)
				case "$l" in *'" 0') offAt=$ln ;; *) offAt="" ;; esac ;;
			*"Save: the game's travel autosave setting is on"*)
				if [ -n "$offAt" ]; then
					echo "GuardTruthful: ${who:-?} $(basename "$f") line $ln: the plugin read bSaveOnTravel on after the guard's setini turned it off (line $offAt): the setini did not reach it"; bad=1
				else echo "saves ${who:-?}: the plugin read bSaveOnTravel on ($(basename "$f") line $ln, no setini of it before)"; fi ;;
			*"Save: "*" begins ("*)
				n=$(sed -E 's/.*Save: (.*) begins \((.*)\).*/\1, \2/' <<<"$l")
				if [ "$who" = host ]; then echo "HostUntouchedByRig: the host's game began a save, into the user's folder: $n"
				else echo "saves ${who:-?}: a save began: $n"; fi ;;
			esac
			case "$l" in *"saves vm: "*"deleted"* | *"saves vm: "*"removed"* | *"Remove-Item"*"Saves"*) echo "NewKept: a save was deleted: $l"; bad=1 ;; esac
		done < "$f"
	done
	if [ $bad = 0 ]; then echo "savescheck: pass: every save the backup listed is as it was, or has a byte-identical copy in $B"
	else echo "savescheck: FAIL: a save above was lost or written over with no copy in the backup, or the guard's off was not so"; fi
	return $bad
}

if [ "$1" = selftest ]; then
	S=$(mktemp -d); trap 'rm -rf "${S:?}"' EXIT; n=0; failed=0
	# each on the whole output as one line (its lines joined by " | ")
	expect() { n=$((n + 1)); if grep -qE "$3" <<<"${2//$'\n'/ | }"; then echo "ok   $1"; else echo "FAIL $1"; echo "  got:  ${2//$'\n'/ | }"; echo "  want: $3"; failed=$((failed + 1)); fi; }
	expect_not() { n=$((n + 1)); if ! grep -qE "$3" <<<"${2//$'\n'/ | }"; then echo "ok   $1"; else echo "FAIL $1"; echo "  got:  ${2//$'\n'/ | }"; echo "  not:  $3"; failed=$((failed + 1)); fi; }
	# a backup: on each machine the oldest autosave, a quicksave, the user's own save and the rig's own console save
	mk() {  # mk <folder>: a whole backup, every copy as listed, and a check that found the folders as they were
		local B=$1 m f h
		for m in host vm; do
			mkdir -p "$B/$m-saves"
			printf 'auto3 %s\n' $m > "$B/$m-saves/Autosave3_A.fos"; printf 'quick %s\n' $m > "$B/$m-saves/Quicksave0_B.f4se"
			printf '%s\t%s\t%s\n' Autosave3_A.fos 11 1000 Quicksave0_B.f4se 12 1100 Save12_C.fos 400 900 f4mpchurn.fos 300 800 > "$B/$m-saves.list"
			: > "$B/$m-saves.sha256"
			for f in Autosave3_A.fos Quicksave0_B.f4se; do h=$(sha256sum < "$B/$m-saves/$f" | cut -c1-64); printf '%s  %s\n' "$h" "$f" >> "$B/$m-saves.sha256"; done
			awk -F'\t' -v OFS='\t' 'FILENAME == ARGV[1] { h[substr($0, 67)] = substr($0, 1, 64); next } { print $1, $2, $3, ($1 in h) ? h[$1] : "" }' "$B/$m-saves.sha256" "$B/$m-saves.list" > "$B/$m-saves.check"
		done
	}
	mk "$S/ok"; out=$(check_backup "$S/ok"); rc=$?
	expect "a run that changed no save passes" "$rc $out" '^0 .*savescheck: pass'
	mk "$S/gone"; rm "$S/gone/vm-saves/Autosave3_A.fos"; out=$(check_backup "$S/gone"); rc=$?
	expect "a slot with no copy fails NoLossWithoutCopy" "$rc|$out" '^1\|.*NoLossWithoutCopy: vm Autosave3_A.fos: no copy'
	mk "$S/bad"; echo x >> "$S/bad/host-saves/Quicksave0_B.f4se"; out=$(check_backup "$S/bad"); rc=$?
	expect "a copy whose hash is not the listed one fails" "$rc|$out" "^1\|.*host Quicksave0_B.f4se: the copy's sha256 is not the one listed"
	# the run's stray autosave rotated the oldest out of the VM (PR 914 keeps its copy), and the rig's churn wrote its save again
	mk "$S/run"; grep -v Autosave3_A "$S/run/vm-saves.check" > "$S/x"; printf '%s\t%s\t%s\t%s\n' Autosave1_N.fos 13 2000 "$(printf 'c%.0s' {1..64})" >> "$S/x"; mv "$S/x" "$S/run/vm-saves.check"
	out=$(check_backup "$S/run"); rc=$?
	expect "an autosave rotated out with its copy kept is said, not failed" "$rc|$out" '^0\|.*saves vm: Autosave3_A.fos missing; its copy is in vm-saves/'
	awk -F'\t' -v OFS='\t' '$1 == "f4mpchurn.fos" { $3 = 5000 } 1' "$S/run/vm-saves.check" > "$S/x"; mv "$S/x" "$S/run/vm-saves.check"
	out=$(check_backup "$S/run"); rc=$?
	expect "the rig's own console save written again has no copy: NoLossWithoutCopy" "$rc|$out" '^1\|.*NoLossWithoutCopy: vm f4mpchurn.fos is changed and the backup holds no copy'
	mk "$S/host"; printf '%s\t%s\t%s\t\n' f4mp_sharedws_host.fos 300 3000 >> "$S/host/host-saves.check"; out=$(check_backup "$S/host"); rc=$?
	expect "a new save in the host's folder is said" "$out" 'HostUntouchedByRig: host f4mp_sharedws_host.fos is new'
	expect "and is no loss" "$rc" '^0$'
	# restore's lines, the guard's and the plugins'
	mkdir -p "$S/logs/host" "$S/logs/vm"
	printf '%s\n' "autosaves off in the vm game's memory (console setini, no ini file written): bSaveOnTravel:MAIN=0 bSaveOnTravel=0" \
		'saves vm: moved Autosave1_N.fos into C:\F4MP\rig-x-saves (made by the run, or changed by it)' 'saves vm: put back Autosave3_A.fos from the backup' \
		"encounter-fight: the host's save f4mpencf removed" > "$S/logs/run.txt"
	# the VM's game read the setting on before the guard's setini (fine), then saved
	printf '%s\n' "[info] Save: the game's travel autosave setting is on, from the game's settings" '[info] DevCommands: console setini "bSaveOnTravel:MAIN" 0' \
		'[info] DevCommands: console setini "bSaveOnTravel" 0' "[info] Save: Autosave1 (Concord, 2026-12-09 21:00:00) begins (the player's or the game's)" > "$S/logs/vm/F4Multiplayer.log"
	printf '%s\n' "[info] Save: f4mpchurn begins (the player's or the game's)" > "$S/logs/host/F4Multiplayer.log"
	out=$(check_backup "$S/ok" "$S/logs/run.txt" "$S/logs/vm/F4Multiplayer.log" "$S/logs/host/F4Multiplayer.log"); rc=$?
	expect "restore's move of a slot is fine, and a setting read on before the guard's setini too" "$rc" '^0$'
	expect "a VM save begun is said" "$out" 'saves vm: a save began: Autosave1 \(Concord'
	expect "a host save begun is said as a write into the user's folder" "$out" "HostUntouchedByRig: the host's game began a save, into the user's folder: f4mpchurn"
	expect "a step deleting its save in the host's folder is said" "$out" "HostUntouchedByRig: a step deleted a save in the host's folder: the host's save f4mpencf removed"
	expect "the setting read on before the guard's setini is said, not failed" "$out" 'saves vm: the plugin read bSaveOnTravel on \(F4Multiplayer.log line 1, no setini'
	expect_not "and is no GuardTruthful" "$out" 'GuardTruthful'
	# the guard's setini, then the plugin still reading the setting on
	printf '%s\n' '[info] DevCommands: console setini "bSaveOnTravel" 0' "[info] Save: the game's travel autosave setting is on, from the game's settings" > "$S/logs/vm/F4Multiplayer.log"
	out=$(check_backup "$S/ok" "$S/logs/vm/F4Multiplayer.log"); rc=$?
	expect "the plugin reading the setting on after the guard's setini fails GuardTruthful" "$rc|$out" '^1\|.*GuardTruthful: vm F4Multiplayer.log line 2: .*\(line 1\)'
	printf '%s\n' '[info] DevCommands: console setini "bSaveOnTravel" 0' '[info] DevCommands: console setini "bSaveOnTravel" 1' "[info] Save: the game's travel autosave setting is on, from the game's settings" > "$S/logs/vm/F4Multiplayer.log"
	out=$(check_backup "$S/ok" "$S/logs/vm/F4Multiplayer.log"); rc=$?
	expect "a setini turning it on again after the guard's is no GuardTruthful" "$rc" '^0$'
	printf '%s\n' 'saves vm: moved Save12_C.fos into C:\F4MP\rig-x-saves (made by the run, or changed by it)' 'saves vm: deleted Autosave1_N.fos' > "$S/logs/bad.txt"
	out=$(check_backup "$S/ok" "$S/logs/bad.txt"); rc=$?
	expect "restore moving a save that is no slot fails NewKept" "$rc|$out" '^1\|.*NewKept: restore moved Save12_C.fos'
	expect "a line that deleted a save fails NewKept" "$out" 'NewKept: a save was deleted'
	expect_not "nothing is said of the guard without its line" "$out" 'GuardTruthful'
	out=$(check_backup "$S/none"); rc=$?
	expect "a folder with no saves lists is a usage error" "$rc|$out" '^2\|.*no saves lists'
	echo "selftest: $n cases, $failed failed"; exit $failed
fi

[ $# -ge 1 ] || { echo "usage: savescheck.sh <backup folder> [run output, plugin logs...] | selftest"; exit 2; }
check_backup "$@"
