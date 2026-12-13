#!/bin/bash
# b02911.sh <command>: the checks of the 0.29.11 batch's plans (plans/952.plan, 953, 942, 943) that need more than one plan line.
# The host is at Sanctuary, the VM joined (runplan.sh's start). Real keys and real movement; console placement and console
# set-up only to reach a scene, said in the output. Values one call finds for a later one are kept in b02911.state in the run
# folder ($PLAN_OUT; $CHECKS outside a plan). batch.sh (from rig/batch-935) holds the other cases the plans run.
#   raiders on [n]   952's encounter: god mode on in both games, both players to the start spot (console setpos, said); the
#              host's console places n raiders (player.placeatme EncRaider02 n, default 3, said). Exit 0 once the VM's game
#              shows a copy of one of them (its "as our copy of player N's" line) within 40 s; 2 none placed or no copy
#   raiders off      the host's console disables and deletes them (said). Exit 0
#   vmload <save>    the VM's console loads that save (console load: the path the crash of 952 took); a message box on it is
#              answered with a real Enter (said, and counted: the load then starts outside the console's walk). Waits until
#              the VM is in the game again (its "Session: save loaded" line, or 40 s in the game). Exit 0 in the game; 2 never
#   vmlevel set <n>  942's set-up: the VM player's level read (the host's net status, lvl=) and kept, then console
#              player.setlevel n on the VM (said). Exit 0 once the host's net status shows the VM at n within 20 s; 1 not
#   vmlevel back     the VM's level put back to the one kept (console player.setlevel, said). Exit 0
#   lootcmp          repro/loot-rolls.sh (both games roll the same chests and bodies again with resetinventory, said, and
#              compare them stack for stack), its verdict as an exit code: 0 REPRO NO (every holder the same in both games),
#              1 REPRO YES (a holder differs), 2 VOID
#   listdraw         953's redraw: the host's shared storage on for the check (dev rules set sharedStorage on, said, put back
#              after); the host builds a crate by its workbench (wsreport place + wsfinish, said); the VM walks to its copy
#              and opens it with a real key (lib.sh ropen); the VM's RadAway taken out of its pockets (console removeitem,
#              said, given back after) so only the crate can list one; the menu's display objects dumped (dev gfx); the host
#              puts 3 RadAway in its crate (console additem, said; dev storage put, a menu's own transfer); once the VM's
#              copy holds them, the menu's display objects dumped again. Exit 0 when the VM's open menu lists RadAway after
#              the put (and not before), 1 when the copy holds it but the open menu does not list it (0.29.10: drawn only at
#              a category switch), 2 no scene
#   rescue           953's emptying: the host builds a Footlocker (base 00175500 comes stocked: 15 10mm rounds) by its
#              workbench (said); the VM's copy must hold none of them. The VM is given 5 Stimpaks and 4 RadAway (console
#              additem, said), walks to its copy (real movement) and puts them in (dev storage put); the host scraps its
#              Footlocker (dev wsscrap): the VM's copy goes and what it held comes back to the VM's pockets. Exit 0 when the
#              copy started empty and the VM's pockets hold exactly what was put (nothing lost, nothing doubled); 1 not; 2 no
#              scene. The rescued items are taken back out by console after
#   menumove [tries] 953's guard: a crate of the host's, the VM's copy holding six kinds of thing (console additem, dev
#              storage put, said); the VM opens it with a real key; the host scraps its crate (dev wsscrap) while the VM
#              presses a real E every ~0.15 s for 3 s (taking one thing at a time out of the copy). Up to `tries` (3) crates,
#              until a move is refused (the VM's transfersRefusedOnGone rose). Exit 0 when in every try the VM's pockets end
#              holding exactly what was put (nothing lost or doubled), whether or not a move fell in the window (said:
#              "hit" or "missed"); 1 a try lost or doubled something; 2 no scene
#   wireshape make   953's wire: the host builds a generator and a construction light (said); the VM asks a wire between its
#              copies of them (dev wswire: a friend's request; the host strings it outside workshop mode). The host's wire is
#              kept (its "WorkshopSync: wire <id> strung from" line). Exit 0 once strung; 2 not
#   wireshape copy   exit 0 when the host's wire has drawn geometry with a world bound radius above 0 (dev nodes) and the VM's
#              copy of it is placed with geometry too; 1 when either has none (0.29.10: radius 0, no shape); 2 no wire
#   wireshape clean  the host scraps the light and the generator (the wire goes with them). Exit 0
#   framegive mark   943's frame move: the VM's player position kept (in the borrowed suit: where the frame will stand)
#   framegive check  after the VM got out: exit 0 when the host's own frame (frameloan.sh's HOSTFRAME) stands within 60 u of
#              the kept spot, 1 farther, 2 nothing kept
# An unknown command prints this header and touches no game.
case "$1" in raiders|vmload|vmlevel|lootcmp|listdraw|rescue|menumove|wireshape|framegive) ;; *) awk 'NR > 1 && !/^#/ { exit } NR > 1' "${BASH_SOURCE[0]}"; exit 2 ;; esac
cd "$(dirname "${BASH_SOURCE[0]}")/../repro" || exit 2
REPRO_NAME=b02911-$1
. ./lib.sh
BENCH=000250FE; CRATE=002381BA; FOOTLOCKER=00175500; PLAYER=00000014
HX=-80500; HY=89300; HZ=7784
RAIDER02=000758AF; STIM=00023736; RADAWAY=00023742; AMMO10=0001F276; GUN=00004822; LASER=0009983B; CELLS=000C1897
GEN=00030386; WLIGHT=000D38D4
ST=${PLAN_OUT:-$CHECKS}/b02911.state; touch "$ST"
get() { sed -n "s/^$1=//p" "$ST" | tail -1; }
put() { grep -v "^$1=" "$ST" > "$ST.t"; echo "$1=$2" >> "$ST.t"; mv -f "$ST.t" "$ST"; }
standin() { dc "$1" 'net status' | grep -oE 'puppet=FF[0-9A-F]{6}' | head -1 | cut -d= -f2; }
n_of() { local v; v=$(dc "$1" "count $2 $3" | grep -oE '[0-9]+$'); echo "${v:-0}"; }   # n_of <who> <container> <item>
# host_ws_open: the host's Sanctuary workshop opened once and left (dev workshop enter / exit, set-up, said). A host that never
# opened a workbench's workshop in this launch answers a friend's request "the host hasn't opened that workshop yet" and its own
# builds make no copy for friends (the engine makes the workshop's data as it is first opened): batch 02911's first 953 run.
host_ws_open() {
	echo "set-up: the host's workshop at $BENCH opened once and left (dev workshop enter / exit)"
	dc host "workshop enter $BENCH" >/dev/null; sleep 5
	local i; for i in 1 2 3 4 5 6; do
		menu_open host MessageBoxMenu && { dc host focus >/dev/null; sleep 0.3; dc host "key 0x0D 80" >/dev/null; sleep 1.5; }
		dc host "workshop exit" >/dev/null; sleep 3
		[ "$(field "$(dc host workshop)" menu)" = true ] || break
	done
}
own_sanctuary() {
	local owned; owned=$(field "$(dc host "scriptvars $BENCH WorkshopScript OwnedByPlayer")" OwnedByPlayer)
	[ "$owned" = true ] || { echo "set-up: the host's Sanctuary made the host's (console SetOwnedByPlayer)"; dc host "console $BENCH.cf \"WorkshopScript.SetOwnedByPlayer\" 1" >/dev/null; sleep 3; }
	host_ws_open
}
start_spot() { echo "set-up: both players to the start spot by the workbench (console setpos)"; place host $HX $HY $HZ 45; place vm $((HX + 150)) $((HY + 100)) $HZ 45; sleep 4; }
# build_host <base>: the host builds one by its workbench (console placement: wsreport place + wsfinish); its reference
build_host() {
	local out ref; out=$(dc host "wsreport place $1 $BENCH"); ref=$(grep -o "[0-9A-F]\{8\}" <<<"$out" | head -1)
	[ -n "$ref" ] || { echo "the host's $1 was not placed: $out" >&2; return 1; }
	sleep 2; dc host "wsfinish $ref $BENCH" >/dev/null; sleep 3; echo "$ref"
}
_has_copy() { [ -n "$(ws_copy_of "$1" "$2")" ]; }
copy_wait() { wait_for "${3:-60}" _has_copy "$1" "$2" && ws_copy_of "$1" "$2"; }   # copy_wait <who> <ref> [s] (no eval: inside wait_for, $1 and $2 are its own)
# gfx_has <who> <tag> <text>: the open container menu's display objects dumped (dev gfx), and whether one shows that text
gfx_has() {
	rmark "$1" "$2"; dc "$1" "gfx ContainerMenu root 8" >/dev/null; sleep 1
	GFX_LINE=$(rsince "$1" "$2" | grep -E "gfx: [^ ]+ .*text='$3" | head -1)
	echo "  $1's container menu ($2): $(rsince "$1" "$2" | grep -c 'gfx: ') display objects; '$3' $([ -n "$GFX_LINE" ] && echo "listed: ${GFX_LINE:0:220}" || echo "not listed")"
	[ -n "$GFX_LINE" ]
}

