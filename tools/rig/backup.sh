#!/bin/bash
# backup.sh save <name> | restore <name> | check <name> | selftest
#
# The rig rules (AGENTS.md): back up the ini and the session files on both machines before a test, restore them byte
# for byte afterwards. save copies, for the host and the VM, F4Multiplayer.ini and every F4Multiplayer*.session* and
# F4Multiplayer_player*.id into $STAGE/backup/<name>/{host,vm}, with a hash list. restore puts them back (session files that
# did not exist at save time are moved into <name>/new-<time>, never deleted) and checks every hash. Stop both games
# before restore: a running game writes its session file again.
#
# The saves. A rig run lost a VM save twice in a week: a fast-travel autosave, then the game's timed autosave, took the Autosave
# slot of an older save and no copy existed. So save also copies the slots the game writes on its own, every Autosave* and
# Quicksave* (.fos and .f4se) in each machine's Saves folder (env.sh HOST_SAVES, VM_SAVES), into <name>/{host-saves,vm-saves}
# with a hash list each ({host,vm}-saves.sha256), and lists every save in each folder by name, size and time
# ({host,vm}-saves.list): all of them, not just the slots, because a slot's rotation deletes the oldest save. A host slot file
# identical to one in the newest earlier backup is a hard link to that copy (the host's slots are gigabytes, and rarely change).
#   check    says each save that is new, changed or missing against that list, with its size and time; a changed or missing
#            save is a failure (exit 1), a new one is said. A slot file is changed when its content is (sha256); any other save
#            when its size or time is.
#   restore  puts back the VM's slot files that are missing or changed (the changed one is moved aside first), and moves each
#            new Autosave or Quicksave of the VM into C:\F4MP\rig-<name>-saves on the VM. It never deletes a save.
# The host's Saves folder is the user's own: nothing here writes, moves or deletes anything in it. It is copied from and
# compared, and check and restore only say what differs there, for the user to sort out.
# Each save file backed up, moved or put back is also a line "SAVEFILE <host|vm> <backup|move|restore> <name> <bytes>", for a
# checker of the run's log (one line a file; the game's save names have no spaces).
# The game's own autosaves are also turned off for every run (env.sh rig_autosave_off), so a run should change no save at all.
# `bash backup.sh selftest` checks the comparison on made-up lists, with no game and no VM.
[ "$1" = selftest ] && : "${VM_SSH:=selftest-no-vm}"
. "$(dirname "${BASH_SOURCE[0]}")/env.sh"

