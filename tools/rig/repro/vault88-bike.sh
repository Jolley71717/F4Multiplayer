#!/bin/bash
# vault88-bike.sh <part>: one part of the vault88-bike plan: Vault 88's first experiment (DLC06E01, "Power to the People") played by two.
# The host builds the Power Cycle the quest asks for; the friend's game has only a copy of it.
#
# Parts, each of which makes what it needs when no part before it did, so any one runs alone:
#   built   The host builds the bike through workshop mode's own menu. The host's quest holds the bike, the friend's quest holds
#           the friend's copy of it, and both have the same stages of it done and the same objectives.
#   saved   The friend's quick save (a real F5) with that copy in the quest, the friend out of the session, the save loaded alone (a real
#           F9): the quest holds nothing of ours and the copy isn't in the world. Back in the session the quest holds the copy again.
#   blast   The host reaches stage 600, whose script damages every generator of the workbench. The host's generator is damaged. The
#           friend's own generator, in their own save, is as it was, in the session and after leaving it. The friend's stage is done.
#           Then a look, no check: how the quest stands in the friend's game alone.
#
# Set-up, by console and the dev channel, said so: both games in the vault, its lead-in quests done by the quests' own debug starts (which also
# make the vault the player's), a large generator of each player's own there, built before the session, stage 200 (build the bike) and stage 600
# (nobody rides for an hour of game time here). God mode on, so the bike costs nothing.
# Real: the host's build through the menu, the friend's joins and leaves, the friend's quick save and load.
# The host never saves.
#
# Exit 0 when all held (REPRO: NO), 1 when something did not (REPRO: YES, each one named), 2 when the scene was not reached (VOID).
cd "$(dirname "$0")" || exit 2
REPRO_NAME=vault88-bike
REPRO_OUT=${REPRO_OUT:-${PLAN_OUT:+$PLAN_OUT/vault88-bike}}
. ./lib.sh
. "$RIG/rigops.sh" 2>/dev/null
REPRO_YES_EXIT=1
run_cap "${REPRO_CAP:-3600}"
GENERATOR=0011E2C5   # a large generator
BIKE_ALIAS=2         # PowerCycle1000
STATE=${PLAN_OUT:-$REPRO_OUT}/vault88-bike.state
PART=$1; touch "$STATE"

BAD=""
bad() { BAD="$BAD [$1]"; say "FAIL: $1"; }
end() { [ -z "$BAD" ] || verdict YES "$PART:$BAD"; verdict NO "$PART: $1"; }
kept() { sed -n "s/^$1 //p" "$STATE" | tail -1; }
keep() { echo "$1 $2" >> "$STATE"; }

# the plugin's place in each game's load order: read, as the two can differ
_quest() { dc "$1" "quests edid:$2" | grep -oE "[0-9A-F]{8} $2 " | head -1 | cut -c1-8; }
E01H=$(_quest host DLC06E01); E01V=$(_quest vm DLC06E01)
[ -n "$E01H" ] && [ -n "$E01V" ] || verdict VOID "Vault-Tec Workshop is not in both games (host '$E01H', friend '$E01V')"
id_of() { if [ "$1" = host ]; then echo "${E01H:0:2}$2"; else echo "${E01V:0:2}$2"; fi; }   # id_of <who> <the last six digits>
e01() { if [ "$1" = host ]; then echo "$E01H"; else echo "$E01V"; fi; }
bench() { id_of "$1" 000FEF; }

joined() { dc vm 'net status' | grep -q 'status=joined'; }
not_joined() { ! joined; }
leave() { joined || return 0; dc vm 'net leave' >/dev/null; wait_for 20 not_joined || verdict VOID "the friend did not leave"; sleep 5; wait_ingame vm 30 || verdict VOID "the friend's game is not in play"; }
join() { joined || ops_vm_join >/dev/null || verdict VOID "the friend did not join"; wait_ingame vm 30; dc vm 'god on' >/dev/null; }

