#!/bin/bash
# emote-films.sh: films of the game's own animation files on our player, for the emotes (dev command idlefile).
# CLAIM    None: each file is played on the friend's own player in third person and filmed, for a person to judge. Pass or fail of no PR.
# SCENE    The friend (the VM), whose screen can be filmed, weapon away, on open ground.
# RESULT   Clips in the run's folder; `Playing` by what idlefile says; and whether the player walks and turns after each.
# REPRO: NO every part was played and filmed (exit 0). YES the player was not free after one (exit 1). VOID no third person (exit 2).
cd "$(dirname "$0")" || exit 2
. ./lib.sh
REPRO_YES_EXIT=1; run_cap 540; need_session; W=vm; BAD=""; R='Actors\Character\Animations\'
bad() { BAD="$BAD $1;"; say "FAIL $1"; }
back() { dc $W "idlefile 14 stop" >/dev/null; dc $W "pad unplug" >/dev/null; dc $W "mouse wheel 480" >/dev/null; }; on_end back
fetch() { local i; for i in $(seq 1 25); do scp -q -i "$VM_KEY" -o LogLevel=ERROR "$VM_SSH:C:/F4MP/rec.mp4" "$REPRO_OUT/$1.mp4" 2>/dev/null; ffprobe -v error "$REPRO_OUT/$1.mp4" >/dev/null 2>&1 && { say "clip $1.mp4"; return 0; }; sleep 1; done; say "clip $1: none"; }
cam() { dc $W controls | grep -oE 'camera=[0-9]+' | head -1 | cut -d= -f2; }
now() { date +%s%N; }
play() { say "  $1${2:+ $2}: $(dc $W "idlefile 14 $R$1${2:+ $2}")"; }
until_() { local left=$(( ($1 - $(now)) / 1000000 )); [ $left -gt 0 ] && sleep "$(awk -v l=$left 'BEGIN{printf "%.3f", l / 1000}')"; }   # until_ <ns>
free() { local p d; dc $W "idlefile 14 stop" >/dev/null; sleep 1; p=$(pos_of $W); dc $W 'pad stick l 0 1 900' >/dev/null; sleep 1.3; d=$(dist_xy "$p" "$(pos_of $W)"); dc $W 'pad unplug' >/dev/null; is_int "$d" && [ "$d" -ge 60 ] && say "  free after $1: walked $d units" || bad "after $1 the player walked only ${d:-?} units"; dc $W 'pad stick l 0 -1 900' >/dev/null; sleep 1.3; dc $W 'pad unplug' >/dev/null; }
once() { say "---- $1"; bash "$STAGE/film/vmrec.sh" 9 >/dev/null 2>&1; sleep 2.5; play "$2" once; sleep 6.5; fetch "$1"; free "$1"; }
chain() {   # chain <name> <enter> <its ms> <loop> <exit>
	local t; say "---- $1"; bash "$STAGE/film/vmrec.sh" 26 >/dev/null 2>&1; sleep 2.5; t=$(now); play "$2" once; until_ $((t + ($3 - 250) * 1000000)); play "$4"; sleep 10; play "$5" once; sleep 6; fetch "$1"; free "$1"
}
for i in 1 2 3 4 5; do [ "$(cam)" != 0 ] && break; dc $W focus >/dev/null; dc $W "mouse wheel -120" >/dev/null; sleep 1.2; done; [ "$(cam)" != 0 ] || verdict VOID "the friend's camera did not go to third person"
dc $W 'draw off' >/dev/null; dc $W 'sneak off' >/dev/null; sleep 1
once salute 'MT\Neutral\Military\PoseA_Salute1.hkx'; once nod 'MT\Neutral\PoseA_Agree1.hkx'; once boo 'Quest\Cheering\Stand\Booing1.hkx'; once winner 'Quest\Fighter\Winner.hkx'
F='Furniture\SittingOnFloor\Neutral\'; chain sit "${F}EnterFromStand.hkx" 4870 "${F}PoseA_Idle1.hkx" "${F}ExitToStand.hkx"
F='Furniture\PushUps\'; chain push-ups "${F}EnterFromStand.hkx" 3330 "${F}PoseA_Idle1.hkx" "${F}ExitToStand.hkx"
F='MT\Neutral\'; chain cower "${F}Enter_Cower1.hkx" 670 "${F}PoseA_Cower1.hkx" "${F}Exit_Cower1.hkx"
say "---- W while sitting"; F='Furniture\SittingOnFloor\Neutral\'; bash "$STAGE/film/vmrec.sh" 16 >/dev/null 2>&1; play "${F}EnterFromStand.hkx" once; sleep 4.6; play "${F}PoseA_Idle1.hkx"; sleep 2
p=$(pos_of $W); rkey $W 0x57 1500; sleep 1.8; say "W held 1.5 s while sitting, before a stop: moved $(dist_xy "$p" "$(pos_of $W)") units"
dc $W "idlefile 14 stop" >/dev/null; sleep 0.3; p=$(pos_of $W); rkey $W 0x57 1500; sleep 1.8; say "W held 1.5 s after the stop: moved $(dist_xy "$p" "$(pos_of $W)") units"; fetch sit-and-walk; free sit-and-walk
[ -z "$BAD" ] || verdict YES "$BAD"
verdict NO "all were played and filmed: to be judged by eye"