# ---- the saves ---------------------------------------------------------------------------------------------------------------------
# is_slot <file name>: an Autosave or Quicksave file (.fos or .f4se), the slots the game writes on its own (any case)
is_slot() { local n=${1,,}; [[ $n =~ ^(autosave|quicksave).*\.(fos|f4se)$ ]]; }
# when <epoch>: a save's time for a person
when() { date -d "@$1" '+%F %T' 2>/dev/null || echo "$1"; }
# host_saves_list: every .fos and .f4se in the host's Saves folder, "name TAB size TAB epoch", by name; 1 when the folder isn't there
host_saves_list() {
	[ -d "$HOST_SAVES" ] || return 1
	find "$HOST_SAVES" -maxdepth 1 -type f \( -iname '*.fos' -o -iname '*.f4se' \) -printf '%f\t%s\t%T@\n' | awk -F'\t' -v OFS='\t' '{ sub(/\..*/, "", $3); print }' | LC_ALL=C sort
}
# vm_saves_now: the same for the VM's Saves folder, with each slot file's sha256 as a fourth column (the VM's are small): one ssh
# call, read-only. 1 when ssh gave no answer or the folder isn't there (said)
vm_saves_now() {
	local ps out
	ps='$d = '"'"'VMSAVES'"'"'; if ($d -notmatch "^[A-Za-z]:") { $d = Join-Path $env:USERPROFILE $d }; if (-not (Test-Path -LiteralPath $d -PathType Container)) { "NOFOLDER|$d"; exit }; "FOLDER|$d"; Get-ChildItem -LiteralPath $d -File | Where-Object { $_.Name -match "\.(fos|f4se)$" } | ForEach-Object { $h = ""; if ($_.Name -match "^(autosave|quicksave)") { $h = (Get-FileHash -Algorithm SHA256 -LiteralPath $_.FullName).Hash.ToLower() }; "{0}|{1}|{2}|{3}" -f $_.Name, $_.Length, ([DateTimeOffset]$_.LastWriteTimeUtc).ToUnixTimeSeconds(), $h }'
	out=$(vmssh "${ps//VMSAVES/"$VM_SAVES"}")
	case "$out" in
	FOLDER\|*) sed '1d; s/|/\t/g' <<<"$out" | grep . | LC_ALL=C sort ;;
	NOFOLDER\|*) echo "the VM's Saves folder is not there (${out#NOFOLDER|})" >&2; return 1 ;;
	*) echo "the VM's Saves folder could not be listed (ssh gave no answer)" >&2; return 1 ;;
	esac
}
# saves_diff <list at save> <slot hashes at save> <list now>: one line per save that differs, TAB-separated (by name):
#   NEW name size time | MISSING name size time | CHANGED name size0 time0 size time how | TOUCHED name size0 time0 size time
# The list now is "name TAB size TAB epoch [TAB sha256]". A slot file in the hash list with a hash now is CHANGED when the hash
# differs and TOUCHED (the same content, a new time: not a change) when only its time or size does; without a hash now, and any
# other save, CHANGED when its size or time differs.
saves_diff() {
	awk -F'\t' -v OFS='\t' '
		FILENAME == ARGV[1] { if ($1 != "") { os[$1] = $2; ot[$1] = $3 }; next }
		FILENAME == ARGV[2] { if (length($0) > 66) oh[substr($0, 67)] = substr($0, 1, 64); next }
		$1 == "" { next }
		{
			seen[$1] = 1
			if (!($1 in os)) { print "NEW", $1, $2, $3; next }
			moved = (os[$1] != $2 || ot[$1] != $3)
			if (($1 in oh) && $4 != "") {
				if ($4 != oh[$1]) print "CHANGED", $1, os[$1], ot[$1], $2, $3, "its content"
				else if (moved) print "TOUCHED", $1, os[$1], ot[$1], $2, $3
				next
			}
			if (moved) print "CHANGED", $1, os[$1], ot[$1], $2, $3, (($1 in oh) ? "its size or time" : "its size or time (not a slot: no copy)")
		}
		END { for (n in os) if (!(n in seen)) print "MISSING", n, os[n], ot[n] }' "$1" "$2" "$3" | LC_ALL=C sort -t$'\t' -k2,2
}
# The rig's own scratch saves on the VM, which smoke.sh's churn and shared workshop steps write anew each run (steps.sh: f4mpchurn,
# SWS_*_SAVE). One changed or new is said and is no failure; one missing is, and so is one of that name on the host.
SCRATCH_RE='^f4mp(churn|_sharedws(_[a-z]+)?)\.(fos|f4se)$'
# saves_say <host|vm> <diff>: the diff for a person, a line a save; 1 when a save changed or is missing
saves_say() {
	local who=$1 k n s0 t0 s t how bad=0
	while IFS=$'\t' read -r k n s0 t0 s t how; do
		case "$k" in
		NEW) echo "SAVES $who NEW $n: $s0 bytes, $(when "$t0")" ;;
		MISSING) echo "SAVES $who MISSING $n: was $s0 bytes, $(when "$t0")"; bad=1 ;;
		CHANGED) if [ "$who" = vm ] && [[ $n =~ $SCRATCH_RE ]]; then echo "saves $who: $n is the rig's own scratch save, written anew ($(when "$t0") -> $(when "$t"))"; continue; fi
			echo "SAVES $who CHANGED $n ($how): $s0 bytes, $(when "$t0") -> $s bytes, $(when "$t")"; bad=1 ;;
		TOUCHED) echo "saves $who: $n has a new time, the same content ($(when "$t0") -> $(when "$t"))" ;;
		esac
	done <<<"$2"
	return $bad
}
# host_saves_now <list at save> <slot hashes at save>: host_saves_list with the sha256 of each slot file of the backup whose size or
# time changed (reading 2 GB of saves at every check would be slow; an unchanged size and time is taken as unchanged)
host_saves_now() {
	local n s t h; declare -A was
	while IFS=$'\t' read -r n s t; do [ -n "$n" ] && was[$n]="$s $t"; done < "$1"
	host_saves_list | while IFS=$'\t' read -r n s t; do
		h=""
		if [ -n "${was[$n]+x}" ] && [ "${was[$n]}" != "$s $t" ] && is_slot "$n" && cut -c67- "$2" | grep -qxF "$n"; then h=$(sha256sum < "$HOST_SAVES/$n" | cut -c1-64); fi
		printf '%s\t%s\t%s\t%s\n' "$n" "$s" "$t" "$h"
	done
}

