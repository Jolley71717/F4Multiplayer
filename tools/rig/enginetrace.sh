#!/bin/bash
# enginetrace.sh: the engine trace (docs/ENGINE-TRACE.md) round each step of a rig run. Sourced by runplan.sh after assert.sh; a
# runner of its own steps can do the same: trace_open before a step, trace_close <step> after it.
#   trace_open puts the probes in (the first time, and again when a game was started again), and clears every count.
#   trace_close stops the recording, asks the step's `expect trace` questions, and keeps each game's counts
#   (step-<step>-calls-<who>.txt) and rows (step-<step>-trace-<who>.csv) in the run folder, and its frame times (frames.tsv).
# A probe that didn't go in (another plugin holds its place, or the tested build doesn't know it) is a WARN that names it.
#   bash tools/rig/enginetrace.sh selftest

# What every plan records: engine calls that come a few times a minute or on something a plan tests (3D built and dropped,
# actors disabled and killed, quest stages, console lines), none that runs every frame (AIProcess_Update3dModel does, for every actor near: 100 000 rows in 90 s).
TRACE_LIGHT="Actor_Reset3D Actor_Reset3DRun Actor_Disable REFR_DisableRun Actor_Drop3D Actor_KillImpl TESQuest_SetStage TESQuest_SetCompleted Script_CompileAndRun"
TRACE_FILE=F4Multiplayer_enginetrace.csv
# the probes there are, read from their table in this checkout
TRACE_NAMES=" $(perl -0777 -ne 'while (/\b(?:Entry|Wrap|Call|Slot|Mark)\("(\w+)"/g) { print "$1 " }' "$(dirname "${BASH_SOURCE[0]}")/../../src/trace/Probes.h" 2>/dev/null)"
trace_known() { [[ $TRACE_NAMES == *" $1 "* ]]; }

