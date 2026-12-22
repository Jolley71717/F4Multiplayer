#!/bin/bash
# takeover-blows.sh: what the game that ran an NPC dealt since its last health share, as the NPC changes hands (PR 908,
# specs/tla/NpcBlow.tla finding 4). plans/908.plan makes the set-up and runs the three actions, in this order:
#   takeover-blows.sh place       the raider put in front of the VM's player, everyone else near held still
#   takeover-blows.sh takeover    the VM's player throws a frag at the host's raider and shoots it as the frag goes off
#   takeover-blows.sh release     the VM's player throws, and the host's game loads away as the frag hurts the raider there
# Exit 0: a try was timed right and the build did as it should. 1: the build lost a blow (REPRO: YES). 2: VOID, no try was timed
# right or the scene was not reached: the rig's. The plan can't tell a 2 from a 1 by the exit code alone, so the VM's player
# is left with exactly one frag after a 0 or a 1, and none after a 2 (the plan's `need` reads that count).
#
# The raider is one of the plugin's own, moved by console, never one made by placeatme: a runtime NPC has a spawn id, and the
# server never hands those over (Server.cpp handleClaims, WorldSync LastWord), so the fix is never reached with one. Each try
# starts from the same raider with its health filled again and the host's game running it.
#
# Real input: the throw (the Alt key, as smoke's grenade step throws in the VM), the shots (dev click) and the host's shot
# that takes the raider back. By console or the dev channel, said here: aimat (the look), the raider's place and health, and
# the host's own blows on the raider (damageav, DRIP points every DRIP_MS). Those blows stand in for the host's companion of the
# PR's recipe: they are the runner's own, no hit of a player's, and only its health shares tell of them.
#
# Timing. Where each number is from:
#   250 ms   HealthShare::THROTTLE: a blow waits at most that long for the next share, so the shot must land within it
#   2 s      TakeoverWord::WINDOW: how long the server passes the old runner's report on
#   5 s      Options::takeoverCooldown: no takeover sooner after the runner's own hit
#   10 s     DROPPED_DEATH_LOG_INTERVAL, LogPace::INTERVAL: the server's line and the last-word line come once in that time
#   the fuse and the shot's delay are measured, not assumed: throw key to blast, and click to hit, from the VM's own log
# Guesses, to be corrected from the first run's log: SHOT_MS's start value, OFFSETS, DRIP, DRIP_MS, DIST, MIN_BLAST, SLACK.
cd "$(dirname "$0")" || exit 2
ACTION=${1:-}
case "$ACTION" in place | takeover | release) ;; *) echo "usage: takeover-blows.sh place|takeover|release"; exit 2 ;; esac
REPRO_OUT=${REPRO_OUT:-${PLAN_OUT:+$PLAN_OUT/takeover-blows-$ACTION}}
[ -n "$REPRO_OUT" ] || unset REPRO_OUT
. ./lib.sh
RAIDER=${RAIDER:-0007BCF4}; CELL=${CELL:-CorvegaAssemblyPlant01}; AWAY=${AWAY:-SanctuaryExt}
FRAG=000EEBED; FRAG_BLAST=000E574F; FRAG_PROJ=000E574E   # smoke's grenade step uses the same three
TRIES=${TRIES:-20}; WANT=${WANT:-3}                      # takeover: tries at most, and well-timed tries wanted
RELEASE_TRIES=${RELEASE_TRIES:-6}
SHOT_MS=${SHOT_MS:-150}                                  # click to hit at first (a guess), then corrected by each try's miss
OFFSETS=(${OFFSETS:-60 120 0 180 -60})                   # where the first hit is aimed, ms after the blast, one a try
EARLY=${EARLY:-150}; LATE=${LATE:-350}                   # a hit this long before or after the blast is still well timed (250 ms and a trip)
DRIP=${DRIP:-10}; DRIP_MS=${DRIP_MS:-100}                # the host's own blows: 10 of about 1000 health is over HealthShare::STEP (0.5 %)
DIST=${DIST:-300}                                        # the raider this far from the VM's player (the frag reaches 500)
MIN_BLAST=${MIN_BLAST:-60}                               # a frag that takes less went off too far away to test anything
SLACK=${SLACK:-20}                                       # thousandths of the maximum: the log's whole percents and a share's step
STATE=${PLAN_OUT:-$REPRO_OUT}/takeover-blows.state
run_cap 2700
need_session
HOST_ID=$(field "$(dc host 'net status')" id); VM_ID=$(field "$(dc vm 'net status')" id)
{ is_int "$HOST_ID" && is_int "$VM_ID"; } || verdict VOID "the players' ids could not be read (host '$HOST_ID', vm '$VM_ID')"

