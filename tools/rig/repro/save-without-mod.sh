#!/bin/bash
# save-without-mod.sh <step>: the friend gives a gun and takes one, puts ammo in a shared container and takes caps from it, then makes one
# save with the mod's DLL gone. Nothing is lost or doubled, in the container neither.
#   bare     the friend's game makes a save the mod never touched, then loads it with the mod and joins (its world's key is its character's)
#   gifts    the friend puts 40 rounds in the container and takes 20 of its 50 caps, puts gun A in it and takes the host's gun B, and saves
#   control  that save loaded with the mod again: A lies there once, B is with the friend once
#   without  the DLL gone, that save loaded and saved again by F5; the DLL back, that save loaded, then by F9 too, joined: the same
#   death    out of the session the friend dies, the game loads that save by itself, joined again: the same
#   older    the bare save looked at with the mod and saved again (the newest by time then), then one more save without the mod: the same
#   hosted   the VM hosts and this PC is the friend: the same rounds and caps, then the host's save without the mod
#   clean    the guns and the saves made here are gone
# Without the DLL there is no dev channel: the game is driven by the VM's own keyboard ($VM_KEYS, a script of the rig's PC), and what it did
# is read from its files: F4SE's own log names no F4Multiplayer.dll for that start, and the .f4se beside the new save holds no record of ours.
# The game takes a character's ID from the save's file name, after its _ (LoadGame +BF9980, ID 2228040, by +C01DF0, ID 2228105): the saves made
# here carry one made up for this run, so the world is a named character's and nothing an earlier run kept is read.
# Console, said so: the guns, rounds and caps, the guns' moves (dev `gifts view|put|take`: the menu's transfer), the bare save, the friend's death.
# Each line begins "LOST: <step>". Exit 0: as it should be, 1: not, 2: VOID (the scene was never reached).
cd "$(dirname "$0")" || exit 2
. ./lib.sh
. ../rigops.sh
run_cap 1200
STEP=${1:-}; BOX=${BOX:-00086214}; CELL=${CELL:-SanctuaryExt}
A=${A:-00004822}; B=${B:-0009983B}          # the friend's gun (10mm Pistol), the host's (Laser Gun)
AMMO=0001F276; CAPS=0000000F                # 10mm rounds, bottlecaps
read -r ID ID2 2>/dev/null < "$STAGE/lost-ids"  # made by the step bare
if [ "$STEP" = bare ]; then ID=1$(od -An -N7 -tx1 /dev/urandom | tr -d ' \n' | cut -c1-14 | tr a-f A-F); ID2=1${ID:8:7}; ID=${ID:0:8}; echo "$ID $ID2" > "$STAGE/lost-ids"; fi
[[ $ID =~ ^[0-9A-F]{8}$ && $ID2 =~ ^[0-9A-F]{8}$ ]] || { say "LOST: $STEP VOID: no IDs, the step bare first"; exit 2; }
BARE=f4mplosta_$ID; GIVEN=f4mplostb_$ID; AGAIN=f4mplostc_$ID; BARE2=f4mplosta_$ID2; GIVEN2=f4mplostb_$ID2
VM_KEYS=${VM_KEYS:-$STAGE/vm-keys.ps1}; [ -f "$VM_KEYS" ] || VM_KEYS=$STAGE/vm-keys.sh  # either kind: -Line "<console line>" or -Vk <code>
DLL="$(_vm_win "$VM_PLUGINS/F4Multiplayer.dll")"; HELD='C:\F4MP\held-F4Multiplayer.dll'; SAVES="$(_vm_win "$VM_SAVES")"; F4SEDIR="$(_vm_win "$VM_F4SE")"
void() { say "LOST: $STEP VOID: $*"; exit 2; }
bad() { say "LOST: $STEP WRONG: $*"; dc host 'gifts list'; dc vm 'gifts list'; exit 1; }
has() { dc "$1" "gifts count $BOX $2" | grep -oE 'player [0-9]+' | cut -d' ' -f2; }
lying() { dc "$1" 'gifts list' | grep -oE "base=$2 " | grep -c .; }
_lies() { [ "$(lying "$1" "$2")" = "$3" ]; }
_joined() { dc vm 'net status' | grep -q 'status=joined'; }
_has() { [ "$(has "$1" "$2")" = "$3" ]; }
keys() { case "$VM_KEYS" in *.sh) bash "$VM_KEYS" "$@"; return ;; esac; powershell -NoProfile -ExecutionPolicy Bypass -File "$(cygpath -w "$VM_KEYS")" "$@"; }
vm_stop() {
	local i; vmssh 'Stop-Process -Name Fallout4,f4se_loader -Force -ErrorAction SilentlyContinue' >/dev/null
	for i in $(seq 1 30); do [ "$(vmssh 'if (Get-Process Fallout4 -ErrorAction SilentlyContinue) { "up" } else { "down" }')" = down ] && { sleep 3; return 0; }; sleep 1; done
	void "the VM's game did not stop"
}
# The DLL is moved, never deleted, and its hash read again. Back however the step ends (on_end).
dll_out() {
	vmssh "if (Test-Path -LiteralPath '$DLL') { Move-Item -LiteralPath '$DLL' -Destination '$HELD' -Force }" >/dev/null
	[ "$(vmssh "\"\$(Test-Path -LiteralPath '$DLL') \$(Test-Path -LiteralPath '$HELD')\"")" = "False True" ] || void "the DLL was not taken out"
}
dll_back() {
	vmssh "if (Test-Path -LiteralPath '$HELD') { Stop-Process -Name Fallout4 -Force -ErrorAction SilentlyContinue; Start-Sleep 3; Move-Item -LiteralPath '$HELD' -Destination '$DLL' -Force }" >/dev/null
	[ "$(sha_vm "$DLL")" = "$(sha_host "$HOST_PLUGINS/F4Multiplayer.dll")" ] || { say "LOST: THE DLL IS NOT BACK in the VM, look at $HELD"; return 1; }
}
# save_facts <name pattern> <unix time>: the newest save of that name written since: "<file name> <ours|none>" (ours: its .f4se holds a record of 'F4MP')
save_facts() {
	vmssh "\$f = Get-ChildItem -LiteralPath '$SAVES' -Filter '$1.fos' | Where-Object { \$_.Length -gt 0 -and [DateTimeOffset]::new(\$_.LastWriteTimeUtc).ToUnixTimeSeconds() -ge $2 } | Sort-Object LastWriteTimeUtc | Select-Object -Last 1; if (\$f) { \$c = [IO.Path]::ChangeExtension(\$f.FullName, '.f4se'); \$o = 'none'; if (Test-Path -LiteralPath \$c) { if ([Text.Encoding]::GetEncoding(28591).GetString([IO.File]::ReadAllBytes(\$c)).Contains('PM4F')) { \$o = 'ours' } }; \"\$(\$f.BaseName) \$o\" }"
}
vm_now() { vmssh '[DateTimeOffset]::UtcNow.ToUnixTimeSeconds()'; }
# The game's own switch over all its autosaves (AUTOSAVE_OFF, env.sh), typed: a game without the DLL has no dev channel to take it
typed_autosave_off_after() { keys -Line 'setini "bDisableAutoSave:SaveGame" 1' >/dev/null || void "the VM's keyboard: $VM_KEYS ($1)"; }
# no_mod <console line> <save's name pattern> <save|f5>: the VM's game without the DLL runs that line, then saves. SAVED: the save's name
no_mod() {
	local t0 t i got
	vm_stop; on_end dll_back; dll_out; t0=$(vm_now); is_int "$t0" || void "the VM did not say its time"
	vmssh "powershell -NoProfile -File $VM_SCRIPTS\\in-vm-run.ps1 -Name F4MP-NoMod -Exe '$(_vm_win "$VM_GAME")\\f4se_loader.exe'" >/dev/null
	sleep 100; SAVED=""   # the intro film takes that long on the VM, and keys during it are lost
	for i in 1 2 3 4 5 6; do   # keys before the main menu is up do nothing: the same again
		typed_autosave_off_after start
		keys -Line "$1" >/dev/null || void "the VM's keyboard: $VM_KEYS"
		# A save named by hand can ask in a box first; its first answer loads. With no box the game may have opened its pause menu, as the
		# key player took the focus: Enter is QUICKSAVE there, and F5 does nothing in it. So a save counts from before that Enter.
		sleep 4; t=$(vm_now); keys -Vk 13 >/dev/null; sleep 26
		if [ "$3" = f5 ]; then keys -Vk 116 >/dev/null; else keys -Line "save $2" >/dev/null; fi
		sleep 8; got=$(save_facts "$2" "$t"); [ -n "$got" ] && break
	done
	[ -n "$got" ] || void "no save came from the game without the mod"
	[ "${got##* }" = none ] || void "the save has a record of ours: the mod was there"
	vmssh "\$l = Get-Item -LiteralPath '$F4SEDIR\\f4se.log'; if ([DateTimeOffset]::new(\$l.LastWriteTimeUtc).ToUnixTimeSeconds() -ge $t0 -and -not (Select-String -LiteralPath \$l.FullName -SimpleMatch 'F4Multiplayer' -Quiet)) { 'clean' }" | grep -q clean ||
		void "F4SE's log of that start names F4Multiplayer, or is not of that start"
	SAVED=${got% *}; vm_stop; dll_back || void "the DLL"
	say "LOST: $STEP: one save made without the mod (F4SE's log names no F4Multiplayer, the save has no record of ours)"
}
start_mod() { _restart_one vm || void "the VM's game did not answer after its start"; }
_loading() { rsince vm lost | grep -q 'Save: loading '; }
in_world() { sleep 10; wait_ingame vm 60 || void "the load did not end"; say "LOST: $STEP: $(_rlog_line vm lost 'Save: loading ' | sed 's/.*Save: /Save: /'); $(_rlog_line vm lost '(SaveHistory: |Drops: the loaded save)' | sed -E 's/.*(SaveHistory|Drops): /\1: /')"; }
load_vm() {   # <save's name>
	local n i; _front vm; rmark vm lost
	for n in 1 2; do
		dc vm "console load $1" >/dev/null
		for i in 1 2 3 4 5; do sleep 2; _loading && { in_world; return 0; }; menu_open vm MessageBoxMenu && dc vm 'key 0x0D 60' >/dev/null; done
	done
	void "the load of a save did not begin: $(menus vm)"
}
join() { dc vm 'god on' >/dev/null; ops_vm_join >/dev/null; wait_for 10 _joined || void "the friend did not join"; sleep 6; }
key_is_characters() { dc vm drops | grep -q "character=80000000${1:-$ID}" || void "the VM's world has not the key of its character's ID ${1:-$ID}: $(dc vm drops | grep -oE 'character=[0-9A-F]+')"; }
# The container's rounds and caps in each game: 40 and 30 (it began with 50 caps). The mover's pockets: 60 rounds, 20 caps
chest_set() {   # <who moves>
	local w m=$1
	for w in host vm; do dc $w "console $BOX.removeallitems" >/dev/null; sleep 0.5; dc $w "console $BOX.additem $CAPS 50" >/dev/null; for g in $AMMO $CAPS; do dc $w "console player.removeitem $g 99999" >/dev/null; done; done
	dc "$m" "console player.additem $AMMO 100" >/dev/null; sleep 2
	dc "$m" "gifts put $BOX $AMMO 40" >/dev/null; sleep 1; dc "$m" "gifts take $BOX $CAPS 20" >/dev/null
	wait_for 15 _chest host || true; wait_for 15 _chest vm || void "the moves did not reach both games: $(chest_say "$m")"
}
_chest() { [ "$(dc "$1" "count $BOX $AMMO") $(dc "$1" "count $BOX $CAPS")" = "40 30" ]; }
chest_say() { echo "rounds, caps in the container: this PC $(dc host "count $BOX $AMMO") $(dc host "count $BOX $CAPS"), the VM $(dc vm "count $BOX $AMMO") $(dc vm "count $BOX $CAPS"); in the pockets of who moved them $(dc "$1" "count 00000014 $AMMO") $(dc "$1" "count 00000014 $CAPS")"; }
chest_judge() {   # <who moved>
	sleep 10; say "LOST: $STEP: $(chest_say "$1")"
	_chest host && _chest vm && [ "$(dc "$1" "count 00000014 $AMMO") $(dc "$1" "count 00000014 $CAPS")" = "60 20" ] && return 0
	say "LOST: $STEP: THE SHARED CONTAINER IS WRONG (want 40 30 in both, 60 20 in the pockets)"; return 1
}
# what there is of both guns: friend, host, lying (as both games say)
judge() {
	local a b chest=0; chest_judge vm || chest=1; wait_for 15 _lies vm "$A" 1
	a="$(has vm $A) $(has host $A) $(lying host $A) $(lying vm $A)"; b="$(has vm $B) $(has host $B) $(lying host $B) $(lying vm $B)"
	say "LOST: $STEP: the given gun: friend, host, lying (host's, friend's view) = $a; the taken gun = $b; $(dc vm 'net status' | grep -oE 'dupRisk=[0-9]+' | head -1)"
	[ "$a" = "0 0 1 1" ] && [ "$b" = "1 0 0 0" ] && { [ $chest = 0 ] && return 0; bad "the container"; }
	[ "$a" = "0 0 0 0" ] && say "LOST: $STEP: THE GIVEN GUN IS LOST"
	[[ $b =~ ^1\ 0\ 1 ]] && say "LOST: $STEP: THE TAKEN GUN IS DOUBLED"
	bad "want 0 0 1 1 and 1 0 0 0"
}
case $STEP in control|without|death|older)
	[ "$(vmssh "Test-Path -LiteralPath '$SAVES\\$GIVEN.fos'")" = True ] || void "the step gifts made no save" ;;
