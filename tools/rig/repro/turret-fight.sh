#!/bin/bash
# turret-fight.sh <action> [args]: what a settlement's defenders do to an enemy, read in both games. An enemy is run by the game that
# made it (a runtime spawn, for good), so each fight is played once with the host's enemy and once with the friend's. The question
# (CopyHealth::Judge, OurSpawn): a turret built in workshop mode is live in every game and its hits count only on the enemies that game
# runs, so an enemy must die whoever runs it.
#   setup                            both players in god mode with nothing drawn, Codsworth switched off in both games (console)
#   settler <name>                   a settler made by the game's own CreateActor in the host's game, with a gun and ammunition (console)
#   robot <name>                     a robot in the friend's game linked to the workbench (console placeatme, dev wslink)
#   codsworth <name>                 Codsworth switched on again: an NPC every game has, run by the host's game
#   fight <label> <host|vm> <secs> [away] <name>   that game makes a Glowing One (400 health) 600 units off, towards the workbench (a raider without a gun when the label says raider);
#                                    both games are read about every second. away: that player leaves for Diamond City (console coc)
#                                    as soon as the other game has the enemy, and comes back after
#   away <name>                      that NPC switched off in both games (console), out of the next fight
#   gone <name>                      the piece scrapped in the host's game (dev wsscrap)
#   table                            every fight's row
# Neither player fires or strikes. Names are settle-trace.sh's. Set-up by console or the dev channel is said in the output.
cd "$(dirname "$0")" || exit 2
REPRO_OUT=${REPRO_OUT:-${PLAN_OUT:+$PLAN_OUT/turret-fight}}
REPRO_NAME=turret-fight
. ./lib.sh
BENCH=000250FE; CODSWORTH=0001CA7D; GHOUL=${GHOUL:-00020BCC}; RAIDER=${RAIDER:-001AE38D}
NAMES=${PLAN_OUT:-$REPRO_OUT}/settle-trace.names; TABLE=$REPRO_OUT/table.txt
ACTION=$1; shift
touch "$NAMES" "$TABLE"
_put() { grep -v "^$1 " "$NAMES" > "$NAMES.new"; echo "$1 $2 $3" >> "$NAMES.new"; mv -f "$NAMES.new" "$NAMES"; }
_who() { awk -v n="$1" '$1 == n { print $2 }' "$NAMES" | tail -1; }
_ref() { awk -v n="$1" '$1 == n { print $3 }' "$NAMES" | tail -1; }
_done() { _repro_finish; say "turret-fight: $ACTION: $*"; say "REPRO: NO - done"; exit 0; }
# _in <host|vm> <name>: that game's reference for it
_in() {
	local w r; w=$(_who "$2"); r=$(_ref "$2"); [ -n "$r" ] || return 1
	[ "$w" = "$1" ] && { echo "$r"; return; }
	w=$(_ref "$2@$1"); [ -n "$w" ] && { echo "$w"; return; }
	[ "$1" = vm ] && ws_copy_of vm "$r"
}
# _spawned <runner> <local ref> <mark>: OTHER = the other game's copy of a spawn that game shares, by the two logs
_spawned() {
	local o s; o=$(other_game "$1")
	s=$(rsince "$1" "$3" | grep -oE "Spawns: sharing $2 .* as [0-9A-F]{8}" | tail -1 | grep -oE '[0-9A-F]{8}$'); [ -n "$s" ] || return 1
	OTHER=$(rsince "$o" "$3" | grep -E "Spawns: placed .* as our copy of player [0-9]+'s $s" | tail -1 | grep -oE 'placed [^ ]*[0-9A-F]{8}' | grep -oE '[0-9A-F]{8}$'); [ -n "$OTHER" ]
}
# _look <who> <enemy> <defender> <file>: "health dead owner | target state health" as that game has them
_look() {
	local e c f; e=$(dc "$1" "refinfo $2"); c=$(dc "$1" "combat $3"); f=$(dc "$1" "flags $3")
	case "$e" in error*|"") echo "none none none none ${f:+$(field "$f" lifeState)} -" > "$4"; return ;; esac
	echo "$(field "$e" hp) $(field "$e" dead) $(field "$e" owner) $(field "$c" target) $(field "$f" lifeState) $(field "$f" health)" > "$4"
}
pos_ref() { local p; p=$(dc "$1" "refinfo $2"); echo "$(field "$p" x) $(field "$p" y)"; }
need_session
case "$ACTION" in
sleepers)   # sleepers: Codsworth and every settler unconscious in both games (console), read back; both players sent out of sight of the street
	for w in host vm; do
		for r in $CODSWORTH $(dc $w "actors 6000" | tr ';' '\n' | grep -E "'(Settler|Codsworth|Sturges|Preston|Mama|Marcy|Jun)[^']*'" | grep -oE '[0-9A-F]{8}' | sort -u); do
			dc $w "console $r.setunconscious 1" >/dev/null; sleep 1.5; s=$(field "$(dc $w "flags $r")" lifeState); say "$w: $r life state $s (3 is asleep)"; [ "$s" = 3 ] || bad=1
		done
	done
	sleep 5; for w in host vm; do s=$(field "$(dc $w "flags $CODSWORTH")" lifeState); [ "$s" = 3 ] || bad=1; say "$w: still here: $(dc $w "actors 6000" | tr '\n' ' ' | cut -c1-500)"; done
	[ -z "$bad" ] || verdict VOID "somebody is still awake"
	_done "all asleep" ;;