case "$1" in
raiders)
	case "$2" in
	on)
		n=${3:-3}
		for w in host vm; do dc $w 'god on' >/dev/null; done
		start_spot
		S=$(standin host); b0=$(dc host actors | grep -oE 'FF[0-9A-F]{6}' | sort -u); rmark vm raiders
		echo "console set-up: the host places $n raiders (player.placeatme $RAIDER02 $n); god mode is on in both games"
		dc host "console player.placeatme $RAIDER02 $n" >/dev/null; sleep 6
		new=$(comm -13 <(echo "$b0") <(dc host actors | grep -oE 'FF[0-9A-F]{6}' | sort -u) | grep -v "^${S:-none}$" | tr '\n' ' ')
		put RAIDERS "$new"; echo "placed: ${new:-none}"
		[ -n "$new" ] || exit 2
		got=""; for t in $(seq 1 40); do
			got=$(rsince vm raiders | grep -oE "as our copy of player [0-9]+'s [0-9A-F]{8}" | head -1); [ -n "$got" ] && break; sleep 1; done
		echo "the VM's game: ${got:-no copy of the raiders of the host in 40 s}"; echo "host combat: $(dc host combat | cut -c1-200)"
		[ -n "$got" ] && exit 0; exit 2 ;;
	off)
		for r in $(get RAIDERS); do dc host "console $r.disable" >/dev/null; dc host "console $r.markfordelete" >/dev/null; done
		echo "console clean-up: the host's raiders $(get RAIDERS)disabled and marked for deletion"; put RAIDERS ""; exit 0 ;;
	*) echo "raiders on [n] | off"; exit 2 ;;
	esac ;;