if [ "$1" = selftest ]; then
	T=$(mktemp -d); trap 'rm -rf "${T:?}"' EXIT; n=0; failed=0
	expect() { n=$((n + 1)); if [ "$2" = "$3" ]; then echo "ok   $1"; else echo "FAIL $1"; echo "  got:  ${2//$'\n'/ | }"; echo "  want: ${3//$'\n'/ | }"; failed=$((failed + 1)); fi; }
	H1=$(printf 'a%.0s' {1..64}); H2=$(printf 'b%.0s' {1..64}); H3=$(printf 'c%.0s' {1..64})
	printf '%s\t%s\t%s\n' Autosave1_A.fos 100 1000 Autosave2_B.fos 200 2000 Autosave3_C.fos 300 3000 Quicksave0_E.f4se 50 500 Save1_D.fos 400 4000 Save2_G.fos 600 6000 > "$T/old.list"
	printf '%s  %s\n' "$H1" Autosave1_A.fos "$H1" Autosave2_B.fos "$H2" Autosave3_C.fos "$H3" Quicksave0_E.f4se > "$T/old.sha256"
	# the host's way: no hash for a slot whose size and time are as they were; the VM's: every slot's hash
	printf '%s\t%s\t%s\t%s\n' Autosave1_A.fos 100 1000 "" Autosave2_B.fos 200 2100 "$H2" Autosave3_C.fos 300 3100 "$H2" Autosave1_F.fos 700 7000 "$H3" \
		Save1_D.fos 401 4000 "" Save2_G.fos 600 6000 "" > "$T/now.list"
	d=$(saves_diff "$T/old.list" "$T/old.sha256" "$T/now.list")
	expect "a changed slot (content), a touched slot, a new slot, a missing slot, a changed save" "$d" "$(printf '%s\t' NEW Autosave1_F.fos 700; echo 7000)
$(printf '%s\t' CHANGED Autosave2_B.fos 200 2000 200 2100; echo "its content")
$(printf '%s\t' TOUCHED Autosave3_C.fos 300 3000 300; echo 3100)
$(printf '%s\t' MISSING Quicksave0_E.f4se 50; echo 500)
$(printf '%s\t' CHANGED Save1_D.fos 400 4000 401 4000; echo "its size or time (not a slot: no copy)")"
	saves_say vm "$d" > "$T/say"; rc=$?
	expect "a changed or missing save fails" "$rc $(grep -c '^SAVES vm \(CHANGED\|MISSING\)' "$T/say")" "1 3"
	expect "a new save and a touched slot are said, not failed" "$(grep -c '^SAVES vm NEW Autosave1_F.fos: 700 bytes' "$T/say") $(grep -c 'Autosave3_C.fos has a new time, the same content' "$T/say")" "1 1"
	cut -f1-3 "$T/old.list" > "$T/same.list"
	s1=$(printf '%s\t' CHANGED f4mp_sharedws_assign.fos 400 4000 401 4100; echo "its size or time")
	saves_say vm "$s1" > "$T/scr"; expect "the rig's own scratch save changed on the VM is no failure, and is said" "$? $(grep -c "own scratch save" "$T/scr")" "0 1"
	saves_say host "$s1" > /dev/null; expect "a save of that name changed on the host is one" "$?" 1
	saves_say vm "$(printf '%s\t' MISSING f4mpchurn.fos 400; echo 4000)" > /dev/null; expect "a scratch save gone from the VM is one" "$?" 1
	saves_say vm "$(printf '%s\t' CHANGED myf4mpchurn.fos 400 4000 401 4100; echo x)" > /dev/null; expect "a player's save with such a name inside it is one" "$?" 1
	d=$(saves_diff "$T/old.list" "$T/old.sha256" "$T/same.list"); saves_say host "$d" >/dev/null; rc=$?
	expect "the same saves: nothing differs, no failure" "${d:-nothing} $rc" "nothing 0"
	printf '%s\t%s\t%s\t%s\n' Autosave2_B.fos 200 2000 "$H2" > "$T/slot.list"; printf '%s\t%s\t%s\n' Autosave2_B.fos 200 2000 > "$T/slot.old"
	d=$(saves_diff "$T/slot.old" "$T/old.sha256" "$T/slot.list")
	expect "a slot rewritten with its size and time as they were is still CHANGED by its hash" "$(cut -f1,2,7 <<<"$d")" "$(printf 'CHANGED\tAutosave2_B.fos\tits content')"
	for c in "Autosave1_00000000M_Commonwealth_000022_20261210032115_1_2.fos yes" "QUICKSAVE0_x.F4SE yes" "Quicksave0_x.fos.tmp no" "Save12_x.fos no" "Exitsave_x.fos no" "Autosave1_x.fos.bak no"; do
		set -- $c; is_slot "$1" && r=yes || r=no; expect "is_slot $1" "$r" "$2"
	done
	echo "selftest: $n cases, $failed failed"; exit $failed
