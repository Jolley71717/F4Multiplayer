#!/bin/bash
# vats-companion.sh [rounds]: VATS targets a friend's companion. Player report: in a session VATS locks onto a friend's
# Dogmeat first (the nearest target), so the shots go at the dog instead of the enemies around it. Since 0.25.0 VATS leaves a
# friend's companion out (bVatsSkipsFriendsCompanions, your own setting, on by default) unless it is hostile to you; the
# engine already leaves your own companion out (it is your teammate).
# The VM's player recruits Dogmeat; the host's player is the one in VATS, with raiders round it. Each round the host turns to
# the dog (dev turnto, a look) and enters VATS with a real Q, the dev channel's `vatstargets` reads the VATS menu's own targets
# (what VATS shows and cycles through, the hook's word already in it; the potential target list is only the gather's scratch,
# empty between frames), and a real Tab leaves VATS. The rounds cycle through:
#   on      the setting on (the default): the dog must not be in the list, and the hook's count of companions left out grows
#   off     the setting off for the run (dev `vatstargets companions off`): the control. The dog must be in the list (marked
#           "(friend's companion)"), which proves it stood within VATS's reach and in view; with it never there the run is VOID
#   alone   the setting on and no raider: only the friend's stand-in and the friend's dog are near, so VATS must not open
#   own     the VM's player turns to its own Dogmeat and enters VATS (real Q): the engine's rule, untouched, leaves him out
# Hostility (a friend's companion hostile to us stays a target) is not made on the rig: the unit tests hold that rule.
# Set-up, said so where it happens: both games to RedRocketExt by console coc (Dogmeat's place); Dogmeat let go wherever an
# alias holds him (console, the Followers script's quiet dismissal), his quest's stage that lets him follow set in the VM's game
# and the VM's recruit by console (cqf FollowersScript.SetDogmeatCompanion, then evp), as steps.sh's companions step does; each
# player a 10mm, its ammo and 2000 action points (console); raiders made round the host with the dev channel's spawnenemies and
# held where they stand (console setrestrained 1). Both players have god mode.
# REPRO: YES when an `on` round lists the friend's dog, an `alone` round opens VATS, or an `own` round lists the VM's own dog;
# NO when none did and the `off` control listed the dog; VOID when VATS never opened, the host's game never knew the dog as
# the friend's, or the control never listed him (said apart: VATS's list read empty, or it held others but not the dog).
cd "$(dirname "$0")" || exit 2
. ./lib.sh
ROUNDS=${1:-8}; CELL=${CELL:-RedRocketExt}; DOG=${DOG:-0001D162}; DOG_QUEST=${DOG_QUEST-0006DFAF 4}
RAIDER=${RAIDER:-001AE38D}; PISTOL=00004822; AMMO=0001F276; VK_Q=0x51
VARIANTS=(on off alone own)
run_cap $((600 + ROUNDS * 120))
need_session