vmload)
	S=$2; [ -n "$S" ] || { echo "vmload <save>"; exit 2; }
	rmark vm load; box=0
	echo "the VM's console loads $S (console load, in the session)"
	dc vm focus >/dev/null; dc vm "console load $S" >/dev/null; sleep 6; t0=$SECONDS; seen=""
	while [ $((SECONDS - t0)) -lt 180 ]; do
		if menu_open vm MessageBoxMenu; then box=$((box + 1)); echo "a message box on the load ('$(rmsgbox vm)'), answered with a real Enter"; rkey vm "$VK_ENTER" 200; sleep 2; continue; fi
		s=$(dc vm status)
		if grep -q 'ingame=true' <<<"$s" && ! menu_open vm LoadingMenu; then
			seen=$(rsince vm load | grep -m1 -oE "Session: save loaded; asking for the session's changes since #[0-9]+")
			{ [ -n "$seen" ] || [ $((SECONDS - t0)) -ge 40 ]; } && break
		fi
		sleep 3
	done
	wait_ingame vm 10 || { echo "the VM is not in the game $((SECONDS - t0 + 6)) s after the load (crashed or stuck): $(dc vm status | cut -c1-120)"; exit 2; }
	echo "the VM is in the game after $((SECONDS - t0 + 6)) s; ${seen:-no Session: save loaded line}; message boxes answered: $box; $(dc vm 'net status' | grep -oE 'status=[a-z]+|consoleGuard=[a-z]+|consoleHeld=[0-9]+|consoleDropped=[0-9]+|consoleLoops=[0-9]+' | tr '\n' ' ')"
	exit 0 ;;