pair)   # pair <name>: that turret against the host's raider (the control, moved to a second spot once), then against the friend's raider there
	name=$1; H=$(_in host "$name"); [ -n "$H" ] || verdict VOID "no piece $name"
	for w in host vm; do dc $w "console coc SanctuaryExt" >/dev/null; done; sleep 10; wait_ingame host 60; wait_ingame vm 60
	T=$(pos_ref host "$H"); for w in host vm; do say "$w stands $(dist_xy "$(pos_of $w)" "$T") units from the turret ($T)"; dc $w "god on" >/dev/null; done
	engaged() { tail -1 "$TABLE" | grep -oE 'on target [0-9]+' | grep -qv ' 0$'; }
	OK=""
	for spot in "$2" "$3"; do
		say "$name: the control at $spot, $(dist_xy "${spot% *}" "$T") units from the turret"
		FREE=1 FOE_SPOT="$spot" bash ./turret-fight.sh fight "$name-hostRaider" host 30 "$name"
		engaged && { OK=1; break; }
	done
	[ -n "$OK" ] || verdict VOID "$name never went for the host's own raider at either spot: no control"
	FREE=1 FOE_SPOT="$spot" bash ./turret-fight.sh fight "$name-friendRaider" vm 45 "$name"
	_done "$name: control and friend's raider read at $spot" ;;
setup)
	for w in host vm; do
		dc $w focus >/dev/null; dc $w "god on" >/dev/null; dc $w "draw off" >/dev/null
		dc $w "console $CODSWORTH.setunconscious 1" >/dev/null
	done
	sleep 2; say "set-up: god mode for both, nothing drawn; Codsworth put to sleep (console): life state $(field "$(dc host "flags $CODSWORTH")" lifeState) and $(field "$(dc vm "flags $CODSWORTH")" lifeState), 3 is asleep"
	for w in host vm; do say "$w: hostile already near: $(dc $w 'enemies 5000' | cut -c1-300)"; done
	_done ready ;;
codsworth)
	for w in host vm; do dc $w "console $CODSWORTH.setunconscious 0" >/dev/null; done; sleep 5
	_put "$1" host $CODSWORTH; _put "$1@vm" vm $CODSWORTH
	for w in host vm; do say "$w: $(dc $w "refinfo $CODSWORTH" | cut -c1-300)"; done
	_done "Codsworth is back, run by player $(field "$(dc host "refinfo $CODSWORTH")" owner)" ;;
settler)
	rmark host settler; rmark vm settler
	dc host "console cqf WorkshopParent \"WorkshopParentScript.CreateActor\" $BENCH" >/dev/null
	_made() { S=$(rsince host settler | grep -oE "Spawns: sharing [0-9A-F]{8} .*our settler of workbench" | tail -1 | grep -oE '[0-9A-F]{8}' | head -1); [ -n "$S" ]; }
	wait_for 60 _made || verdict VOID "no settler shared after CreateActor"
	wait_for 60 _spawned host "$S" settler || verdict VOID "the friend has no copy of the settler $S"
	dc host "console $S.additem 00004822 1" >/dev/null; dc host "console $S.additem 0001F276 500" >/dev/null; sleep 1; dc host "console $S.equipitem 00004822" >/dev/null
	dc host "console $S.moveto player" >/dev/null; sleep 6
	_put "$1" host "$S"; _put "$1@vm" vm "$OTHER"
	say "host: $(dc host "gear $S" | cut -c1-300)"; say "friend: $(dc vm "gear $OTHER" | cut -c1-300)"; say "wsinfo: $(dc host "wsinfo $S" | cut -c1-500)"
	_done "set-up (console): the host's settler $S with a pistol, the friend's copy $OTHER" ;;