vats_up() { [ "$(field "$(dc "$1" timescale)" vatsMenu)" = true ]; }
vats_down() { local t; t=$(dc "$1" timescale); [ -n "$t" ] && [ "$(field "$t" vatsMenu)" = false ]; }
leave_vats() { rkey "$1" "$VK_TAB" 100; wait_for 5 vats_down "$1" || dc "$1" 'menu VATSMenu cancel' >/dev/null; }
dog_held() { dc "$1" companions | grep -oE "DogmeatCompanion=[0-9A-F]{8}" | cut -d= -f2; }
dismiss_dog() { dc "$1" "console cqf Followers \"FollowersScript.DismissDogmeatCompanion\" 0 1" >/dev/null; }
# targets <who>: the VATS menu's own targets as `vatstargets` says them ("menu targets N: id@distance(...) ...", or "menu
# targets closed:" with VATS shut). The menu's update rebuilds that list on another thread, so an empty read is read again.
targets() {
	local t i
	for i in 1 2 3 4; do
		t=$(dc "$1" vatstargets | grep -oE 'menu targets [^:]*:[^|]*')
		grep -qE '^menu targets [1-9][0-9]*:' <<<"$t" && break
		sleep 0.3
	done
	echo "$t"
}
# known_to_host: the host's hook lists the dog among the friends' companions it leaves out
known_to_host() { dc host vatstargets | grep -oE "friends' companions [0-9]+:.*" | grep -q "$DOG"; }
skipped_count() { field "$(dc host 'net status')" vatsCompanionsSkipped; }
kit() {
	dc "$1" "console player.additem $PISTOL 1" >/dev/null; dc "$1" "console player.additem $AMMO 300" >/dev/null
	dc "$1" "console player.equipitem $PISTOL" >/dev/null; dc "$1" "draw on" >/dev/null
	dc "$1" 'console player.setav actionpoints 2000' >/dev/null; dc "$1" 'console player.restoreav actionpoints 2000' >/dev/null
}
RAIDERS=""
raiders() {
	local r
	RAIDERS=$(dc host "spawnenemies $RAIDER 3 450" | grep -oE 'ids=[^ ]*' | cut -d= -f2 | tr ',' ' ')
	for r in $RAIDERS; do dc host "console $r.setrestrained 1" >/dev/null; done
}
clear_raiders() { local r; for r in $RAIDERS; do dc host "remove $r" >/dev/null; done; RAIDERS=""; }
end_steps() {
	clear_raiders
	dc host 'vatstargets companions on' >/dev/null
	for w in host vm; do vats_down "$w" || dc "$w" 'menu VATSMenu cancel' >/dev/null; done
	[ -n "$(dog_held vm)" ] && dismiss_dog vm
}
on_end end_steps

# ---- set-up ------------------------------------------------------------------------------------------------------------------------
say "set-up: both games to $CELL by console coc; a 10mm, ammo and 2000 action points each by console; god mode on both"
enter_both "$CELL" 16
for w in host vm; do dc "$w" 'god on' >/dev/null; kit "$w"; done
for w in host vm; do
	if [ -n "$(dog_held "$w")" ]; then say "set-up: the $w's Dogmeat alias holds him: let go by console (quiet dismissal)"; dismiss_dog "$w"; sleep 4; fi
done
if [ -n "$DOG_QUEST" ]; then say "set-up: the VM's console sets stage $DOG_QUEST (Dogmeat's own quest: he may follow)"; dc vm "console setstage $DOG_QUEST" >/dev/null; sleep 2; fi
say "set-up: the VM's player recruits Dogmeat by console (FollowersScript.SetDogmeatCompanion, then evp)"
dc vm "console cqf Followers \"FollowersScript.SetDogmeatCompanion\" $DOG" >/dev/null; sleep 1; dc vm "console $DOG.evp" >/dev/null
vm_holds_dog() { [ "$(dog_held vm)" = "$DOG" ]; }
scene_live "the VM's Dogmeat alias holds him" 20 vm_holds_dog
dc host 'vatstargets companions on' >/dev/null
scene_live "the host's game knows Dogmeat as the friend's companion (vatstargets)" 40 known_to_host
say "host: $(dc host vatstargets | cut -c1-300)"
rmark host; rmark vm
SK0=$(skipped_count); is_int "$SK0" || SK0=0
ON=0; ON_LISTED=0; OFF=0; OFF_LISTED=0; OFF_EMPTY=0; ALONE=0; ALONE_OPENED=0; OWN=0; OWN_LISTED=0; OPENED=0; EMPTY=0