vmlevel)
	lvl() { field "$(dc host 'net status')" lvl; }
	case "$2" in
	set)
		L0=$(lvl); [ -n "$L0" ] || { echo "the host's net status shows no lvl= for the VM's player"; exit 1; }
		put VMLVL0 "$L0"; n=${3:-60}
		echo "the VM's player is level $L0 (the host's net status); session npcLevel: $(field "$(dc host 'net status')" npcLevel) ($(field "$(dc host 'net status')" npcLevelRule))"
		echo "console set-up: the VM's player.setlevel $n"; dc vm "console player.setlevel $n" >/dev/null
		for t in $(seq 1 20); do [ "$(lvl)" = "$n" ] && break; sleep 1; done
		echo "now: the VM's player level $(lvl) in the host's net status; session npcLevel $(field "$(dc host 'net status')" npcLevel)"
		[ "$(lvl)" = "$n" ] ;;
	back)
		L0=$(get VMLVL0); [ -n "$L0" ] || { echo "no level kept"; exit 0; }
		echo "console clean-up: the VM's player.setlevel $L0 (its level before)"; dc vm "console player.setlevel $L0" >/dev/null; sleep 5
		echo "now: $(lvl) in the host's net status"; exit 0 ;;
	*) echo "vmlevel set <n> | back"; exit 2 ;;
	esac ;;
lootcmp)
	out=$(bash "$RIG/repro/loot-rolls.sh" 2>&1); echo "$out" | tail -40
	grep -q 'REPRO: NO' <<<"$out" && exit 0
	grep -q 'REPRO: YES' <<<"$out" && exit 1
	exit 2 ;;
listdraw)
	rule0=$(field "$(dc host rules)" sharedStorage)
	if [ "$rule0" != true ]; then echo "set-up: the host's shared storage on for this check (dev rules set sharedStorage on)"; dc host 'rules set sharedStorage on' >/dev/null; sleep 6; fi
	back_rule() { [ "$rule0" = true ] || { dc host 'rules set sharedStorage off' >/dev/null; echo "the host's shared storage off again"; }; }
	own_sanctuary; start_spot
	H=$(build_host $CRATE) || { back_rule; exit 2; }
	V=$(copy_wait vm "$H") || { echo "the VM made no copy of the host's crate $H"; dc host "wsscrap $H" >/dev/null; back_rule; exit 2; }
	sleep 8   # the host's game lists the storage containers near its player every few seconds
	echo "the host's crate $H, the VM's copy $V; keeper on the VM: $(dc vm "storage keeper $V" | cut -c1-140)"
	R0=$(n_of vm $PLAYER $RADAWAY); put RADAWAY0 "$R0"
	[ "$R0" -gt 0 ] && { echo "console set-up: the VM's $R0 RadAway out of its pockets (player.removeitem), given back after"; dc vm "console player.removeitem $RADAWAY $R0" >/dev/null; }
	echo "console set-up: the host is given 3 RadAway (player.additem)"; dc host "console player.additem $RADAWAY 3" >/dev/null; sleep 2
	rwalk vm "$V" 110 || true; echo "the VM walks to its copy: $WALKED"
	clean() { menu_open vm ContainerMenu && { rkey vm "$VK_TAB"; sleep 2; }; dc host "wsscrap $H" >/dev/null; sleep 4
		[ "$R0" -gt 0 ] && dc vm "console player.additem $RADAWAY $R0" >/dev/null; c=$(n_of host $PLAYER $RADAWAY); [ "$c" -gt 0 ] && dc host "console player.removeitem $RADAWAY $c" >/dev/null
		echo "clean-up: the menu closed (a real Tab), the host's crate scrapped (wsscrap), the VM's RadAway given back (console)"; back_rule; }
	ropen vm "$V" || { echo "no container menu on $V: $OPEN_WHY"; clean; exit 2; }
	echo "the VM's container menu is open on $V ($OPENED_BY)"; sleep 3
	d0=$(dc vm gifts | grep -oE 'redraws=[0-9]+ redrawRequests=[0-9]+'); echo "the VM's redraws before: $d0"
	if gfx_has vm before RadAway; then echo "RadAway is listed before the put (the VM's own side?): nothing to tell apart"; clean; exit 2; fi
	echo "the host puts 3 RadAway in its crate $H (dev storage put: the menu's own transfer): $(dc host "storage put $H $RADAWAY 3")"
	wait_for 20 eval '[ "$(n_of vm "$V" $RADAWAY)" -ge 3 ]' || { echo "the VM's copy $V never held the RadAway (holds $(n_of vm "$V" $RADAWAY)): the put did not reach it"; clean; exit 2; }
	sleep 3; d1=$(dc vm gifts | grep -oE 'redraws=[0-9]+ redrawRequests=[0-9]+')
	echo "the VM's copy holds $(n_of vm "$V" $RADAWAY) RadAway; the VM's redraws after: $d1"
	menu_open vm ContainerMenu || { echo "the VM's container menu closed meanwhile ($(menus vm))"; clean; exit 2; }
	gfx_has vm after RadAway; rc=$?
	[ $rc = 0 ] && echo "the open menu lists the RadAway the host put in, with no category switch" || echo "the open menu does not list the RadAway its copy holds (drawn only at a category switch)"
	clean; exit $((rc == 0 ? 0 : 1)) ;;
