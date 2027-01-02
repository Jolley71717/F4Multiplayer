#!/bin/bash
# vault88-owner.sh <part>: one part of the vault88-owner plan: who has Vault 88's workbench and build areas when one player puts a control
# board in (src/game/VaultRules.h).
#
# Parts, each of which makes what it needs when no part before it did, so any one runs alone:
#   bench   The friend puts a control board into the vault's workbench (a real E). The vault is the host's too, no friend runs it, and
#           the host's own E there opens build mode.
#   area    The host puts a control board into a build area's panel (a real press). The area is open in the friend's game, and the friend's
#           own E at that panel opens build mode, with no board on them. The workbench's build budget (WorkshopMaxTriangles) rises once in
#           both games, by what the panel adds.
#   alone   The friend's quick save (a real F5), out of the session, loaded alone (a real F9): the vault and the area are still theirs,
#           and their E opens build mode.
#   looks   No check: the big door's state in both games before and after the host uses its console, and a piece of rubble that the friend
#           scraps, in both games. Written to looks.txt.
#
# Set-up, by console and the dev channel, said so: both games in the vault, DLC06MQ02 and DLC06MQ04 begun, one control board for each player.
# The host never saves.
#
# Exit 0 when all held (REPRO: NO), 1 when something did not (REPRO: YES, each one named), 2 when the scene was not reached (VOID).
cd "$(dirname "$0")" || exit 2
REPRO_NAME=vault88-owner
REPRO_OUT=${REPRO_OUT:-${PLAN_OUT:+$PLAN_OUT/vault88-owner}}
. ./lib.sh
. "$RIG/rigops.sh" 2>/dev/null
REPRO_YES_EXIT=1
run_cap "${REPRO_CAP:-2400}"
STATE=${PLAN_OUT:-$REPRO_OUT}/vault88-owner.state
PART=$1; touch "$STATE"

BAD=""
bad() { BAD="$BAD [$1]"; say "FAIL: $1"; }
end() { [ -z "$BAD" ] || verdict YES "$PART:$BAD"; verdict NO "$PART: $1"; }
kept() { sed -n "s/^$1 //p" "$STATE" | tail -1; }
keep() { echo "$1 $2" >> "$STATE"; }

# the plugin's place in each game's load order: read, as the two can differ
_quest() { dc "$1" "quests edid:$2" | grep -oE "[0-9A-F]{8} $2 " | head -1 | cut -c1-8; }
MQ02H=$(_quest host DLC06MQ02); MQ02V=$(_quest vm DLC06MQ02)
[ -n "$MQ02H" ] && [ -n "$MQ02V" ] || verdict VOID "Vault-Tec Workshop is not in both games (host '$MQ02H', friend '$MQ02V')"
id_of() { if [ "$1" = host ]; then echo "${MQ02H:0:2}$2"; else echo "${MQ02V:0:2}$2"; fi; }   # id_of <who> <the last six digits>
mq02() { id_of "$1" 00480B; }
mq04() { id_of "$1" 004F65; }
bench() { id_of "$1" 000FEF; }
VAULT=DLC06:VaultWorkshopScript; PANEL=DLC06:VaultWorkshopActivatorScript

joined() { dc vm 'net status' | grep -q 'status=joined'; }
not_joined() { ! joined; }
leave() { joined || return 0; dc vm 'net leave' >/dev/null; wait_for 20 not_joined || verdict VOID "the friend did not leave"; sleep 5; wait_ingame vm 30 || verdict VOID "the friend's game is not in play"; }
join() { joined || ops_vm_join >/dev/null || verdict VOID "the friend did not join"; wait_ingame vm 30; dc vm 'god on' >/dev/null; }
done_there() { dc "$1" "stages $2" | grep -qE "done\([0-9]+\)=([0-9]+,)*$3(,| )"; }
runs() { dc "$1" "quests edid:$2" | grep -qE " $2 .*running=(true|yes|1)"; }
owned() { [ "$(field "$(dc "$1" "scriptvars $(bench "$1") $VAULT OwnedByPlayer")" OwnedByPlayer)" = true ]; }
open_area() { [ "$(field "$(dc "$1" "scriptvars $2 $PANEL bActive")" bActive)" = true ]; }   # open_area <who> <panel>
# panel <who>: the first build area's panel, by the alias MQ04 holds it in
panel() { dc "$1" "aliases $(mq04 "$1")" | tr '|' '\n' | grep -E ' BuildArea02Activator ' | grep -oE 'here=[0-9A-F]{8}' | cut -d= -f2; }
# budget <who>: the workbench's WorkshopMaxTriangles now, by the id the game's own workshop script names
budget() {
	local w; w=$(field "$(dc "$1" "scriptvars $(bench "$1") $VAULT WorkshopParent")" WorkshopParent)
	w=$(field "$(dc "$1" "scriptvars $w WorkshopParentScript WorkshopMaxTriangles")" WorkshopMaxTriangles)
	dc "$1" "av $(bench "$1") $w" | awk '/^[0-9]/ { printf "%.0f", $1 }'   # a round value is said as 3e+06
}
runners() { field "$(dc host wsputaway)" runners; }