fi

cmd=$1; name=${2:?name}; B=$STAGE/backup/$name

# saves_save: the slot files of both machines copied into $B/{host,vm}-saves, and both folders listed; 1 (said) when either failed
saves_save() {
	local bad=0 prev n s t h c linked=0 copied=0 srcs=() nv=0
	mkdir -p "$B/host-saves" "$B/vm-saves"
	# the host: read only. A slot file the newest earlier backup holds with the same hash is a hard link to that copy
	if host_saves_list > "$B/host-saves.list"; then
		prev=$(ls -t "$STAGE"/backup/*/host-saves.sha256 2>/dev/null | grep -vxF "$B/host-saves.sha256" | head -1)
		: > "$B/host-saves.sha256"
		while IFS=$'\t' read -r n s t; do
			is_slot "$n" || continue
			h=$(sha256sum < "$HOST_SAVES/$n" | cut -c1-64)
			if [ -n "$prev" ] && grep -qxF "$h  $n" "$prev" && ln "$(dirname "$prev")/host-saves/$n" "$B/host-saves/$n" 2>/dev/null; then linked=$((linked + 1))
			elif cp -p "$HOST_SAVES/$n" "$B/host-saves/$n"; then
				c=$(sha256sum < "$B/host-saves/$n" | cut -c1-64); copied=$((copied + 1))
				[ "$c" = "$h" ] || { echo "backup $name: the host's $n changed while it was copied"; bad=1; }
				h=$c
			else echo "backup $name: copying the host's $n failed (above)"; bad=1; continue; fi
			printf '%s  %s\n' "$h" "$n" >> "$B/host-saves.sha256"
			echo "SAVEFILE host backup $n $s"
		done < "$B/host-saves.list"
		echo "host saves: $(wc -l < "$B/host-saves.list") listed; $((copied + linked)) slot files kept ($copied copied, $linked hard links to the identical copies in backup $(basename "$(dirname "${prev:-none/x}")"))"
	else echo "backup $name: the host's Saves folder is not there ($HOST_SAVES; env.sh HOST_SAVES)"; bad=1; fi
	# the VM: listed with its slot files' hashes, the slot files copied and checked against them
	if vm_saves_now > "$B/vm-saves.now"; then
		cut -f1-3 "$B/vm-saves.now" > "$B/vm-saves.list"
		while IFS=$'\t' read -r n s t h; do is_slot "$n" && srcs+=("$VM_SSH:$VM_SAVES/$n"); done < "$B/vm-saves.now"
		if [ ${#srcs[@]} -gt 0 ]; then scp_vm "${srcs[@]}" "$B/vm-saves/" || { echo "backup $name: copying the VM's saves failed (above)"; bad=1; }; fi
		: > "$B/vm-saves.sha256"
		while IFS=$'\t' read -r n s t h; do
			is_slot "$n" || continue
			c=$(sha256sum < "$B/vm-saves/$n" 2>/dev/null | cut -c1-64)
			[ -n "$c" ] && [ "$c" = "$h" ] || { echo "backup $name: the VM's $n was not copied whole (sha256 ${c:-none}, on the VM $h)"; bad=1; continue; }
			printf '%s  %s\n' "$c" "$n" >> "$B/vm-saves.sha256"; nv=$((nv + 1))
			echo "SAVEFILE vm backup $n $s"
		done < "$B/vm-saves.now"
		rm -f "$B/vm-saves.now"
		echo "vm saves: $(wc -l < "$B/vm-saves.list") listed; $nv slot files copied"
	else bad=1; fi
	return $bad
}
# saves_check: each machine's saves now against the lists of $B (saves_diff), said; 1 when a save changed or is missing
saves_check() {
	local bad=0 d
	if [ ! -f "$B/host-saves.list" ] || [ ! -f "$B/vm-saves.list" ]; then
		echo "saves: backup $name has no saves lists (made before backup.sh copied the saves): the saves were not checked"; return 0
	fi
	if host_saves_now "$B/host-saves.list" "$B/host-saves.sha256" > "$B/host-saves.check"; then
		d=$(saves_diff "$B/host-saves.list" "$B/host-saves.sha256" "$B/host-saves.check")
		saves_say host "$d" || bad=1
		if grep -qE '^(NEW|MISSING|CHANGED)' <<<"$d"; then
			echo "saves host: the host's Saves folder is the user's own; nothing here writes, moves or deletes anything in it. The differences above are the user's to sort out (its slot files as they were at the backup are in $B/host-saves)"
		fi
	else echo "saves host: the host's Saves folder is not there ($HOST_SAVES)"; bad=1; fi
	if vm_saves_now > "$B/vm-saves.check"; then
		d=$(saves_diff "$B/vm-saves.list" "$B/vm-saves.sha256" "$B/vm-saves.check")
		saves_say vm "$d" || bad=1
	else bad=1; fi
	[ $bad = 0 ] && echo "saves: none changed or missing since backup $name (host $(wc -l < "$B/host-saves.list") saves, vm $(wc -l < "$B/vm-saves.list"))"
	return $bad
}
# saves_restore_vm: the VM's missing or changed slot files put back from $B/vm-saves, and its new Autosave and Quicksave files moved
# into C:\F4MP\rig-<name>-saves (a changed one goes there too before its copy is put back). Nothing is deleted. The host's saves
# are never touched (saves_check says what differs there).
saves_restore_vm() {
	local d k n f dst ps names list moved="" put=0 l
	[ -f "$B/vm-saves.list" ] || { echo "saves: backup $name has no VM saves list: the VM's saves were not restored"; return 0; }
	vm_saves_now > "$B/vm-saves.check" || { echo "saves: the VM's saves were not restored (above)"; return 1; }
	d=$(saves_diff "$B/vm-saves.list" "$B/vm-saves.sha256" "$B/vm-saves.check")
	list=()
	while IFS=$'\t' read -r k n f; do
		is_slot "$n" || continue
		case "$k" in NEW) list+=("$n") ;; CHANGED) cut -c67- "$B/vm-saves.sha256" | grep -qxF "$n" && list+=("$n") ;; esac
	done <<<"$d"
	dst="C:\\F4MP\\rig-${name//[^A-Za-z0-9._-]/_}-saves"
	if [ ${#list[@]} -gt 0 ]; then
		ps='$d = '"'"'VMSAVES'"'"'; if ($d -notmatch "^[A-Za-z]:") { $d = Join-Path $env:USERPROFILE $d }; $dst = '"'"'DST'"'"'; New-Item -ItemType Directory -Force $dst | Out-Null; foreach ($n in @(NAMES)) { $s = Join-Path $d $n; $t = Join-Path $dst $n; if (Test-Path -LiteralPath $t) { $t = Join-Path $dst ([IO.Path]::GetFileNameWithoutExtension($n) + "-TAG" + [IO.Path]::GetExtension($n)) }; try { Move-Item -LiteralPath $s -Destination $t -ErrorAction Stop; "moved|$n" } catch { "failed|$n|$($_.Exception.Message)" } }'
		names=$(printf '%s\n' "${list[@]}" | sed "s/'/''/g; s/.*/'&'/" | paste -sd, -)
		ps=${ps//VMSAVES/"$VM_SAVES"}; ps=${ps//DST/"$dst"}; ps=${ps//TAG/"$(date +%m%d-%H%M%S)"}; ps=${ps//NAMES/"$names"}
		while IFS= read -r l; do
			case "$l" in moved\|*) moved="$moved|${l#moved|}|"; echo "saves vm: moved ${l#moved|} into $dst (made by the run, or changed by it)"
				echo "SAVEFILE vm move ${l#moved|} $(awk -F'\t' -v n="${l#moved|}" '$1 == n { print $2 }' "$B/vm-saves.check")" ;; failed\|*) echo "saves vm: could not move ${l#failed|} (left as it is, not put back)" ;; esac
		done < <(vmssh "$ps")
	fi
	# put back: each slot file of the backup that is missing now, or was changed and has been moved aside
	while IFS=$'\t' read -r k n f; do
		[ -f "$B/vm-saves/$n" ] || continue
		case "$k" in MISSING) ;; CHANGED) [[ $moved == *"|$n|"* ]] || continue ;; *) continue ;; esac
		if scp_vm "$B/vm-saves/$n" "$VM_SSH:$VM_SAVES/$n"; then put=$((put + 1)); echo "saves vm: put back $n from the backup"; echo "SAVEFILE vm restore $n $(stat -c %s "$B/vm-saves/$n")"; else echo "saves vm: putting back $n failed (above)"; fi
	done <<<"$d"
	[ ${#list[@]} -gt 0 ] || [ $put -gt 0 ] || echo "saves vm: nothing to restore"
	return 0
}
HOST_INI="$HOST_GAME/Data/F4SE/Plugins/F4Multiplayer.ini"; VM_INI="$VM_GAME/Data/F4SE/Plugins/F4Multiplayer.ini"
scp_vm() {  # scp with its complaints shown (only the ssh banner noise is dropped); returns scp's own exit status
	local out rc; out=$(scp -q -p -i "$VM_KEY" -o LogLevel=ERROR "$@" 2>&1); rc=$?
	printf '%s\n' "$out" | grep -v "quantum\|openssh\|store now" | grep .
	return $rc
}
scp_vm_any() {  # scp_vm for one pattern that may match nothing yet (a VM that never joined a session has no player id); any other failure counts
	local out rc; out=$(scp_vm "$@"); rc=$?
	[ $rc = 0 ] && return 0
	[ -n "$out" ] && ! printf '%s\n' "$out" | grep -qv "No such file or directory" && return 0
	printf '%s\n' "$out"; return $rc
}
hashes() { (cd "$1" && sha256sum * 2>/dev/null | sort -k2); }
case "$cmd" in
save)
	[ -e "$B" ] && { echo "backup $name already exists: $B"; exit 1; }
	mkdir -p "$B/host" "$B/vm"
	bad=0; files=()
	for f in "$HOST_F4SE"/F4Multiplayer*.session* "$HOST_F4SE"/F4Multiplayer_player*.id "$HOST_INI"; do [ -e "$f" ] && files+=("$f"); done   # the ones that exist: a pattern with no match is not an error
	cp -p "${files[@]}" "$B/host/" || { echo "backup $name: copying the host's files failed (above)"; bad=1; }
	{ scp_vm "$VM_SSH:$VM_INI" "$B/vm/" && scp_vm_any "$VM_SSH:$VM_F4SE/F4Multiplayer*.session*" "$B/vm/" && scp_vm_any "$VM_SSH:$VM_F4SE/F4Multiplayer_player*.id" "$B/vm/"; } || { echo "backup $name: copying the VM's files failed (above)"; bad=1; }
	hashes "$B/host" > "$B/host.sha256"; hashes "$B/vm" > "$B/vm.sha256"
	nh=$(ls "$B/host" | wc -l); nv=$(ls "$B/vm" | wc -l)
	[ "$nh" -gt 0 ] || { echo "backup $name: no host files were saved"; bad=1; }
	[ "$nv" -gt 0 ] || { echo "backup $name: no vm files were saved"; bad=1; }
	echo "saved $nh host files and $nv vm files to $B"
	saves_save || { echo "backup $name: the saves were not all backed up (above)"; bad=1; }
	[ $bad = 0 ] || { echo "backup $name is NOT usable: do not start the test on it"; exit 1; } ;;