robot)
	BOT=${BOT:-01001EED}
	ids() { dc vm "actors 3000" | tr ';' '\n' | grep -E "'Automatron'" | grep -oE '[0-9A-F]{8} ' | tr -d ' ' | sort -u; }
	b=$(ids); rmark host robot; rmark vm robot
	dc vm "console player.placeatme $BOT 1" >/dev/null
	_made() { R=$(comm -13 <(echo "$b") <(ids) | head -1); [ -n "$R" ]; }
	wait_for 15 _made || verdict VOID "no robot in the friend's game after placeatme $BOT"
	say "set-up: the friend's $R (console placeatme $BOT) linked to the workbench: $(dc vm "wslink $R $BENCH")"
	_there() { O=$(rsince host robot | grep -oE "WorkshopSync: .*our copy.*" | grep -oE '[0-9A-F]{8}' | head -1); OTHER=$(ws_copy_of host "$R"); [ -n "$OTHER" ] || _spawned vm "$R" robot; }
	wait_for 40 _there || { say "host's log: $(rsince host robot | grep -E "WorkshopSync|Spawns" | tail -4 | cut -c1-260)"; verdict VOID "the host has no copy of the friend's robot $R"; }
	_put "$1" vm "$R"; _put "$1@host" host "$OTHER"
	_done "the friend's robot $R, the host's copy $OTHER; sharewhy $(dc vm "sharewhy $R" | cut -c1-300)" ;;
away)
	for w in host vm; do r=$(_in $w "$1"); [ -n "$r" ] && dc $w "console $r.disable" >/dev/null; done; sleep 3; _done "$1 switched off (console)" ;;
gone)
	r=$(_in host "$1"); [ -n "$r" ] || verdict VOID "no piece $1"
	say "$1 ($r): $(dc host "wsscrap $r engine" | cut -c1-160)"; sleep 3; _done "$1 scrapped" ;;