in_vault() { dc "$1" status | grep -q "Vault 88\|DLC06VaultWorkshop"; }
_loaded() { [ "$(field "$(dc "$1" "refinfo $2")" 3d)" = true ]; }
to_ref() {   # to_ref <who> <ref>: by console
	in_vault "$1" || { say "set-up: the $1 goes to the vault (console coc DLC06VaultWorkshop)"; dc "$1" "console coc DLC06VaultWorkshop" >/dev/null; sleep 10; wait_ingame "$1" 60; }
	dc "$1" "console player.moveto $2" >/dev/null; sleep 4; wait_ingame "$1" 30; dc "$1" 'god on' >/dev/null
	wait_for 30 _loaded "$1" "$2" || verdict VOID "the $1 is not at $2 ($(dc "$1" "refinfo $2" | cut -c1-120))"
}
board() {   # board <who> [panel]: one control board for that player, the workbench's, or the panel's: each build area takes its own
	local id; id=$(field "$(dc "$1" "scriptvars ${2:-$(bench "$1")} $([ -n "${2:-}" ] && echo $PANEL || echo $VAULT) DLC06WorkshopControlBoard")" DLC06WorkshopControlBoard)
	[[ $id =~ ^[0-9A-F]{8}$ ]] || verdict VOID "the control board's id can't be read in the $1's game ('$id')"
	say "set-up: one control board for the $1 (console additem $id)"; dc "$1" "console player.additem $id 1" >/dev/null; sleep 1
}
set_up() {
	local w
	join
	[ "$(kept ready)" = yes ] && return
	for w in vm host; do
		to_ref "$w" "$(bench "$w")"
		owned "$w" && verdict VOID "the vault is the $w's already: a fresh world is needed"
		wait_for 150 done_there "$w" "$(id_of "$w" 00080C)" 20 || verdict VOID "the add-on has not set its settlement up in the $w's game (DLC06WorkshopParent stage 20)"
	done
	say "set-up: DLC06MQ02 and DLC06MQ04 begun in both games (queststart)"
	for w in vm host; do
		runs "$w" DLC06MQ02 || dc "$w" "queststart $(mq02 "$w")" >/dev/null
		runs "$w" DLC06MQ04 || dc "$w" "queststart $(mq04 "$w")" >/dev/null
		sleep 3
		runs "$w" DLC06MQ02 && runs "$w" DLC06MQ04 || verdict VOID "the vault's quests did not begin in the $w's game"
		done_there "$w" "$(mq02 "$w")" 400 && verdict VOID "stage 400 is done in the $w's game already"
	done
	keep ready yes
}
# apart <who> <ref>: the other player is sent from there (console), to the first area's panel or from it to the workbench: a friend who
# stands before it takes the E, for the window to give them something
apart() {
	joined || return 0; local o=host to; [ "$1" = host ] && o=vm
	to=$(panel "$o"); [ "$2" = "$(bench "$1")" ] || to=$(bench "$o")
	[[ $to =~ ^[0-9A-F]{8}$ ]] && [ "$to" != 00000000 ] || verdict VOID "no place to send the $o to"
	to_ref "$o" "$to"
}
# opens <who> <ref>: that player's real E there opens build mode; left again
opens() { apart "$1" "$2"; ws_enter_real "$1" "$2" || { ENTER_SAID="$ENTER_SAID $(press_facts "$1")"; return 1; }; ws_leave "$1"; }

bench_in() {
	set_up; [ "$(kept bench)" = yes ] && return
	to_ref vm "$(bench vm)"; board vm
	opens vm "$(bench vm)" || verdict VOID "the friend's E at the vault's workbench opened no build mode ($ENTER_SAID; rollover '$ROLLOVER')"
	owned vm || verdict VOID "the friend's board did not make the vault theirs"
	done_there vm "$(mq02 vm)" 400 || verdict VOID "the friend's press did not set stage 400"
	say "the friend put the board in: the vault is theirs"; keep bench yes
}
bench_part() {
	bench_in
	wait_for 20 done_there host "$(mq02 host)" 400 || bad "stage 400 did not reach the host's game"
	wait_for 15 owned host || bad "the vault is not the host's"
	sleep 25   # past the 20 s a settlement won by a friend waits for the host's word
	[ "$(runners)" = 0 ] || bad "a friend runs the vault (runners=$(runners))"
	to_ref host "$(bench host)"
	opens host "$(bench host)" || bad "the host's E at the workbench opens no build mode ($ENTER_SAID)"
	end "the friend's board made the vault both players', and the host runs it"
}