rescue)
	own_sanctuary; start_spot
	H=$(build_host $FOOTLOCKER) || exit 2
	V=$(copy_wait vm "$H") || { echo "the VM made no copy of the host's Footlocker $H"; dc host "wsscrap $H" >/dev/null; exit 2; }
	sleep 3; bad=0
	echo "the host's Footlocker $H holds $(n_of host "$H" $AMMO10) 10mm rounds; the VM's copy $V holds $(n_of vm "$V" $AMMO10): $(dc vm "contents $V" | cut -c1-160)"
	[ "$(n_of vm "$V" $AMMO10)" = 0 ] || { echo "the VM's copy was not emptied as it was made: it holds its base's stock"; bad=1; }
	s0=$(n_of vm $PLAYER $STIM); r0=$(n_of vm $PLAYER $RADAWAY)
	echo "console set-up: the VM is given 5 Stimpaks and 4 RadAway (player.additem)"; dc vm "console player.additem $STIM 5" >/dev/null; dc vm "console player.additem $RADAWAY 4" >/dev/null; sleep 2
	rwalk vm "$V" 120 || true; echo "the VM walks to its copy: $WALKED"
	echo "  put: $(dc vm "storage put $V $STIM 5"); $(dc vm "storage put $V $RADAWAY 4")"; sleep 8
	echo "before the scrap: pockets $(n_of vm $PLAYER $STIM)/$(n_of vm $PLAYER $RADAWAY) (were $s0/$r0), the VM's copy $(n_of vm "$V" $STIM)/$(n_of vm "$V" $RADAWAY), the host's $(n_of host "$H" $STIM)/$(n_of host "$H" $RADAWAY)"
	[ "$(n_of vm "$V" $STIM)" = 5 ] && [ "$(n_of vm "$V" $RADAWAY)" = 4 ] || { echo "the stash is not in the copy: no scene"; dc host "wsscrap $H" >/dev/null; exit 2; }
	echo "the host scraps its Footlocker (dev wsscrap)"; dc host "wsscrap $H" >/dev/null; sleep 10
	s1=$(n_of vm $PLAYER $STIM); r1=$(n_of vm $PLAYER $RADAWAY)
	echo "after the scrap: the VM's copy $V: $(dc vm "refinfo $V" | grep -oE 'deleted=[a-z]+|disabled=[a-z]+' | tr '\n' ' '); pockets $s1/$r1 (want $((s0 + 5))/$((r0 + 4)))"
	[ "$s1" = $((s0 + 5)) ] && [ "$r1" = $((r0 + 4)) ] || { echo "the stash did not come back whole: Stimpaks $((s1 - s0)) of 5, RadAway $((r1 - r0)) of 4"; bad=1; }
	[ "$s1" -gt "$s0" ] && dc vm "console player.removeitem $STIM $((s1 - s0))" >/dev/null; [ "$r1" -gt "$r0" ] && dc vm "console player.removeitem $RADAWAY $((r1 - r0))" >/dev/null
	echo "console clean-up: the rescued stash taken back out of the VM's pockets"
	exit $bad ;;