table) cat "$TABLE"; _done "$(wc -l < "$TABLE") rows" ;;
fight)
	label=$1 run=$2 secs=$3; shift 3; away=""; [ "$1" = away ] && { away=1; shift; }; name=$1
	oth=$(other_game "$run"); DH=$(_in host "$name"); DV=$(_in vm "$name")
	{ [ -n "$DH" ] && [ -n "$DV" ]; } || verdict VOID "$name is not in both games (host '$DH', friend '$DV')"
	for w in host vm; do d=$DH; [ $w = vm ] && d=$DV; say "$label: $w's $name $d: $(dc $w "refinfo $d" | grep -oE '3d=[a-z]+|disabled=[a-z]+|hp=[-0-9.]+|owner=[0-9]+' | tr '\n' ' ') $(dc $w "wsinfo $d" | grep -oE 'copy=[a-z]+|theirPower=[a-z]+|powered=[a-z/]+' | tr '\n' ' ') $(dc $w "flags $d" | grep -oE 'lifeState=[0-9]+')"; done
	# Codsworth, switched off at the set-up, was back and killed the friend's enemy for the turret once: off again before each fight not his
	if [ "$DH" != "$CODSWORTH" ]; then
		for w in host vm; do [ "$(field "$(dc $w "flags $CODSWORTH")" lifeState)" = 3 ] || { say "$label: $w's Codsworth was awake: put to sleep again"; dc $w "console $CODSWORTH.setunconscious 1" >/dev/null; }; done
	fi
	dc "$run" "turnto $BENCH 300" >/dev/null; sleep 1
	rmark host fight; rmark vm fight; for w in host vm; do dc $w "launchlog 200" >/dev/null; done
	foe=$GHOUL; case "$label" in *aider*) foe=$RAIDER ;; esac
	E=$(dc "$run" "spawnenemies $foe 1 600" | grep -oE 'ids=[0-9A-F]{8}' | cut -d= -f2); [ -n "$E" ] || verdict VOID "$run made no enemy"
	T0=$(date +%s%3N); OTHER=""
	wait_for 25 _spawned "$run" "$E" fight || say "$label: $oth never got a copy of $E: $(dc "$run" "sharewhy $E" | cut -c1-300)"
	EH=$E; EV=$OTHER; [ "$run" = vm ] && { EH=$OTHER; EV=$E; }
	# where it lands is the engine's choice, once a roof no turret sees: put on the street before the piece, and held there in both games,
	# as it smashed the turret (80 health) in 6 s when free
	read -r fx fy fz <<<"${FOE_SPOT:--79379 89690 7845}"
	for a in "x $fx" "y $fy" "z $fz"; do dc "$run" "console $E.setpos $a" >/dev/null; done
	if [ -z "$FREE" ]; then
	[ "$foe" = "$GHOUL" ] || dc "$run" "console $E.removeallitems" >/dev/null   # no gun: it would shoot the turret from there
	dc "$run" "console $E.setrestrained 1" >/dev/null; [ -z "$OTHER" ] || dc "$oth" "console $OTHER.setrestrained 1" >/dev/null
	fi
	say "$label: the enemy is $E in $run's game (set-up, dev spawnenemies $foe), ${OTHER:-none} in $oth's"
	[ -n "$away" ] && { say "$label: $run leaves for Diamond City (console coc, for the walk away)"; dc "$run" "console coc DiamondCityExt" >/dev/null; }
	DEADH=-; DEADV=-; H15=-; V15=-; HF=-; VF=-; TH=0; TV=0; N=0; NEXT=0
	while :; do
		t=$(( ($(date +%s%3N) - T0) / 1000 )); [ $t -ge "$secs" ] && break
		_look host "${EH:-0}" "$DH" "$REPRO_OUT/h" & P1=$!; _look vm "${EV:-0}" "$DV" "$REPRO_OUT/v" & wait "$P1" "$!" 2>/dev/null   # (a bare wait, or a job number, waits for the watcher of lib.sh for good)
		read -r h hd ho ht hl hh < "$REPRO_OUT/h"; read -r v vd vo vt vl vh < "$REPRO_OUT/v"; N=$((N + 1))
		echo "$t $h $hd $ho $ht $hl $hh | $v $vd $vo $vt $vl $vh" >> "$REPRO_OUT/samples-$label.txt"
		if [ $t -ge $NEXT ]; then
			NEXT=$((t + 5))
			for w in host vm; do d=$DH e=$EH; [ $w = vm ] && d=$DV e=$EV; say "$label: ${t}s $w: $(dc $w "combat ${e:-0} $d" | cut -c1-560)"; done
			say "$label: ${t}s health: raider or ghoul $h in the host's game, $v in the friend's; the turret $hh and $vh; the enemy at $(pos_ref host "${EH:-0}") and $(pos_ref vm "${EV:-0}")"
		fi
		[ "$HF" = - ] && HF=$h; [ "$VF" = - ] && VF=$v
		[ "$ht" = "$EH" ] && TH=$((TH + 1)); [ "$vt" = "$EV" ] && TV=$((TV + 1))
		[ $t -le 16 ] && { H15=$h; V15=$v; }
		[ "$hd" = true ] && [ "$DEADH" = - ] && DEADH=${t}s; [ "$vd" = true ] && [ "$DEADV" = - ] && DEADV=${t}s
		[ "$DEADH" != - ] && [ "$DEADV" != - ] && break
		sleep 0.4
	done
	for w in host vm; do rsince $w fight > "$REPRO_OUT/$label-$w.log"; dc $w "launchlog 0" >/dev/null; done
	_shots() { grep -E "launchlog #[0-9]+: .*$2" "$REPRO_OUT/$label-$1.log" | grep -oE 'launchlog #[0-9]+' | sort -u | wc -l; }
	SH=$(_shots host "$DH"); SV=$(_shots vm "$DV")
	row="$label | defender $name | enemy run by $run (owner host says $ho, friend says $vo)${away:+, who left} | host: health $HF -> $H15 at 15 s -> $h at the end, dead $DEADH, defender's shots $SH, on target $TH of $N reads, its state $hl health $hh | friend: health $VF -> $V15 at 15 s -> $v at the end, dead $DEADV, defender's shots $SV, on target $TV of $N reads, its state $vl health $vh"
	echo "$row" >> "$TABLE"; say "$row"
	grep -hE "CopyWatch: (hit on our copy|our copy).*(${EH:-x}|${EV:-x})" "$REPRO_OUT/$label-host.log" "$REPRO_OUT/$label-vm.log" | head -6 | cut -c1-330 | while read -r l; do say "  $l"; done
	if [ -n "$away" ]; then dc "$run" "console coc SanctuaryExt" >/dev/null; sleep 12; wait_ingame "$run" 60; sleep 5; dc "$run" "god on" >/dev/null; for w in host vm; do e=$EH; [ $w = vm ] && e=$EV; say "$label: $run is back; $w has $e: $(dc $w "refinfo ${e:-0}" | grep -oE ' hp=[-0-9.]+| dead=[a-z]+|error.*' | tr '\n' ' ')"; done; fi
	dc "$run" "console $E.disable" >/dev/null; dc "$run" "console $E.markfordelete" >/dev/null; sleep 4
	_done "$label read" ;;
*) verdict VOID "no such action '$ACTION'" ;;
esac