esac
case $STEP in
bare)
	[ -f "$VM_KEYS" ] || void "no keyboard script: $VM_KEYS"
	for g in $A $B; do dc host "console player.removeitem $g 99" >/dev/null; done; dc host "console $BOX.removeallitems" >/dev/null
	dc host gifts | grep -q 'gifts=on' || void "the host's rule is off"
	[ "$(dc host 'gifts list' | grep -oE 'lying=[0-9]+')" = lying=0 ] || void "gifts from before"
	# the two questions a first hosting asks are answered in the VM's settings file, as runplan.sh does in this PC's (its restore puts the file back)
	vm_stop; for k in bMoreQuestsAsked bSharedStorageChosen; do
		vmssh "\$f = '$(_vm_win "$VM_PLUGINS/F4Multiplayer.ini")'; \$t = [IO.File]::ReadAllText(\$f); if (\$t -match '(?m)^[ \t]*$k[ \t]*=') { \$t = \$t -replace '(?m)^[ \t]*$k[ \t]*=[^\r\n]*', '$k = true' } else { \$t += \"\`r\`n$k = true\`r\`n\" }; [IO.File]::WriteAllText(\$f, \$t)" >/dev/null
		vmssh "Select-String -LiteralPath '$(_vm_win "$VM_PLUGINS/F4Multiplayer.ini")' -Pattern '^$k = true' -Quiet" | grep -q True || void "$k is not in the VM's settings"
	done
	no_mod "coc $CELL" "$BARE" save; start_mod; load_vm "$SAVED"; join; key_is_characters
	say "LOST: bare: a world the mod never touched is loaded, its key made from its character's ID" ;;