for R in $(seq 1 "$ROUNDS"); do
	v=${VARIANTS[$(((R - 1) % ${#VARIANTS[@]}))]}
	clear_raiders
	[ "$v" = alone ] || raiders
	sleep 2
	who=host; [ "$v" = own ] && who=vm
	[ "$v" = off ] && dc host 'vatstargets companions off' >/dev/null || dc host 'vatstargets companions on' >/dev/null
	dc "$who" 'console player.restoreav actionpoints 2000' >/dev/null
	dc "$who" "turnto $DOG 300 aim" >/dev/null; sleep 0.8
	dd=$(dist_xy "$(pos_of "$who")" "$(field "$(dc "$who" "refinfo $DOG")" x) $(field "$(dc "$who" "refinfo $DOG")" y)")
	rkey "$who" "$VK_Q" 100
	if ! wait_for 4 vats_up "$who"; then
		if [ "$v" = alone ]; then ALONE=$((ALONE + 1)); say "round $R (alone): VATS did not open on a real Q (dog ${dd:-?} u away): nothing to target, as it should"
		else say "round $R ($v): VATS did not open on a real Q (dog ${dd:-?} u away; raiders: $RAIDERS)"; fi
		continue
	fi
	OPENED=$((OPENED + 1)); sleep 1.2
	list=$(targets "$who")
	still=yes; vats_up "$who" || still=no   # VATS still open after the read (a list read after it shut says "closed")
	leave_vats "$who"
	listed=no; grep -q "$DOG@" <<<"$list" && listed=yes
	empty=no; grep -qE '^menu targets [1-9][0-9]*:' <<<"$list" || { empty=yes; EMPTY=$((EMPTY + 1)); }
	case $v in
		on) ON=$((ON + 1)); [ "$listed" = yes ] && ON_LISTED=$((ON_LISTED + 1)) ;;
		off) OFF=$((OFF + 1)); [ "$listed" = yes ] && OFF_LISTED=$((OFF_LISTED + 1)); [ "$empty" = yes ] && OFF_EMPTY=$((OFF_EMPTY + 1)) ;;
		alone) ALONE=$((ALONE + 1)); ALONE_OPENED=$((ALONE_OPENED + 1)) ;;
		own) OWN=$((OWN + 1)); [ "$listed" = yes ] && OWN_LISTED=$((OWN_LISTED + 1)) ;;
	esac
	say "round $R ($v): $who in VATS (dog ${dd:-?} u away; still open after the read: $still): dog listed=$listed | ${list:-no menu list}"
done
dc host 'vatstargets companions on' >/dev/null; clear_raiders
SK1=$(skipped_count); is_int "$SK1" || SK1=$SK0
rsince host > "$REPRO_OUT/run-host.log"; rsince vm > "$REPRO_OUT/run-vm.log"
say "host: $(dc host 'net status' | grep -oE 'vats[A-Za-z]*=[^ ]*' | paste -sd' ' -)"
say "host's log: $(grep -c "a friend's companion, is no VATS target" "$REPRO_OUT/run-host.log") line(s) of a friend's companion left out (the first few are logged)"
say "rounds: on $ON (dog listed $ON_LISTED), off $OFF (dog listed $OFF_LISTED, list empty $OFF_EMPTY), alone $ALONE (VATS opened $ALONE_OPENED), own $OWN (dog listed $OWN_LISTED); VATS open with its list read empty: $EMPTY of $OPENED; companions left out by the hook: $((SK1 - SK0))"
[ "$ON_LISTED" -gt 0 ] && verdict YES "VATS listed the friend's Dogmeat in $ON_LISTED of $ON rounds with bVatsSkipsFriendsCompanions on"
[ "$ALONE_OPENED" -gt 0 ] && verdict YES "VATS opened $ALONE_OPENED times with only the friend and the friend's Dogmeat near"
[ "$OWN_LISTED" -gt 0 ] && verdict YES "the VM's VATS listed its own Dogmeat in $OWN_LISTED of $OWN rounds"
[ "$OPENED" -gt 0 ] || verdict VOID "VATS never opened in $ROUNDS rounds"
[ "$OFF" -gt 0 ] && [ "$OFF_EMPTY" = "$OFF" ] && verdict VOID "VATS's own target list read empty in every off round ($OFF) while VATS was open: the read failed or nothing stood in view, so the on rounds prove nothing"
[ "$OFF_LISTED" -gt 0 ] || verdict VOID "the control never listed the dog (off rounds: $OFF, VATS's list held other targets): he was not within VATS's reach, so the on rounds prove nothing"
[ "$ON" -gt 0 ] || verdict VOID "no on round opened VATS"
[ $((SK1 - SK0)) -gt 0 ] || verdict VOID "the hook never counted a companion left out (vatsCompanionsSkipped stayed $SK0)"
verdict NO "VATS left the friend's Dogmeat out in all $ON on rounds, listed him in $OFF_LISTED of $OFF control rounds, did not open with only friends near ($ALONE rounds), and the VM's own dog stayed out ($OWN rounds)"