TRACE_ON=0; TRACE_LIST=""; TRACE_ROWS=""; TRACE_WANT=(); declare -A TRACE_SAID
# trace_setup <probes counted> <probes that also give rows>: beside the light set. Turns the trace on for the run
trace_setup() {
	TRACE_LIST=$(tr -s ' ' '\n' <<<"$TRACE_LIGHT $1 $2" | awk 'NF && !s[$0]++' | paste -sd, -)
	TRACE_ROWS=$(tr -s ' ' '\n' <<<"$2" | awk 'NF && !s[$0]++' | paste -sd, -)
	TRACE_ON=1; mkdir -p "$A_OUT/trace"
}
# _trace_arm <who>: probes in, rows, counts cleared; $A_OUT/trace/<who>.gone: the probes not in, each with why
_trace_arm() {
	local w=$1 l=$TRACE_LIST rows=$TRACE_ROWS r x gone=""
	while r=$(dc "$w" "enginetrace on $l"); [[ $r =~ error:\ no\ probe\ ([A-Za-z0-9_]+) ]]; do
		x=${BASH_REMATCH[1]}; gone+="$x (this build has no such probe)"$'\n'
		l=$(tr ',' '\n' <<<"$l" | grep -vxF "$x" | paste -sd, -); rows=$(tr ',' '\n' <<<"$rows" | grep -vxF "$x" | paste -sd, -)
		[ -n "$l" ] || break
	done
	[[ $r =~ refused=0\ .*refused=0\  ]] || gone+=$(dc "$w" "enginetrace list" | tr ';' '\n' | awk -v l=",$l," '$4 == "refused" && index(l, "," $1 ",") { print $1 " (its place holds other code: another plugin'"'"'s hook?)" }')
	[ -z "$rows" ] || dc "$w" "enginetrace ring $rows" > /dev/null
	x=$(dc "$w" "enginetrace clear"); dc "$w" frames > /dev/null
	printf '%s' "$gone" > "$A_OUT/trace/$w.gone"; [[ $x == *enginetrace=on* ]] && echo on > "$A_OUT/trace/$w.state" || echo "off: ${r:-no answer}" > "$A_OUT/trace/$w.state"
}
trace_open() {
	local w x p=""; TRACE_WANT=()
	if [ "$TRACE_ON" != 1 ]; then for w in host vm; do dc "$w" frames > /dev/null; done; return 0; fi
	for w in host vm; do _trace_arm "$w" & p+=" $!"; done; wait $p   # by id: a bot or a keeper of the run may be this shell's too
	for w in host vm; do
		x="$(cat "$A_OUT/trace/$w.state") $(paste -sd' ' "$A_OUT/trace/$w.gone")"
		[ "$x" != "${TRACE_SAID[$w]}" ] || continue; TRACE_SAID[$w]=$x
		[ "$(cat "$A_OUT/trace/$w.state")" = on ] || { warn "engine trace $w" "not recording: $(cut -c1-160 "$A_OUT/trace/$w.state")"; continue; }
		[ -s "$A_OUT/trace/$w.gone" ] && warn "engine trace $w" "without $(paste -sd, "$A_OUT/trace/$w.gone")" || pass "engine trace $w" "$(tr ',' '\n' <<<"$TRACE_LIST" | wc -l) probes in"
	done
}
# _trace_shut <who> <step>: recording off, the order questions asked, counts and rows kept; $A_OUT/trace/<who>.shut: ok, or why not
_trace_shut() {
	local w=$1 s=$2 r n f="$A_OUT/step-$2-trace-$1.csv" q words
	rm -f "$A_OUT/trace/$w.shut" "$A_OUT/trace/$w".order-* "$f"
	r=$(dc "$w" "enginetrace status")
	[[ $r == *enginetrace=on* ]] || { echo "the trace was not recording at the step's end (${r:-no answer}): the game was started again in it?" > "$A_OUT/trace/$w.shut"; return; }
	dc "$w" "enginetrace off" > /dev/null
	for q in "${!TRACE_WANT[@]}"; do
		IFS=$'\x1e' read -r -a words <<<"${TRACE_WANT[q]}"
		[ "${words[2]}" = order ] && [[ ${words[1]} == "$w" || ${words[1]} == both ]] && dc "$w" "enginetrace order ${words[*]:3}" > "$A_OUT/trace/$w.order-$q"
	done
	r=$(dc "$w" "enginetrace dump")
	if [ "$w" = host ]; then cp "$HOST_F4SE/F4Multiplayer.log" "$A_OUT/trace/host.log"; cp "$HOST_F4SE/$TRACE_FILE" "$f"
	else scp -q -i "$VM_KEY" -o ConnectTimeout=20 "$VM_SSH:$VM_F4SE/F4Multiplayer.log" "$A_OUT/trace/vm.log"; scp -q -i "$VM_KEY" -o ConnectTimeout=20 "$VM_SSH:$VM_F4SE/$TRACE_FILE" "$f"; fi 2>/dev/null
	# the last dump's lines: from its "dump at frame" on
	awk '/EngineTrace: dump at frame /{ t = "" } { t = t $0 "\n" } END { printf "%s", t }' "$A_OUT/trace/$w.log" 2>/dev/null | tr -d '\r' | grep -oE 'EngineTrace: .*' > "$A_OUT/step-$s-calls-$w.txt"
	rm -f "$A_OUT/trace/$w.log"
	n=$(grep -oE '[0-9]+ ring.*rows' <<<"$r" | grep -oE '^[0-9]+')
	if ! grep -q 'EngineTrace: .* calls=' "$A_OUT/step-$s-calls-$w.txt"; then echo "its counts could not be read (dump: ${r:-no answer})"
	elif [ -z "$n" ] || [ "$(($(wc -l < "$f" 2>/dev/null || echo 0) - 1))" != "$n" ]; then echo "ok, but its rows were not kept whole (${n:-?} in the game, $(($(wc -l < "$f" 2>/dev/null || echo 1) - 1)) here)"
	else echo ok; fi > "$A_OUT/trace/$w.shut"
}
trace_close() {  # trace_close <step>: before the step's own log check
	local s=$1 w q words x p=""
	for w in host vm; do printf '%s\t%s\t%s\n' "$s" "$w" "$(dc "$w" frames)" >> "$A_OUT/frames.tsv"; done
	if [ "$TRACE_ON" != 1 ]; then
		for q in "${TRACE_WANT[@]}"; do IFS=$'\x1e' read -r -a words <<<"$q"; warn "${words[0]}" "not checked: this run is without the engine trace"; done
		TRACE_WANT=(); return 0
	fi
	for w in host vm; do _trace_shut "$w" "$s" & p+=" $!"; done; wait $p
	for w in host vm; do x=$(cat "$A_OUT/trace/$w.shut" 2>/dev/null); [ "$x" = ok ] || warn "engine trace $w" "${x:-it was not read}"; done
	for q in "${!TRACE_WANT[@]}"; do
		IFS=$'\x1e' read -r -a words <<<"${TRACE_WANT[q]}"
		for w in $([ "${words[1]}" = both ] && echo host vm || echo "${words[1]}"); do _trace_judge "$w" "$s" "$q" "${words[0]}" "${words[@]:2}"; done
	done
	TRACE_WANT=()
}
# _trace_judge <who> <step> <n> <label> <probe> <op> <count> | ... order <a> <b> [same]
_trace_judge() {
	local w=$1 s=$2 q=$3 lab="$1: $4" f="$A_OUT/step-$2-calls-$1.txt" p l n r; shift 4
	[[ $(cat "$A_OUT/trace/$w.shut" 2>/dev/null) == ok* ]] || { setup_fault "$lab" "the trace gave nothing for this step"; return; }
	for p in $([ "$1" = order ] && echo "$2 $3" || echo "$1"); do   # a probe that isn't in proves nothing either way
		grep -qE "^EngineTrace: $p on calls=" "$f" || { setup_fault "$lab" "$p is not in ($(grep -oE "^EngineTrace: $p [a-z]+" "$f" | awk '{print $3}' | tail -1))"; return; }
	done
	if [ "$1" = order ]; then
		r=$(cat "$A_OUT/trace/$w.order-$q" 2>/dev/null)
		case "$r" in *verdict=pass*) pass "$lab" "$r" ;; *verdict=fail* | *verdict=empty*) fail_mod "$lab" "$r" ;; *) setup_fault "$lab" "${r:-no answer}" ;; esac
		return
	fi
	l=$(grep -E "^EngineTrace: $1 on calls=" "$f" | tail -1); n=$(grep -oE 'calls=[0-9]+' <<<"$l" | cut -d= -f2)
	if awk -v a="$n" -v b="$3" "BEGIN { exit !(a $2 b) }"; then pass "$lab" "${l#EngineTrace: }"; else fail_mod "$lab" "want calls $2 $3: ${l#EngineTrace: }"; fi
}
# trace_words: TOK, an `expect trace ...` line: "" when it reads, else why not
trace_words() {
	local n=${#TOK[@]} p
	[[ ${TOK[2]} =~ ^(host|vm|both)$ ]] || { echo "expect trace wants <host|vm|both> first"; return; }
	if [ "${TOK[3]}" = order ]; then { [ $n = 6 ] || { [ $n = 7 ] && [ "${TOK[6]}" = same ]; }; } || { echo "expect trace <who> order wants two probes, and maybe same"; return; }; set -- "${TOK[4]}" "${TOK[5]}"
	else [ $n = 6 ] && [[ ${TOK[4]} =~ ^(==|!=|<|<=|>|>=)$ ]] && [[ ${TOK[5]} =~ ^[0-9]+$ ]] || { echo "expect trace wants <who> <probe> <op> <n>, or <who> order <a> <b> [same]"; return; }; set -- "${TOK[3]}"; fi
	for p; do trace_known "$p" || { echo "no probe $p (src/trace/Probes.h)"; return; }; done
}

# trace_selftest: with stand-in games, no rig
trace_selftest() {
	local d ok=0 bad=0 A_OUT HOST_F4SE VM_F4SE VM_SSH=none VM_KEY=none; d=$(mktemp -d); A_OUT=$d/out; HOST_F4SE=$d/host; VM_F4SE=$d/vm; mkdir -p "$A_OUT" "$d/host" "$d/vm"
	tt() { if [ "$2" = "$3" ]; then ok=$((ok + 1)); else bad=$((bad + 1)); echo "trace selftest BAD: $1: got '$2', want '$3'"; fi; }
	pass() { echo "PASS $1: $2"; }; warn() { echo "WARN $1: $2"; }; fail_mod() { echo "FAIL $1: $2"; }; setup_fault() { echo "RIG $1: $2"; }
	scp() { local a=("$@"); cp "${a[-2]#none:}" "${a[-1]}"; }
	# a game: $d/<who>/on while it records, `held` a probe another plugin holds, `unknown` one it hasn't, `calls` "<probe> <n>"
	dc() {
		local g=$d/$1 p st n; shift; echo "$*" >> "$g/told"; st=$([ -e "$g/on" ] && echo on || echo off)
		case "$*" in
		"enginetrace on "*) [ ! -s "$g/unknown" ] || [[ ",${*##* }," != *",$(cat "$g/unknown"),"* ]] || { echo "error: no probe $(cat "$g/unknown") (enginetrace list)"; return; }
			[ -e "$g/down" ] && return; touch "$g/on"; n=$([ -s "$g/held" ] && echo 1 || echo 0); echo "patched=9 refused=$n tries=1 enginetrace=on selected=9 in=9 refused=$n of=74 filter=all" ;;
		"enginetrace list") echo "Actor_Reset3D entry +C742F0 on ordered; $(cat "$g/held") entry +1 refused ordered; Pump_C42470 entry +2 refused" ;;
		"enginetrace dump") { echo "[1] [I] EngineTrace: dump at frame 1: x"; for p in $TRACE_NAMES; do n=$(awk -v p="$p" '$1 == p { print $2 }' "$g/calls" 2>/dev/null); echo "[1] [I] EngineTrace: $p $([ "$p" = "$(cat "$g/held" 2>/dev/null)" ] && echo refused || echo on) calls=${n:-0} main=0"; done; } >> "$g/F4Multiplayer.log"
			printf 'seq,frame\n1,1\n2,1\n' > "$g/$TRACE_FILE"; echo "dumped 74 probes, 2 ring rows -> x" ;;
		"enginetrace order "*) cat "$g/order" ;;
		"enginetrace off") rm -f "$g/on"; echo "enginetrace=off" ;;
		"enginetrace "*) echo "enginetrace=$st selected=9" ;;
		frames) echo "mean=16.7" ;;
		esac
	}
	want() { TRACE_WANT+=("$(IFS=$'\x1e'; echo "$*")"); }
	tt "the light set's probes are in the table" "$(for p in $TRACE_LIGHT; do trace_known "$p" || echo -n "$p "; done)" ""
	tt "the table is read" "$([ "$(wc -w <<<"$TRACE_NAMES")" -gt 60 ] && echo yes)" yes
	trace_setup "Pump_C3A010" "Actor_PerformAction"
	tt "a plan's probes beside the light set" "${TRACE_LIST##*Script_CompileAndRun,} $TRACE_ROWS" "Pump_C3A010,Actor_PerformAction Actor_PerformAction"
	printf 'Actor_KillImpl 1\nActor_Drop3D 3\n' > "$d/host/calls"; echo "order a<b verdict=pass" > "$d/host/order"; echo "order a<b verdict=fail" > "$d/vm/order"
	trace_open > "$d/o"; tt "open: both record" "$(grep -c '^PASS' "$d/o") $([ -e "$d/host/on" ] && [ -e "$d/vm/on" ] && echo on)" "2 on"
	tt "open: cleared after the probes went in" "$(grep -nE 'on |clear' "$d/vm/told" | cut -d: -f2 | cut -d' ' -f2 | paste -sd' ')" "on clear"
	trace_open > "$d/o"; tt "the next step says it no more" "$(wc -l < "$d/o")" 0
	want "one kill" both Actor_KillImpl == 1; want "drops" host Actor_Drop3D '>' 2; want "none" vm Actor_Drop3D == 0; want "order" both order Actor_Disable Actor_Drop3D same
	trace_close s1 > "$d/o"
	tt "counts judged, each game's own" "$(grep -E 'kill|drops|none' "$d/o" | cut -d: -f1-2 | paste -sd,)" "PASS host: one kill,FAIL vm: one kill,PASS host: drops,PASS vm: none"
	tt "an order judged by the game's verdict" "$(grep order: "$d/o" | cut -d: -f1 | paste -sd,)" "PASS host,FAIL vm"
	tt "the rows and counts kept" "$(wc -l < "$A_OUT/step-s1-trace-vm.csv") $(grep -c 'Actor_KillImpl on calls=1 ' "$A_OUT/step-s1-calls-host.txt") $(wc -l < "$A_OUT/frames.tsv")" "3 1 2"
	echo Actor_Drop3D > "$d/vm/held"; trace_open > "$d/o"; tt "a probe another plugin holds: a WARN that names it, no other" "$(cat "$d/o")" "WARN engine trace vm: without Actor_Drop3D (its place holds other code: another plugin's hook?)"
	want "none" vm Actor_Drop3D == 0; trace_close s2 > "$d/o"; tt "... and nothing is proven by it" "$(cut -c1-38 "$d/o")" "RIG vm: none: Actor_Drop3D is not in ("
	: > "$d/vm/held"; echo Actor_Reset3D > "$d/vm/unknown"; trace_open > "$d/o"; tt "a probe the build doesn't know: the others go in" "$(cat "$d/o") $([ -e "$d/vm/on" ] && echo on)" "WARN engine trace vm: without Actor_Reset3D (this build has no such probe) on"
	rm "$d/vm/on"; want "none" vm Actor_Drop3D == 0; want "drops" host Actor_Drop3D == 3; trace_close s3 > "$d/o"
	tt "a game started again in the step: its checks are the rig's, the other's stand" "$(cut -d: -f1-2 "$d/o" | paste -sd,)" "WARN engine trace vm: the trace was not recording at the step's end (enginetrace=off selected=9),RIG vm: none,PASS host: drops"
	: > "$d/vm/unknown"; touch "$d/vm/down"; rm -f "$d/vm/on"; trace_open > "$d/o"; tt "a game that gives no answer" "$(cat "$d/o")" "WARN engine trace vm: not recording: off: no answer"
	TRACE_ON=0; : > "$d/host/told"; trace_open > "$d/o"; want "none" host Actor_Drop3D == 0; trace_close s4 >> "$d/o"
	tt "a run without the trace: nothing sent but the frame times, its checks said" "$(sort -u "$d/host/told") $(cat "$d/o")" "frames WARN none: not checked: this run is without the engine trace"
	rm -rf "$d"; echo "trace selftest: $ok ok, $bad bad"; [ $bad = 0 ]
}
[ "${BASH_SOURCE[0]}" != "$0" ] || { [ "$1" = selftest ] && { trace_selftest; exit $?; }; sed -n '2,9p' "$0"; exit 2; }
