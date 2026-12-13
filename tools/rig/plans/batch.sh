#!/bin/bash
# batch.sh <command>: the checks of the rig batch (plans/batch-a.plan) that need more than one plan line. The host is at
# Sanctuary, the VM joined. Real keys (E, Tab, F5) and real movement; console placement and console set-up only to reach a
# scene, said in the output.
#   menuscrap  the host builds a crate by its workbench (console placement of the build, wsreport); the VM walks to its copy
#              and opens it with a real E; the host scraps it. Exit 0: the VM's container menu closed within 3 s; 1: still
#              open (then closed with a real Tab); 2: the scene could not be made
#   rejoin     the VM leaves the session (net leave) and joins again over Steam. Exit 0: the same player number; 1: another;
#              2: no rejoin
#   free       after a forced or seated exit, the VM's controls are back: no SwitchFromPowerArmor layer in `controls`, a real
#              Space lifts the player (jump), a real Tab opens the Pip-Boy (and closes it). Exit 0: all three; 1: not
#   deadsave   the VM's player killed outright: god mode off (the dev channel's), the plugin's essential flag taken off by
#              console (setessential 7 0, said), then console player.kill; 1 s later the console's save (SaveGame, the
#              path a pause-menu save takes) and a real F5. Exit 0; the plan's expects read the save gate's lines. Run it
#              last: the death loads the VM's newest save
#   deadtravel the travel autosave of a dead player: the game's travel autosave turned on in memory (console setini
#              bSaveOnTravel, both sections), the VM's player made mortal and killed as in deadsave, and 1 s later a coc
#              (console placement, said) before the death's reload: the travel's own autosave goes straight to SaveGame, the
#              one save path the frame's take-back doesn't cover. Exit 0; the plan's expects read the gate's lines. Last, too
#   home       both players back to the start spot by the workbench (console setpos, said): the scene a step's own walks
#              set out from, whatever the step before left them at (a walk back that stuck by the bridge)
#   outpa      the VM's player out of power armor if in it (a real hold of E), so a step that stopped early leaves no suit on
cd "$(dirname "${BASH_SOURCE[0]}")/../repro" || exit 2
REPRO_NAME=batch-$1
. ./lib.sh
BENCH=000250FE; CRATE=002381BA
HX=-80500; HY=89300; HZ=7784

case "$1" in
menuscrap)
	owned=$(field "$(dc host "scriptvars $BENCH WorkshopScript OwnedByPlayer")" OwnedByPlayer)
	[ "$owned" = true ] || { echo "set-up: the host's Sanctuary made the host's (console SetOwnedByPlayer)"; dc host "console $BENCH.cf \"WorkshopScript.SetOwnedByPlayer\" 1" >/dev/null; sleep 3; }
	echo "set-up: both players to the workbench (console setpos)"
	place host $HX $HY $HZ 45; place vm $((HX + 150)) $((HY + 100)) $HZ 45; sleep 4
	out=$(dc host "wsreport place $CRATE $BENCH"); H=$(grep -o "[0-9A-F]\{8\}" <<<"$out" | head -1)
	[ -n "$H" ] || { echo "the host's crate was not placed: $out"; exit 2; }
	sleep 2; dc host "wsfinish $H $BENCH" >/dev/null; sleep 3
	wait_for 60 eval '[ -n "$(ws_copy_of vm "$H")" ]' || { echo "the VM made no copy of the host's crate $H in 60 s"; dc host "wsscrap $H" >/dev/null; exit 2; }
	V=$(ws_copy_of vm "$H"); echo "the host's crate $H, the VM's copy $V"
	ropen vm "$V" || { echo "the VM's real E opened no menu on $V ($OPEN_WHY)"; dc host "wsscrap $H" >/dev/null; exit 2; }
	menu_open vm ContainerMenu || { echo "no container menu after the E"; dc host "wsscrap $H" >/dev/null; exit 2; }
	echo "the VM's container menu is open on $V ($OPENED_BY); the host scraps $H"
	dc host "wsscrap $H"; t=0
	while menu_open vm ContainerMenu && [ $t -lt 6 ]; do sleep 0.5; t=$((t + 1)); done
	if menu_open vm ContainerMenu; then
		echo "the VM's container menu is still open 3 s after the scrap; closed with a real Tab"; rkey vm "$VK_TAB"; exit 1
	fi
	echo "the VM's container menu closed within $((t * 5 / 10)).$((t * 5 % 10)) s of the scrap; the VM's $V: $(dc vm "refinfo $V" | cut -c1-120)"
	exit 0 ;;