gifts)
	_joined || void "the friend isn't in the session"
	for g in $A $B; do dc vm "console player.removeitem $g 99" >/dev/null; done; sleep 1
	dc host "console player.additem $B 1" >/dev/null; dc vm "console player.additem $A 1" >/dev/null; sleep 1
	chest_set vm   # after the guns: a 10mm Pistol from the console brings rounds of its own
	dc host "gifts view $BOX" >/dev/null; dc host "gifts put $BOX $B 1" >/dev/null; sleep 2; dc host 'gifts close' >/dev/null
	wait_for 10 _lies vm "$B" 1 || void "the host's gun was not given: $(dc host gifts | cut -c1-200)"
	dc vm "gifts view $BOX" >/dev/null; sleep 1; dc vm "gifts take $BOX $B 1" >/dev/null; wait_for 10 _has vm "$B" 1 || void "the friend did not get the host's gun"
	dc vm "gifts put $BOX $A 1" >/dev/null; sleep 2; dc vm 'gifts close' >/dev/null
	wait_for 10 _lies host "$A" 1 || void "the friend's gun was not given: $(dc vm gifts | cut -c1-200)"
	judge
	rmark vm save; dc vm "console save $GIVEN" >/dev/null; _saved() { rsince vm save | grep -qE 'Save: .* written \('; }; wait_for 25 _saved || void "no save was written" ;;