menumove)
	tries=${2:-3}; ITEMS="$STIM:5 $RADAWAY:4 $AMMO10:30 $GUN:1 $LASER:1 $CELLS:20"; bad=0; hits=0
	own_sanctuary
	for try in $(seq 1 "$tries"); do
		start_spot
		H=$(build_host $CRATE) || exit 2
		V=$(copy_wait vm "$H") || { echo "the VM made no copy of the host's crate $H"; dc host "wsscrap $H" >/dev/null; exit 2; }
		declare -A P0=(); for it in $ITEMS; do P0[${it%%:*}]=$(n_of vm $PLAYER "${it%%:*}"); done
		echo "try $try: the host's crate $H, the VM's copy $V; console set-up: the VM is given $ITEMS (player.additem) and puts them in (dev storage put)"
		rwalk vm "$V" 110 || true
		for it in $ITEMS; do dc vm "console player.additem ${it%%:*} ${it##*:}" >/dev/null; done; sleep 2
		for it in $ITEMS; do dc vm "storage put $V ${it%%:*} ${it##*:}" >/dev/null; sleep 0.5; done; sleep 6
		ropen vm "$V" || { echo "no container menu on $V: $OPEN_WHY"; dc host "wsscrap $H" >/dev/null; exit 2; }
		g0=$(field "$(dc vm gifts)" transfersRefusedOnGone); sleep 2
		echo "  the VM's menu is open on $V ($OPENED_BY); the host scraps its crate while the VM presses a real E every ~0.15 s"
		dc vm focus >/dev/null
		( for k in $(seq 1 20); do dc vm "key 0x45 40" >/dev/null; sleep 0.05; done ) & spam=$!
		sleep 0.6; dc host "wsscrap $H" >/dev/null; wait $spam; sleep 8
		menu_open vm ContainerMenu && { rkey vm "$VK_TAB"; sleep 2; }
		g1=$(field "$(dc vm gifts)" transfersRefusedOnGone)
		[ "${g1:-0}" -gt "${g0:-0}" ] && { hits=$((hits + 1)); hit="hit: $((g1 - g0)) move(s) refused"; } || hit="missed: no move fell between the scrap and the menu's close"
		line=""
		for it in $ITEMS; do id=${it%%:*}; want=$(( ${P0[$id]} + ${it##*:} )); have=$(n_of vm $PLAYER "$id"); line+=" $id:$have/$want"
			[ "$have" = "$want" ] || bad=1
			[ "$have" -gt "${P0[$id]}" ] && dc vm "console player.removeitem $id $((have - ${P0[$id]}))" >/dev/null; done
		echo "  try $try ($hit): the VM's pockets now/want:$line; transfersRefusedOnGone $g0 -> $g1"
		[ $bad = 1 ] && { echo "something was lost or doubled"; break; }
		[ $hits -gt 0 ] && break
	done
	echo "menumove: $hits of $try tries had a move refused; pockets $([ $bad = 0 ] && echo whole every try || echo 'NOT whole')"
	exit $bad ;;
wireshape)
	case "$2" in
	make)
		own_sanctuary
		echo "set-up: the host to the start spot, the VM 250 u behind it (console setpos); the host builds a generator and, turned (console setangle), a construction light (wsreport place, wsfinish)"
		place host $HX $HY $HZ 45; place vm $((HX - 200)) $((HY - 150)) $HZ 45; sleep 4
		G=$(build_host $GEN) || exit 2
		dc host "console player.setangle z 135" >/dev/null; sleep 1
		L=$(build_host $WLIGHT) || { dc host "wsscrap $G" >/dev/null; exit 2; }
		put WGEN "$G"; put WLIGHT "$L"
		wait_for 30 eval '[ -n "$(ws_copy_of vm "$G")" ] && [ -n "$(ws_copy_of vm "$L")" ]' || { echo "the VM has no copies of $G and $L"; exit 2; }
		VG=$(ws_copy_of vm "$G"); VL=$(ws_copy_of vm "$L"); rmark host wire
		echo "the host's generator $G and light $L, the VM's copies $VG and $VL; the VM asks a wire between them: $(dc vm "wswire $VG $VL" | cut -c1-160)"
		W=""; for t in $(seq 1 30); do W=$(rsince host wire | grep -oE 'WorkshopSync: wire [0-9A-F]{8} strung from' | head -1 | awk '{print $3}'); [ -n "$W" ] && break; sleep 1; done
		[ -n "$W" ] || { echo "the host strung no wire in 30 s"; exit 2; }
		put WIRE "$W"; echo "the host's wire $W: $(rsince host wire | grep -m1 "wire $W strung from" | cut -c1-300)"; sleep 6; exit 0 ;;
	copy)
		W=$(get WIRE); [ -n "$W" ] || { echo "no wire kept: make first"; exit 2; }
		hn=$(dc host "nodes $W"); echo "the host's wire: ${hn:0:300}"
		VW=""; for t in $(seq 1 20); do VW=$(ws_copy_of vm "$W"); [ -n "$VW" ] && break; sleep 1; done
		vn=$([ -n "$VW" ] && dc vm "nodes $VW"); echo "the VM's copy ${VW:-none}: ${vn:0:300}"
		ok=0
		grep -qE "; #[0-9]+ geom '[^']*' c=\([^)]*\) r=[1-9]" <<<"$hn" || { echo "the host's wire has no drawn geometry with a radius above 0"; ok=1; }
		[ -n "$VW" ] || { echo "the VM has no copy of the wire"; ok=1; }
		[ -z "$VW" ] || grep -qE "; #[0-9]+ geom '[^']*' c=\([^)]*\) r=[1-9]" <<<"$vn" || { echo "the VM's copy has no drawn geometry with a radius above 0"; ok=1; }
		exit $ok ;;
	clean)
		for p in "$(get WLIGHT)" "$(get WGEN)"; do [ -n "$p" ] && dc host "wsscrap $p" >/dev/null; done; sleep 3
		echo "clean-up: the host scrapped its light and generator (wsscrap); the wire went with them"; exit 0 ;;
	*) echo "wireshape make|copy|clean"; exit 2 ;;
	esac ;;
framegive)
	case "$2" in
	mark) p=$(dc vm pos); put FRAMESPOT "$(field "$p" x) $(field "$p" y)"; echo "the VM's player in the suit at $(get FRAMESPOT)"; exit 0 ;;
	check)
		F=$(sed -n 's/^HOSTFRAME=//p' "$CHECKS/frameloan.state" 2>/dev/null | tail -1); spot=$(get FRAMESPOT)
		[ -n "$F" ] && [ -n "$spot" ] || { echo "no frame or spot kept (frameloan.sh newframe, framegive mark)"; exit 2; }
		r=$(dc host "refinfo $F"); d=$(dist_xy "$spot" "$(field "$r" x) $(field "$r" y)")
		echo "the host's frame $F at ($(field "$r" x), $(field "$r" y)) cell $(field "$r" cell); the VM got out at ($spot): ${d:-?} u apart"
		[ -n "$d" ] && [ "$d" -le 60 ] && exit 0; exit 1 ;;
	*) echo "framegive mark|check"; exit 2 ;;
	esac ;;
*) exit 2 ;;
esac