done_there() { dc "$1" "stages $(e01 "$1")" | grep -qE "done\([0-9]+\)=([0-9]+,)*$2(,| )"; }
runs() { dc "$1" "quests edid:$2" | grep -qE " $2 .*running=(true|yes|1)"; }
owned() { [ "$(field "$(dc "$1" "scriptvars $(bench "$1") WorkshopScript OwnedByPlayer")" OwnedByPlayer)" = true ]; }
# held <who>: the reference that game's quest holds as the bike; 00000000 for none
held() { dc "$1" "aliases $(e01 "$1")" | tr '|' '\n' | grep -E " $BIKE_ALIAS PowerCycle1000 " | grep -oE 'here=[0-9A-F]{8}' | cut -d= -f2; }
holds() { [ "$(held "$1")" = "$2" ]; }
holds_copy() { local c; c=$(ws_copy_of vm "$(kept bike)"); [ -n "$c" ] && holds vm "$c"; }
# ready <who>: that game's own script has the bike as ready (what talks ask)
ready() { [ "$(field "$(dc "$1" "scriptvars $(e01 "$1") DLC06:DLC06ExperimentQuestScript bExperimentObjectReady")" bExperimentObjectReady)" = true ]; }
objectives() { dc "$1" "objectives $(e01 "$1")" | grep -oE '[0-9]+ state=[0-9]+' | tr '\n' ' '; }
same_objectives() { [ -n "$(objectives host)" ] && [ "$(objectives host)" = "$(objectives vm)" ]; }
there() { case "$(dc "$1" "refinfo $2")" in error* | "" | *deleted=true* | *disabled=true*) return 1 ;; esac; }
health() { dc "$1" "wsdamage $2" | grep -oE '(health|destroyed)=[^ ]*' | paste -sd' ' -; }

in_vault() { dc "$1" status | grep -q "Vault 88\|DLC06VaultWorkshop"; }
to_vault() {
	in_vault "$1" || { say "set-up: the $1 goes to the vault (console coc DLC06VaultWorkshop)"; dc "$1" "console coc DLC06VaultWorkshop" >/dev/null; sleep 10; wait_ingame "$1" 60; }
	dc "$1" "console player.moveto $(bench "$1")" >/dev/null; sleep 4; wait_ingame "$1" 30; dc "$1" 'god on' >/dev/null
	_bench_loaded() { [ "$(field "$(dc "$1" "refinfo $(bench "$1")")" 3d)" = true ]; }
	wait_for 30 _bench_loaded "$1" || verdict VOID "the $1 is not at the vault's workbench ($(dc "$1" "refinfo $(bench "$1")" | cut -c1-120))"
}
# set_there <who>: the add-on has set its settlement up in that game, about a minute after the first arrival (DLC06WorkshopParent 20)
_set_there() { dc "$1" "stages $(id_of "$1" 00080C)" | grep -qE "done\([0-9]+\)=([0-9]+,)*20(,| )"; }
set_there() { wait_for 150 _set_there "$1" || verdict VOID "the add-on has not set its settlement up in the $1's game (DLC06WorkshopParent stage 20)"; }
# friend_apart: the friend is sent from the workbench (console), to the first area's panel where DLC06MQ04 names it: a friend who stands
# before the workbench takes the host's E, for the window to give them something
friend_apart() {
	local to; to=$(dc vm "aliases $(id_of vm 004F65)" | tr '|' '\n' | grep -E ' BuildArea02Activator ' | grep -oE 'here=[0-9A-F]{8}' | cut -d= -f2)
	if [[ $to =~ ^[0-9A-F]{8}$ ]] && [ "$to" != 00000000 ]; then dc vm "console player.moveto $to" >/dev/null
	else to="500 units beside it"; dc vm "console player.moveto $(bench vm) 500 0 0" >/dev/null; fi
	say "set-up: the friend is sent from the workbench ($to)"; sleep 4; wait_ingame vm 30
}
# lead_in <who>: "Power to the People" running in that game, by the quests' own debug starts (stage 0 of each)
lead_in() {
	local w=$1
	owned "$w" && done_there "$w" 100 && return
	say "set-up: the $w's lead-in quests done (stage 0 of DLC06MQ03 and of DLC06E01, their debug starts)"
	dc "$w" "queststart $(id_of "$w" 004840)" >/dev/null; sleep 2; dc "$w" "console setstage DLC06MQ03 0" >/dev/null
	wait_for 30 owned "$w" || verdict VOID "the vault is not the $w's own"
	runs "$w" DLC06E01 || { dc "$w" "queststart $(e01 "$w")" >/dev/null; sleep 2; }
	done_there "$w" 100 || dc "$w" "console setstage DLC06E01 0" >/dev/null
	wait_for 60 done_there "$w" 100 || verdict VOID "DLC06E01 did not begin in the $w's game ($(dc "$w" "stages $(e01 "$w")" | cut -c1-160))"
	sleep 10
}
_has3d() { [ "$(field "$(dc "$1" "refinfo $2")" 3d)" = true ]; }
_finish() { dc "$1" "wsfinish $2 $(bench "$1")" | grep -q '^finished'; }
generator() {   # generator <who>: a generator of that player's own at the vault's workbench
	local g; [ -n "$(kept "generator-$1")" ] && return
	g=$(dc "$1" "wsreport place $GENERATOR $(bench "$1") quiet" | grep -oE 'placed [0-9A-F]{8}' | cut -d' ' -f2)
	[ -n "$g" ] || verdict VOID "the $1's generator was not made"
	wait_for 15 _has3d "$1" "$g"; wait_for 15 _finish "$1" "$g" || verdict VOID "the $1's generator $g was not finished"
	say "set-up: the $1's own generator $g (wsreport place, wsfinish): $(health "$1" "$g")"; keep "generator-$1" "$g"
}
set_up() {
	[ "$(kept ready)" = yes ] && { join; return; }
	leave
	to_vault vm; set_there vm; lead_in vm; generator vm
	to_vault host; set_there host; lead_in host; generator host
	join; to_vault vm; keep ready yes
}