control)
	hist="$F4SEDIR\\F4Multiplayer.dev.$ID.saves"   # the fix's own file. Taken away with the game stopped: a load alone must write it again, and the next step reads that one
	if [ "$(vmssh "Test-Path -LiteralPath '$hist'")" = True ]; then
		vm_stop; vmssh "Remove-Item -LiteralPath '$hist'" >/dev/null; start_mod; load_vm "$GIVEN"
		[ "$(vmssh "Test-Path -LiteralPath '$hist'")" = True ] || bad "THE LOAD OF A SAVE NOTED NOTHING: $hist was not written again"
		say "LOST: control: the load of a save wrote its history file again"
	else say "LOST: control: no history file (a release from before the fix)"; dc vm 'net leave' >/dev/null; sleep 2; load_vm "$GIVEN"; fi
	key_is_characters; join; judge ;;
without)
	no_mod "load $GIVEN" 'Quicksave*' f5; start_mod
	load_vm "$SAVED"; _front vm; rmark vm lost; rkey vm $VK_F9 80   # and as a player would, now that the game knows the character
	if wait_for 15 _loading; then say "LOST: without: loaded again by F9"; in_world; else say "LOST: without: F9 LOADED NOTHING"; fi
	key_is_characters; join; judge ;;
death)
	dc vm 'net leave' >/dev/null; sleep 3; dc vm 'god off' >/dev/null; rmark vm lost; dc vm 'console player.kill' >/dev/null
	wait_for 40 _loading || void "the game loaded nothing after the death"
	# the log leaves names out: a save named by hand here is 18 characters, and the next check wants this run's made-up ID, so it was the quick save
	_rlog_line vm lost 'Save: loading ' | grep -q "(18 characters)" && void "the death loaded a save named by hand, not the newest one"
	in_world; key_is_characters; join; judge ;;