area_in() {
	local p w n; bench_in; [ "$(kept area)" = yes ] && return
	wait_for 30 owned host || verdict VOID "the vault is not the host's"
	p=$(panel host); [[ $p =~ ^[0-9A-F]{8}$ ]] && [ "$p" != 00000000 ] || verdict VOID "the build area's panel was not found ($(dc host "aliases $(mq04 host)" | cut -c1-200))"
	open_area host "$p" && verdict VOID "the area is open in the host's game already"
	to_ref vm "$(panel vm)"; to_ref host "$p"; board host "$p"
	for w in host vm; do
		n=$(budget "$w"); [ -n "$n" ] || verdict VOID "the build budget can't be read in the $w's game"
		keep "budget-$w" "$n"
	done
	say "the build budget before: host $(kept budget-host), friend $(kept budget-vm)"
	opens host "$p" || verdict VOID "the host's press at the panel $p opened no build mode ($ENTER_SAID; rollover '$ROLLOVER')"
	open_area host "$p" || verdict VOID "the host's board did not open the area"
	say "the host put the board in: the area of panel $p is open"; keep area yes
}
area_part() {
	area_in; local p w n adds; p=$(panel vm)
	wait_for 60 open_area vm "$p" || bad "the area is not open in the friend's game"
	to_ref vm "$p"
	opens vm "$p" || bad "the friend's E at the panel opens no build mode ($ENTER_SAID)"
	sleep 35   # past the 30 s after which a call counts as never run
	adds=$(field "$(dc host "scriptvars $(panel host) $PANEL MaxTriangles")" MaxTriangles)
	is_int "$adds" || verdict VOID "what the panel adds to the build budget can't be read ('$adds')"
	for w in host vm; do
		n=$(budget "$w"); say "the build budget of the $w's game: $(kept "budget-$w") before, $n after; the panel adds $adds"
		[ -n "$n" ] && [ $((n - $(kept "budget-$w"))) -eq "$adds" ] || bad "the $w's build budget went from $(kept "budget-$w") to $n, the panel adds $adds"
	done
	end "the host's board opened the area for both, and the build budget rose once in each game"
}

alone_part() {
	area_in; local p; p=$(panel vm); to_ref vm "$p"
	wait_for 40 open_area vm "$p" || verdict VOID "the area is not open in the friend's game"
	rquicksave vm || verdict VOID "the friend's quick save was not written"
	leave
	say "the friend alone loads that save (a real F9)"
	rquickload vm || verdict VOID "the friend's game did not come back from the load"
	sleep 15; joined && verdict VOID "the friend is in the session again: the save was not loaded alone"
	owned vm || bad "in the save loaded alone the vault is not the friend's"
	open_area vm "$p" || bad "in the save loaded alone the area is shut"
	opens vm "$p" || bad "alone, the friend's E at the panel opens no build mode ($ENTER_SAID)"
	join
	end "the friend's save, loaded alone, has the vault and the area"
}

# addon_refs <who> <a `refs` reply>: the references in it that the add-on placed
addon_refs() { tr ';' '\n' <<<"$2" | sed 's/^ //' | grep -oE "^$(id_of "$1" '')[0-9A-F]{6} " | tr -d ' '; }
note() { echo "$*" | tee -a "$REPRO_OUT/looks.txt"; }
looks_part() {
	local w r h v d c
	bench_in
	# the rubble: an activator by the workbench, of those the quest has the player clear
	to_ref host "$(bench host)"; to_ref vm "$(bench vm)"
	h=$(dc vm 'refs 27 4000 Rubble'); note "rubble near the friend: $(cut -c1-300 <<<"$h")"
	r=$(addon_refs vm "$h" | head -1)
	if [ -n "$r" ]; then
		note "the friend scraps $r: $(dc vm "wsscrap $r engine" | cut -c1-200)"; sleep 10
		for w in vm host; do note "$w: $(dc $w "refinfo $(id_of $w "${r:2}")" | cut -c1-160); stage 500 $(done_there $w "$(mq02 $w)" 500 && echo done || echo 'not done')"; done
	fi
	# the big door: by the intercom at the vault's entrance
	c=$(dc host "aliases $(id_of host 0043E5)" | tr '|' '\n' | grep -E ' Intercom ' | grep -oE 'here=[0-9A-F]{8}' | cut -d= -f2)
	[[ $c =~ ^[0-9A-F]{8}$ ]] && [ "$c" != 00000000 ] || { note "the big door: the intercom was not found, not looked at"; end "looked at"; }
	for w in host vm; do dc $w "console player.moveto $(id_of $w "${c:2}")" >/dev/null; sleep 8; wait_ingame $w 60; done
	h=$(dc host 'refs 27 6000 Door'); note "doors near the host: $(cut -c1-400 <<<"$h")"
	d=$(addon_refs host "$h")
	for v in $d; do note "before: $v host $(dc host "openstate $v" | cut -c1-90) | friend $(dc vm "openstate $(id_of vm "${v:2}")" | cut -c1-90)"; done
	dc host 'aimat name:console' >/dev/null; sleep 1; rkey host "$VK_E" 100; sleep 30
	for v in $d; do note "after the host's press at the console: $v host $(dc host "openstate $v" | cut -c1-90) | friend $(dc vm "openstate $(id_of vm "${v:2}")" | cut -c1-90)"; done
	end "looked at"
}

need_session
[ "$(field "$(dc host rules)" sharedWorkshop)" = true ] || verdict VOID "the host's bSharedWorkshop is off"
case "$PART" in bench | area | alone | looks) "${PART}_part" ;; *) verdict VOID "no part '$PART'" ;; esac