# build: the host's bike through the real menu, once
build() {
	local want g i
	set_up; [ -n "$(kept bike)" ] && return
	holds host 00000000 || verdict VOID "the host's quest holds $(held host) as the bike before one is built"
	done_there host 200 || { say "set-up: the host's stage 200, build the bike (console setstage)"; dc host "console setstage DLC06E01 200" >/dev/null; }
	wait_for 20 done_there host 200 || verdict VOID "stage 200 is not done in the host's game"
	wait_for 30 done_there vm 200 || bad "the host's stage 200 did not reach the friend's game"
	sleep 5; want=$(id_of host 004BF9)
	friend_apart; dc host focus >/dev/null
	ws_enter_real host "$(bench host)" || verdict VOID "the host's E at the vault's workbench opened no workshop mode ($ENTER_SAID; rollover '$ROLLOVER')"
	ws_top host || verdict VOID "the build menu did not go back to its top ($(ws_path host))"
	ws_nav host SPECIAL || verdict VOID "the bike's row: $WS_NAV"
	for i in $(seq 1 20); do [ "$(field "$(ws_state host)" heldBase)" = "$want" ] && break; rkey host $VK_RIGHT; sleep 0.7; done
	g=$(field "$(ws_state host)" held)
	[ "$(field "$(ws_state host)" heldBase)" = "$want" ] && [ "$g" != 00000000 ] || verdict VOID "the menu does not offer the bike's prototype $want ($(ws_path host); $(ws_state host | cut -c1-160))"
	ws_green host || verdict VOID "no spot by the workbench takes the bike ($(ws_state host | grep -oE 'canPlace=[a-z]+ placeStatus=[0-9]+'))"
	rkey host $VK_ENTER; sleep 1.5
	[ "$(field "$(ws_state host)" held)" != "$g" ] && there host "$g" || verdict VOID "the host's Enter put no bike down"
	ws_leave host; say "the host built the bike $g through the menu"; keep bike "$g"
	wait_for 40 holds host "$g" || verdict VOID "the host's own quest does not hold the bike: $(held host)"
	to_vault vm   # back to the workbench, where the bike stands
}

_has_copy() { [ -n "$(ws_copy_of vm "$(kept bike)")" ]; }
built() {
	build
	wait_for 20 _has_copy || bad "the friend's game has no copy of the bike"
	wait_for 30 holds_copy || bad "the friend's quest holds $(held vm), the copy is $(ws_copy_of vm "$(kept bike)")"
	wait_for 20 done_there host 250 || verdict VOID "the host's quest did not go on with the bike built"
	wait_for 20 done_there vm 250 || bad "the quest did not go on in the friend's game"
	wait_for 20 same_objectives || bad "the objectives differ: host '$(objectives host)', friend '$(objectives vm)'"
	wait_for 20 ready host || verdict VOID "the host's own quest does not have the bike as ready"
	wait_for 20 ready vm || bad "the friend's quest does not have the bike as ready"
	end "the friend's quest holds the friend's copy of the bike, and stands where the host's does"
}