# ---- ends ----
mark() { dc vm "console player.removeitem $FRAG 1000" >/dev/null; sleep 1; [ "$1" = 1 ] && { dc vm "console player.additem $FRAG 1" >/dev/null; sleep 1; }; return 0; }
void() { mark 0; verdict VOID "$1"; }
good() { mark 1; verdict NO "$1"; }
bad() { mark 1; _repro_finish; say "REPRO: YES - $1"; say "logs and notes: $REPRO_OUT"; exit 1; }

# ---- one connection held open, so a command goes out with no process start before it ----
now_ms() { local e=$EPOCHREALTIME; NOW=$((${e%[.,]*} * 1000 + 10#${e: -6:3})); }
ch_open() {  # ch_open <host|vm>: on fd 5 (the game serves one client at a time: no dc to that game until ch_close)
	local tok port r k
	if [ "$1" = host ]; then port=7790; tok=$(tr -d '\r\n ' < "$HOST_F4SE/F4Multiplayer_dev.token"); else port=7792; tok=$(tr -d '\r\n ' < "$STAGE/vm-dev.token"); fi
	for k in 1 2 3; do
		if exec 5<>"/dev/tcp/127.0.0.1/$port"; then
			echo "auth $tok" >&5; read -t 5 -r r <&5; [ "$r" = ok ] && return 0; exec 5>&-
		fi 2>/dev/null
		sleep 0.4
	done
	return 1
}
ch() { CH=""; echo "$*" >&5; read -t 12 -r CH <&5; CH=${CH%$'\r'}; }
ch_close() { exec 5>&-; }
until_ms() {  # until_ms <epoch ms>: waits with no fork (nothing comes on fd 5 between commands)
	local left x; while :; do now_ms; left=$(($1 - NOW)); [ $left -le 0 ] && return 0; [ $left -gt 5000 ] && left=5000
		printf -v x '%d.%03d' $((left / 1000)) $((left % 1000)); read -t "$x" -r x <&5; done
}
# ---- the logs: times as this PC's epoch ms ----
stamp() { local t; [[ $1 =~ ^\[([0-9]+):([0-9]+):([0-9]+)\.([0-9]+)\] ]] || { echo ""; return; }; t=("${BASH_REMATCH[@]}"); echo $(((10#${t[1]} * 3600 + 10#${t[2]} * 60 + 10#${t[3]}) * 1000 + 10#${t[4]})); }
MARKER='DevCommands: console player.getav health'
# at_ms <lines> <regex> <epoch ms of the marker>: when the first line matching came, by the marker's line in the same log
at_ms() {
	local m l; m=$(stamp "$(grep -F "$MARKER" <<<"$1" | head -1)"); l=$(stamp "$(grep -E "$2" <<<"$1" | head -1)")
	[ -n "$m" ] && [ -n "$l" ] && echo $(($3 + l - m))
}
# ---- the raider ----
owner() { field "$(dc "$1" "refinfo $RAIDER")" owner; }
hp() { field "$(dc "$1" "refinfo $RAIDER")" hp; }
mille_of() { awk -v h="$(field "$1" hp)" -v m="$(field "$1" permHp)" 'BEGIN { if (h != "" && m > 0) printf "%d", h / m * 1000 + 0.5 }'; }
mille() { mille_of "$(dc "$1" "refinfo $RAIDER")"; }
less() { awk -v a="$1" -v b="$2" 'BEGIN { printf "%d", a - b }'; }
owned_by() { [ "$(owner host)" = "$1" ] && [ "$(owner vm)" = "$1" ]; }
alive() { [ "$(field "$(dc host "combat $RAIDER")" dead)" = false ] || void "the raider is dead in the host's game"; }
look() { dc "$1" "aimat $RAIDER 300" >/dev/null; sleep 0.6; }
# host_takes: the host's player shoots the raider (real clicks) until its game runs it again
host_takes() {
	local k; owned_by "$HOST_ID" && return 0
	sleep 6   # past the takeover cooldown (5 s) from the VM's last hit
	dc host focus >/dev/null
	for k in 1 2 3 4 5 6 7 8; do look host; dc host "click 80" >/dev/null; sleep 1.2; wait_for 2 owned_by "$HOST_ID" && return 0; done
	return 1
}
# ready_try: the host runs the raider, its health is full, and the once-in-10-s log lines are free again
ready_try() {
	alive
	host_takes || void "the host's player could not take the raider back in 8 shots (owner $(owner host))"
	dc host "console $RAIDER.setrestrained 1" >/dev/null; dc vm "console $RAIDER.setrestrained 1" >/dev/null
	dc host "console $RAIDER.restoreav health 10000" >/dev/null
	sleep 11
	owned_by "$HOST_ID" || void "the raider did not stay the host's before the throw (host says $(owner host), vm $(owner vm))"
	dc vm focus >/dev/null; look vm
}
frags() {
	dc vm "console player.additem $FRAG 40" >/dev/null; dc vm "console player.equipitem $FRAG" >/dev/null
	_held() { dc vm equipped | grep -q "$FRAG@2"; }
	wait_for 8 _held || void "the VM's player does not hold the frag ($(dc vm equipped | cut -c1-120))"
}
throw() { ch_open vm || void "the VM's dev channel did not open"; ch "${MARKER#DevCommands: }"; now_ms; VM_MARK=$NOW; ch "key 0x12 700"; now_ms; THROWN=$NOW; }
BLAST_RE="WeaponFire: our explosion [0-9A-F]+ \($FRAG_BLAST\) .*set off by 00000014"
# measure: one throw with no shot: throw to blast (FUSE_MS), and what the blast takes in the host's game (BLAST)
measure() {
	local k h0 h1 lines at
	say "the frag's record: $(dc vm "proj $FRAG_PROJ" | grep -oE 'timer=[0-9.]+' || echo 'timer not read') (the fuse; what is used is measured)"
	for k in 1 2 3; do
		ready_try; rmark vm m; h0=$(hp host); throw; ch_close; sleep 8
		lines=$(rsince vm m); at=$(at_ms "$lines" "$BLAST_RE" "$VM_MARK"); h1=$(hp host)
		[ -n "$at" ] || { say "measure $k: no blast of our frag in the VM's log"; continue; }
		FUSE_MS=$((at - THROWN)); BLAST=$(less "$h0" "$h1")
		say "measure $k: the frag went off $FUSE_MS ms after the throw key and took $BLAST off the raider in the host's game ($h0 -> $h1)"
		[ "$BLAST" -ge "$MIN_BLAST" ] && [ "$FUSE_MS" -gt 1200 ] && { echo "FUSE_MS=$FUSE_MS BLAST=$BLAST" > "$STATE"; return 0; }
	done
	void "no throw in 3 hurt the raider by $MIN_BLAST or more"
}

# aside: the host's player walks off the line from the VM's player to the raider, to the spot `place` chose
aside() { local s; read -r -a s < "$STATE.side" && rwalk host "${s[0]}" "${s[1]}" 60 0.6; }

# ---- place ----
if [ "$ACTION" = place ]; then
	P=$(grep -oE 'puppet=FF[0-9A-F]+' <<<"$(dc host 'net status')" | head -1 | cut -d= -f2)
	[ -n "$P" ] || verdict VOID "the host's game has no stand-in for the VM's player"
	others=$(dc host "actors 5000" | grep -oE "[0-9A-F]{8} '[^']*' dead=false" | cut -c1-8 | grep -vE "^(FF|00000014|$RAIDER)")
	for r in $others; do for g in host vm; do dc $g "console $r.setrestrained 1" >/dev/null; dc $g "console $r.stopcombat" >/dev/null; done; done
	say "set-up: $(wc -w <<<"$others") others within 5000 u held still in both games (setrestrained)"
	v=$(dc vm pos); vx=$(field "$v" x); vy=$(field "$v" y); vz=$(field "$v" z)
	_seen() { dc vm "enemies 1500" | tr ';' '\n' | grep "$RAIDER" | grep -q 'los=true'; }
	for b in 0 45 90 135 180 225 270 315; do
		read -r x y sx sy <<<"$(awk -v x="$vx" -v y="$vy" -v b="$b" -v d="$DIST" 'BEGIN { r = b * 3.14159265 / 180; printf "%d %d %d %d", x + sin(r) * d, y + cos(r) * d, x + cos(r) * 150, y - sin(r) * 150 }')"
		dc host "console $RAIDER.stopcombat" >/dev/null; dc host "console $RAIDER.moveto $P" >/dev/null; sleep 1
		dc host "console $RAIDER.setpos x $x" >/dev/null; dc host "console $RAIDER.setpos y $y" >/dev/null; dc host "console $RAIDER.setpos z $vz" >/dev/null
		sleep 3
		d=$(dist_xy "$(field "$(dc vm "refinfo $RAIDER")" x) $(field "$(dc vm "refinfo $RAIDER")" y)" "$vx $vy")
		if is_int "$d" && [ "$d" -ge $((DIST - 100)) ] && [ "$d" -le $((DIST + 100)) ] && _seen; then
			echo "$sx $sy" > "$STATE.side"
			aside || say "the host's walk aside ended short ($WALKED)"   # out of the VM's line, both see the raider
			say "set-up: the raider stands $d u from the VM's player at bearing $b, in its sight"
			verdict NO "placed"
		fi
	done
	verdict VOID "no spot $DIST u from the VM's player where it sees the raider"
fi

frags
[ -f "$STATE" ] && . "$STATE"
{ is_int "$FUSE_MS" && is_int "$BLAST"; } || measure

# ---- takeover ----
# drip <from> <to>: the host's own blows between two times, each with the time it went out
drip() {
	ch_open host || return; ch "${MARKER#DevCommands: }"; now_ms; echo "mark $NOW" > "$REPRO_OUT/drip"; until_ms "$1"
	local t=$1; while [ "$t" -lt "$2" ]; do ch "console $RAIDER.damageav health $DRIP"; now_ms; echo "blow $NOW" >> "$REPRO_OUT/drip"; t=$((t + DRIP_MS)); [ "$t" -lt "$NOW" ] && t=$NOW; until_ms "$t"; done
	ch_close
}
if [ "$ACTION" = takeover ]; then
	JUDGED=0; LATES=0; F5=0
	for ((i = 1; i <= TRIES && JUDGED < WANT; i++)); do
		off=${OFFSETS[$(((i - 1) % ${#OFFSETS[@]}))]}
		ready_try; rmark vm t; rmark host t; h0=$(hp host); m=$(field "$(dc host "refinfo $RAIDER")" permHp); rm -f "$REPRO_OUT/drip"
		throw
		(exec 5>&-; drip $((THROWN + FUSE_MS - 600)) $((THROWN + FUSE_MS + 500))) &
		dpid=$!
		until_ms $((THROWN + FUSE_MS + off - SHOT_MS))
		for k in 1 2 3 4; do ch "click 60"; now_ms; until_ms $((NOW + 200)); done
		ch_close; wait "$dpid"; sleep 2
		vl=$(rsince vm t); hl=$(rsince host t); echo "$vl" > "$REPRO_OUT/try-$i-vm.log"; echo "$hl" > "$REPRO_OUT/try-$i-host.log"
		blast=$(at_ms "$vl" "$BLAST_RE" "$VM_MARK")
		hit=$(at_ms "$(grep -vE "a throw's|an explosion's" <<<"$vl")" "CopyWatch: hit on our copy $RAIDER" "$VM_MARK")
		[ -n "$blast" ] || { say "try $i: no blast of our frag in the VM's log; again"; continue; }
		FUSE_MS=$((blast - THROWN))
		[ -n "$hit" ] || { say "try $i: no shot hit the raider while it was the host's; again"; continue; }
		gap=$((hit - blast)); err=$((gap - off))
		if [ $err -gt -600 ] && [ $err -lt 600 ]; then SHOT_MS=$((SHOT_MS + err / 2)); [ $SHOT_MS -ge 0 ] || SHOT_MS=0; fi   # the next click goes out by half the miss sooner or later
		 lost=$(grep -E "server: health of $RAIDER from player $HOST_ID not passed on: player $VM_ID runs it" <<<"$hl" | head -1)
		[ -z "$lost" ] || bad "try $i: the first hit $gap ms after the blast, and the server dropped the old runner's report: $lost"
		sent=$(grep -E "server: health of $RAIDER from player $HOST_ID, who ran it until it was taken over, sent to player $VM_ID alone" <<<"$hl" | head -1)
		if [ -z "$sent" ]; then say "try $i: the first hit $gap ms after the blast, owner now $(owner host): the host had nothing unshared, or no takeover; again"; continue; fi
		word=$(grep -E "WorldSync: player $HOST_ID's game, which ran $RAIDER until our hit took it over, has it at [0-9]+%" <<<"$vl" | tail -1)
		[ -n "$word" ] || bad "try $i: the server sent the old runner's report on, and the VM's game took no word of it: $sent"
		pct=$(grep -oE 'has it at [0-9]+%' <<<"$word" | grep -oE '[0-9]+')
		# the word's own time in the host's clock, less the blows the host dealt itself by then: was the blast in it?
		hmark=$(sed -n 's/^mark //p' "$REPRO_OUT/drip"); at=$(at_ms "$hl" "server: health of $RAIDER from player $HOST_ID, who ran it" "$hmark")
		n=$(awk -v t="${at:-0}" '$1 == "blow" && $2 <= t + 100 { n++ } END { print n + 0 }' "$REPRO_OUT/drip")
		inword=$(awk -v h="$h0" -v m="$m" -v p="$pct" -v n="$n" -v d="$DRIP" -v b="$BLAST" 'BEGIN { print (h - m * p / 100 - n * d >= b / 2) ? 1 : 0 }')
		_agree() { FV=$(mille vm); FH=$(mille host); is_int "$FV" && is_int "$FH" && [ $((FV - FH)) -le 10 ] && [ $((FH - FV)) -le 10 ]; }
		wait_for 6 _agree; said="first hit $gap ms after the blast; the old runner's word $pct%, $n own blows by then; now vm $FV host $FH thousandths; $(grep -oE '(nothing beyond|what it dealt).*' <<<"$word")"
		{ is_int "$FV" && is_int "$FH"; } || { say "try $i: a health could not be read; again"; continue; }
		_agree || bad "try $i: the two games do not agree on the raider's health ($said)"
		[ "$FV" -le $((pct * 10 + SLACK)) ] || bad "try $i: the raider stands above the old runner's word: a blow was lost ($said)"
		if [ "$inword" = 0 ]; then
			LATES=$((LATES + 1))
			# no blast in the host's word: the host never dealt it. Is it off the raider at all?
			if awk -v h="$h0" -v m="$m" -v f="$FV" -v n="$n" -v d="$DRIP" -v b="$BLAST" 'BEGIN { exit !(h - m * f / 1000 - n * d < b / 2) }'; then F5=$((F5 + 1)); say "try $i: NOTE finding 5, the blast is missing in both games ($said)"
			else say "try $i: the late case, the blast on the VM's side only: health right ($said); again"; fi
			continue
		fi
		if [ $gap -lt -$EARLY ] || [ $gap -gt $LATE ]; then say "try $i: health right, but not timed on the blast ($said); again"; continue; fi
		JUDGED=$((JUDGED + 1)); say "try $i: GOOD $JUDGED of $WANT ($said)"
	done
	say "the VM's counters (takeovers/late/lowered/not taken): $(dc vm 'net status' | grep -oE 'oldRunnerWords=[0-9/]+'); the host's $(dc host 'net status' | grep -oE 'lastWords=[0-9]+'); tries $((i - 1)), late $LATES, finding 5 $F5"
	[ "$JUDGED" -gt 0 ] && good "$JUDGED well-timed takeover(s), each with the blast off the raider in both games"
	void "no try in $TRIES put the shot on the blast with a share still waiting"
fi

# ---- release ----
for ((i = 1; i <= RELEASE_TRIES; i++)); do
	ready_try; rmark host r; throw; ch_close
	ch_open host || void "the host's dev channel did not open"
	until_ms $((THROWN + FUSE_MS - 1000)); prev=""; blast=0; now_ms; stop=$((THROWN + FUSE_MS + 1500))
	# the host's own blows go on (they keep its share waiting) until the frag's drop shows; then it loads away at once
	while [ "$NOW" -lt $stop ]; do
		ch "refinfo $RAIDER"; last=$CH; h=$(field "$last" hp)
		if [ -n "$prev" ] && [ -n "$h" ] && [ "$(less "$prev" "$h")" -ge $((BLAST / 2)) ]; then ch "console coc $AWAY"; blast=1; break; fi
		prev=$h; ch "console $RAIDER.damageav health $DRIP"; now_ms; until_ms $((NOW + 50))
	done
	ch_close
	[ $blast = 1 ] || { say "release $i: the frag's drop was not seen in the host's game; again"; continue; }
	fl=$(mille_of "$last"); sleep 6; wait_ingame host 60 || void "the host's game did not come back from its load"
	_vm_runs() { [ "$(owner vm)" = "$VM_ID" ]; }
	wait_for 60 _vm_runs; ran=$?; sleep 2; fv=$(mille vm)
	line=$(rsince host r | grep -E "WorldSync: $RAIDER stands at [0-9]+% here, not yet reported, as our game lets it go" | head -1)
	said="the host's last reading $fl, the VM's now $fv thousandths; ${line:-no last-word line in the host log}"
	if [ $ran != 0 ] || ! is_int "$fv" || ! is_int "$fl"; then say "release $i: the VM's game did not come to run it, or a health was not read ($said); again"
	elif [ "$fv" -gt $((fl + SLACK)) ]; then bad "release $i: the next runner has the raider above its health after the blast ($said)"
	elif [ -n "$line" ]; then good "release $i: the host's last reading went ahead of its release ($said)"
	else say "release $i: health right, but it was shared in time, which proves nothing; again ($said)"; fi
	dc host "console coc $CELL" >/dev/null; sleep 8; wait_ingame host 60 || void "the host's game did not come back to $CELL"; sleep 8; aside
done
void "no release in $RELEASE_TRIES tries caught a blow still unshared"