rejoin)
	before=$(field "$(dc vm 'net status')" id); echo "the VM is player $before; it leaves (net leave)"
	dc vm "net leave" >/dev/null
	for t in $(seq 1 10); do dc vm 'net status' | grep -q 'status=joined' || break; sleep 1; done
	sleep 5
	(. "$RIG/rigops.sh"; ops_vm_join) || { echo "the VM did not join again"; exit 2; }
	sleep 5; after=$(field "$(dc vm 'net status')" id)
	echo "after the rejoin the VM is player $after"
	[ -n "$before" ] && [ "$before" = "$after" ] && exit 0; exit 1 ;;
free)
	bad=0; c=$(dc vm controls); echo "controls: $(cut -c1-200 <<<"$c")"
	grep -q SwitchFromPowerArmor <<<"$c" && { echo "a SwitchFromPowerArmor layer is still held"; bad=1; }
	z0=$(field "$(dc vm pos)" z); dc vm focus >/dev/null; dc vm "key $VK_SPACE 80" >/dev/null; sleep 0.35; z1=$(field "$(dc vm pos)" z)
	up=$(awk -v a="$z0" -v b="$z1" 'BEGIN{ if (a=="" || b=="") print "?"; else printf "%d", b-a }'); echo "a real Space: z $z0 -> $z1 ($up)"
	[[ $up =~ ^[0-9]+$ ]] && [ "$up" -ge 10 ] || { echo "the jump did not lift the player"; bad=1; }
	sleep 2; rkey vm "$VK_TAB"; t=0; while ! menu_open vm PipboyMenu && [ $t -lt 8 ]; do sleep 0.5; t=$((t + 1)); done
	if menu_open vm PipboyMenu; then echo "a real Tab opened the Pip-Boy"; sleep 1.5; rkey vm "$VK_TAB"; sleep 2
	else echo "a real Tab opened no Pip-Boy ($(menus vm))"; bad=1; fi
	exit $bad ;;
deadsave)
	dc vm focus >/dev/null
	echo "set-up: the VM's player made mortal (dev god off; console setessential 7 0) and killed (console player.kill)"
	dc vm "god off" >/dev/null; dc vm "console setessential 7 0" >/dev/null; sleep 1; dc vm "console player.kill" >/dev/null; sleep 1
	echo "dead: $(dc vm status | grep -oE '(dead|ingame)=[^ ]*' | tr '\n' ' '); the console's save (the game's SaveGame, as a pause-menu save): $(dc vm 'console save f4mpdeadgate' | cut -c1-120)"
	rkey vm "$VK_F5" 80; echo "a real F5 while dead: $KEY_SAID"
	sleep 8; echo "the VM's player now: $(dc vm status | grep -oE '(dead|ingame)=[^ ]*' | tr '\n' ' ')"
	exit 0 ;;
deadtravel)
	dc vm focus >/dev/null
	echo "set-up: the travel autosave on in the VM's memory (console setini bSaveOnTravel:SaveGame 1, bSaveOnTravel:MAIN 1)"
	dc vm 'console setini "bSaveOnTravel:SaveGame" 1' >/dev/null; dc vm 'console setini "bSaveOnTravel:MAIN" 1' >/dev/null; sleep 1
	echo "set-up: the VM's player made mortal (dev god off; console setessential 7 0) and killed (console player.kill)"
	dc vm "god off" >/dev/null; dc vm "console setessential 7 0" >/dev/null; sleep 1; dc vm "console player.kill" >/dev/null; sleep 1
	echo "dead; a travel before the reload (console coc SanctuaryExt): $(dc vm 'console coc SanctuaryExt' | cut -c1-100)"
	sleep 12; echo "the VM's player now: $(dc vm status | grep -oE '(ingame|location)=[^ ]*' | tr '\n' ' ')"
	exit 0 ;;
home)
	echo "set-up: both players back to the start spot (console setpos): host ($HX, $HY), the VM beside it"
	place host $HX $HY $HZ 45; place vm $((HX + 150)) $((HY + 100)) $HZ 45; sleep 6
	echo "host at $(pos_of host), VM at $(pos_of vm)"; exit 0 ;;
outpa)
	if [ "$(dc vm pa | grep -oE 'engineSaysPA=[a-z]+')" = engineSaysPA=true ]; then
		echo "the VM's player is in power armor: out with a real hold of E"; bash "$RIG/plans/frameloan.sh" out; exit $?
	fi
	echo "the VM's player is not in power armor"; exit 0 ;;
*) sed -n '2,14p' "$0"; exit 2 ;;
esac