saved() {
	local c stood
	build; wait_for 60 holds_copy || verdict VOID "the friend's quest does not hold the copy: $(held vm)"
	c=$(held vm); to_vault vm; stood=$(_ws_stand vm "$c")   # where it stands: another thing made later may get the same id
	say "the friend saves in the session with the copy $c in the quest (a real F5)"
	rquicksave vm || verdict VOID "the friend's quick save was not written"
	wait_for 30 holds_copy || bad "after the save the friend's quest holds $(held vm), not the copy"
	leave
	wait_for 20 holds vm 00000000 || bad "after leaving the friend's quest still holds $(held vm)"
	say "the friend alone loads that save (a real F9)"
	rquickload vm || verdict VOID "the friend's game did not come back from the load"
	sleep 20; joined && verdict VOID "the friend is in the session again: the save was not loaded alone"
	holds vm 00000000 || bad "in the save loaded alone the quest holds $(held vm)"
	there vm "$c" && _ws_same "$stood" "$(_ws_stand vm "$c")" && bad "in the save loaded alone the copy $c is there: $(dc vm "refinfo $c" | cut -c1-160)"
	ready vm && bad "in the save loaded alone the quest has a bike as ready"
	done_there vm 200 || bad "the friend's save lost the quest's stage 200"
	join; to_vault vm
	wait_for 90 holds_copy || bad "back in the session the friend's quest holds $(held vm), the copy is $(ws_copy_of vm "$(kept bike)")"
	end "the friend's save, loaded alone, holds nothing of ours, and back in the session the quest holds the copy again"
}

_damaged() { [ "$(health host "$1")" != "$2" ]; }
blast() {
	local hg vg h0 v0 v1
	build; wait_for 60 holds_copy || verdict VOID "the friend's quest does not hold the copy: $(held vm)"
	done_there host 600 && verdict VOID "stage 600 is done already: a fresh world is needed"
	to_vault host; to_vault vm
	hg=$(kept generator-host); vg=$(kept generator-vm)
	h0=$(health host "$hg"); v0=$(health vm "$vg")
	[ -n "$h0" ] && [ -n "$v0" ] || verdict VOID "the generators' state can't be read (host '$h0', friend '$v0')"
	say "before: the host's generator $h0, the friend's own $v0. The host's stage 600 (console setstage)"
	rmark vm blast; dc host "console setstage DLC06E01 600" >/dev/null
	wait_for 40 _damaged "$hg" "$h0" || verdict VOID "the host's stage 600 damaged nothing: $(health host "$hg")"
	wait_for 30 done_there vm 600 || bad "stage 600 is not done in the friend's game"
	rsince vm blast | grep -q 'stage 600 marked done without its script' || bad "the friend's log does not say that stage 600's script was left to the host's game"
	sleep 25   # the script's own waits, up to a second for each generator
	v1=$(health vm "$vg"); say "after: the host's generator $(health host "$hg"), the friend's own $v1"
	[ "$v1" = "$v0" ] || bad "the friend's own generator was damaged in the session: $v1, before $v0"
	wait_for 20 same_objectives || bad "the objectives differ: host '$(objectives host)', friend '$(objectives vm)'"
	leave; sleep 15
	v1=$(health vm "$vg"); there vm "$vg" || bad "after leaving the friend's own generator is not there"
	[ "$v1" = "$v0" ] || bad "after leaving the friend's own generator is damaged: $v1, before $v0"
	say "look: the friend alone after stage 600: $(dc vm "stages $E01V" | cut -c1-200); objectives $(objectives vm)"
	end "stage 600 damaged the host's generators, and the friend's own is as it was"
}

need_session
[ "$(field "$(dc host rules)" sharedWorkshop)" = true ] || verdict VOID "the host's bSharedWorkshop is off"
case "$PART" in built | saved | blast) "$PART" ;; *) verdict VOID "no part '$PART'" ;; esac