older)
	dc vm 'net leave' >/dev/null; sleep 2; load_vm "$BARE"
	rmark vm save; dc vm "console save $AGAIN" >/dev/null; _saved() { rsince vm save | grep -qE 'Save: .* written \('; }; wait_for 25 _saved || void "the older save was not saved again"
	say "LOST: older: the bare save is saved again with the mod"
	no_mod "load $GIVEN" 'Quicksave*' f5; start_mod; load_vm "$SAVED"; key_is_characters; join; judge ;;
hosted)
	. ./save-without-mod-menu.sh
	vm_hosts() { local i; dc vm 'net host' >/dev/null; for i in $(seq 1 15); do dc vm 'net status' | grep -q 'hosting=true' && [ -n "$(field "$(dc vm 'net status')" lobby)" ] && return 0; menu_open vm MessageBoxMenu && { say "LOST: hosted: a question, answered with its first button: $(dc vm menus | cut -c1-160)"; dc vm focus >/dev/null; dc vm 'key 0x0D 60' >/dev/null; }; sleep 2; done; void "the VM does not host: $(dc vm 'net status' | cut -c1-120)"; }
	_pc_joined() { dc host 'net status' | grep -q 'status=joined'; }
	pc_joins() { local n; for n in 1 2 3; do dc host "steam join $(field "$(dc vm 'net status')" lobby)" >/dev/null; wait_for 25 _pc_joined && { sleep 6; return 0; }; done; void "this PC did not join the VM: $(dc host 'net status' | cut -c1-120)"; }
	dc vm 'net leave' >/dev/null; sleep 3
	fresh host; go host '^Stop hosting$' || void "this PC's menu did not stop hosting"; shut host; sleep 4
	vmssh "foreach (\$e in 'fos','f4se') { \$f = '$SAVES\\$BARE.' + \$e; if (Test-Path -LiteralPath \$f) { Copy-Item -LiteralPath \$f -Destination ('$SAVES\\$BARE2.' + \$e) } }" >/dev/null
	load_vm "$BARE2"; key_is_characters "$ID2"; dc vm 'god on' >/dev/null; vm_hosts; pc_joins; chest_set host
	rmark vm save; dc vm "console save $GIVEN2" >/dev/null; _saved() { rsince vm save | grep -qE 'Save: .* written \('; }; wait_for 25 _saved || void "no save was written"
	chest_judge host || bad "the container, before anything was saved without the mod"
	no_mod "load $GIVEN2" 'Quicksave*' f5; start_mod; load_vm "$SAVED"; key_is_characters "$ID2"; vm_hosts; pc_joins
	chest_judge host || bad "the container, after the host's save without the mod" ;;
clean)
	for w in host vm; do for g in $A $B $AMMO $CAPS; do dc $w "console player.removeitem $g 99999" >/dev/null; done; done
	vmssh "Remove-Item -LiteralPath '$SAVES\\$BARE.fos','$SAVES\\$BARE.f4se','$SAVES\\$GIVEN.fos','$SAVES\\$GIVEN.f4se','$SAVES\\$AGAIN.fos','$SAVES\\$AGAIN.f4se','$SAVES\\$BARE2.fos','$SAVES\\$BARE2.f4se','$SAVES\\$GIVEN2.fos','$SAVES\\$GIVEN2.f4se','$F4SEDIR\\F4Multiplayer.dev.$ID.saves','$F4SEDIR\\F4Multiplayer.dev.$ID2.saves' -ErrorAction SilentlyContinue" >/dev/null
	dll_back && say "LOST: clean: the DLL is in the VM, the saves made here are gone" ;;
*) echo "usage: save-without-mod.sh bare|gifts|control|without|death|older|hosted|clean"; exit 2 ;;
esac