restore|check)
	[ -d "$B" ] || { echo "no backup $name"; exit 1; }
	if [ "$cmd" = restore ]; then
		tag=$(date +%m%d-%H%M); mkdir -p "$B/host/new-$tag" "$B/vm/new-$tag"
		for f in "$HOST_F4SE"/F4Multiplayer*.session* "$HOST_F4SE"/F4Multiplayer_player*.id; do [ -e "$f" ] && [ ! -e "$B/host/$(basename "$f")" ] && mv "$f" "$B/host/new-$tag/"; done
		for f in "$B"/host/*; do [ -f "$f" ] && case "$f" in *F4Multiplayer.ini) cp -p "$f" "$HOST_INI";; *) cp -p "$f" "$HOST_F4SE/$(basename "$f")";; esac; done
		keep=$(cd "$B/vm" && ls | grep -v '^new-' | tr '\n' ' ')
		ps='$d="$env:USERPROFILE\Documents\My Games\Fallout4\F4SE"; $keep=@(KEEPLIST); $new="C:\F4MP\rig-new-TAG"; New-Item -ItemType Directory -Force $new | Out-Null; Get-ChildItem $d -Filter "F4Multiplayer*.session*" | ForEach-Object { if ($keep -notcontains $_.Name) { Move-Item $_.FullName (Join-Path $new $_.Name) -Force } }'
		kl=$(cd "$B/vm" && ls | grep -v '^new-' | sed "s/.*/'&'/" | paste -sd, -)
		ps=${ps//KEEPLIST/$kl}; vmssh "${ps//TAG/$tag}" >/dev/null
		for f in "$B"/vm/*; do [ -f "$f" ] || continue; n=$(basename "$f"); case "$n" in F4Multiplayer.ini) scp_vm "$f" "$VM_SSH:$VM_INI";; *) scp_vm "$f" "$VM_SSH:$VM_F4SE/$n";; esac; done
		saves_restore_vm
	fi
	bad=0
	saves_check || bad=1
	while read -r h n; do n=${n#"*"}
		[ "$n" = "F4Multiplayer.ini" ] && now=$(sha256sum "$HOST_INI" | cut -c1-64) || now=$(sha256sum "$HOST_F4SE/$n" 2>/dev/null | cut -c1-64)
		[ "$h" = "$now" ] || { echo "DIFF host $n"; bad=1; }
	done < "$B/host.sha256"
	while read -r h n; do n=${n#"*"}
		[ "$n" = "F4Multiplayer.ini" ] && p="$VM_INI" || p="$VM_F4SE/$n"
		now=$(vmssh "(Get-FileHash -Algorithm SHA256 \"\$(if ('$p' -like 'C:*') { '$p' } else { \$env:USERPROFILE + '\' + ('$p' -replace '/','\') })\").Hash" | tr -d '[:space:]' | tr A-F a-f)
		[ "$h" = "$now" ] || { echo "DIFF vm $n"; bad=1; }
	done < "$B/vm.sha256"
	# a backup that holds no files proves nothing: "all identical" over an empty list must not pass
	[ "$(wc -l < "$B/host.sha256")" -gt 0 ] || { echo "backup $name holds no host files"; bad=1; }
	[ "$(wc -l < "$B/vm.sha256")" -gt 0 ] || { echo "backup $name holds no vm files"; bad=1; }
	[ $bad = 0 ] && echo "all files identical to backup $name (host $(wc -l < "$B/host.sha256"), vm $(wc -l < "$B/vm.sha256")), no save changed or missing"; exit $bad ;;
*) echo "usage: backup.sh save|restore|check <name> | selftest" ;;
esac
