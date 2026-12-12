#!/bin/bash
# stash-host-container.sh [--base <hex>] [--strict] [host|own ...]: a friend's things kept in a container the HOST built at the host's settlement land in the
# friend's pockets when the friend walks back near the settlement (Nexus report on 0.29.10, after the 0.29.4 fix for sleeping:
# "Getting close to a settlement as a non-host adds all my stashed items into my inventory"; containers the friend built don't).
#   1. Both games at Sanctuary, joined. Sanctuary is the host's (console WorkshopScript.SetOwnedByPlayer, as the rig's checks do).
#      Both players stand by the coc spot (console setpos, said). The host opens its workshop with its real E and leaves it.
#   2. host: the host places a container (wsreport place + wsfinish: console placement, said); the friend's game gets its copy.
#      own (the control): the friend places one (the same, from the friend's game); the host's game gets its copy.
#   3. The friend walks to it (real movement), is given four kinds of item (console additem, set-up) and puts them in (dev storage
#      put: the container menu's own transfer, reported as any put). Counts are read in both games (dev count).
#   4. The friend goes away until the settlement's cells detach: a real walk east (the pad), and, if the walk can't get 3 cells
#      away (the river), console setpos the rest of the way (said). Detached = the friend's cell 3+ cells from the container's.
#   5. The friend walks back (real movement) to the container, waits 20 s, and the counts are read again.
#   (AWAY_LOAD=1, the default: before coming back the friend saves where they are and loads that save in the session: the
#   copy the save kept meets the host's report again as its cell attaches. Without a load nothing moved on 0.29.10.)
# REPRO: YES when any of the friend's stored items reached the friend's pockets, left the container or was doubled in either game; NO when
# every count is as it was. Each phase leaves the host's and the friend's plugin logs from the put through the check.
cd "$(dirname "${BASH_SOURCE[0]}")" || exit 2
. ./lib.sh
run_cap 2400
STRICT=0; while :; do case $1 in --base) BASE=$2; shift 2 ;; --strict) STRICT=1; shift ;; *) break ;; esac; done   # --strict: exit 1 on REPRO: YES (a plan's expect exit)
BENCH=000250FE; BASE=${BASE:-00175500}; PLAYER=00000014   # the Footlocker: its base comes stocked (15 10mm rounds)
ITEMS=${ITEMS:-"00023736:5 00023742:4 00004822:2"}   # stimpak, RadAway, pipe pistol
HX=-80500; HY=89300; HZ=7784
AWAY_X=${AWAY_X:--67544}; AWAY_Y=${AWAY_Y:-89022}; AWAY_Z=${AWAY_Z:-7300}
BACK_X=${BACK_X:--69836}; BACK_Y=${BACK_Y:-89538}   # on the way back: where the walk out reaches in 40 s
PHASES=${*:-host}   # own: in shared workshop mode the friend's build is the host's piece too (asked of the host), so it is no control there
need_session
for w in host vm; do
	loc=$(dc $w status | grep -oE "location=[0-9A-F]+ '[^']*'")
	case "$loc" in *"Sanctuary"*) ;; *) say "set-up: $w is not at Sanctuary ($loc): console coc SanctuaryExt"; dc $w focus >/dev/null; dc $w "console coc SanctuaryExt" >/dev/null; sleep 5; wait_ingame $w 60;; esac
done
owned() { field "$(dc "$1" "scriptvars $BENCH WorkshopScript OwnedByPlayer")" OwnedByPlayer; }
[ "$(owned host)" = true ] || { say "set-up: the host's Sanctuary made the host's (console SetOwnedByPlayer)"; dc host "console $BENCH.cf \"WorkshopScript.SetOwnedByPlayer\" 1" >/dev/null; sleep 3; }
[ "$(owned host)" = true ] || verdict VOID "Sanctuary is not the host's after SetOwnedByPlayer"
say "set-up: both players to the coc spot (console setpos)"
place host $HX $HY $HZ 45; place vm $((HX + 150)) $((HY + 100)) $HZ 45; sleep 4
if ! _ws_in host; then ws_enter_real host $BENCH || verdict VOID "the host's real E opened no workshop mode ($ENTER_SAID)"; fi
ws_leave host

cellxy() { local ri; if [ -n "$2" ]; then ri=$(dc "$1" "refinfo $2"); else ri=$(dc "$1" pos); fi; awk -v x="$(field "$ri" x)" -v y="$(field "$ri" y)" 'BEGIN{ if (x=="" || y=="") exit; printf "%d %d", int((x<0?x-4095:x)/4096), int((y<0?y-4095:y)/4096) }'; }
cells_apart() { local a b; read -r -a a <<<"$(cellxy vm)"; read -r -a b <<<"$(cellxy vm "$1")"; [ -z "${a[0]}" ] || [ -z "${b[0]}" ] && { echo -1; return; }
	awk -v a="${a[0]}" -v b="${a[1]}" -v c="${b[0]}" -v d="${b[1]}" 'BEGIN{ p=a-c; q=b-d; p=p<0?-p:p; q=q<0?-q:q; print (p>q?p:q) }'; }
counts() {  # counts <host container> <vm container>: one line per item, the friend's pockets / the friend's container / the host's
	local it id; for it in $ITEMS; do id=${it%%:*}
		printf '%s pockets=%s vmbox=%s hostbox=%s\n' "$id" "$(dc vm "count $PLAYER $id" | grep -oE '[0-9]+$')" "$(dc vm "count $2 $id" | grep -oE '[0-9]+$')" "$(dc host "count $1 $id" | grep -oE '[0-9]+$')"
	done; }
grab_logs() {  # the plugin log lines of both games since the put, and the ones the AMD lead asked for
	local w; for w in host vm; do rsince $w "$1" > "$REPRO_OUT/$1-$w.log"
		grep -E 'WorkshopSync|SavedCopies|Stash|Copy|Container|leftover|adopt|rescue|\[E\]' "$REPRO_OUT/$1-$w.log" > "$REPRO_OUT/$1-$w-picked.log"
		say "  $w: $(wc -l < "$REPRO_OUT/$1-$w.log") log lines since the put, $(wc -l < "$REPRO_OUT/$1-$w-picked.log") picked ($1-$w-picked.log)"
	done; }
place_by() {  # place_by <host|vm>: that game builds a container; prints its own reference
	local out ref; out=$(dc "$1" "wsreport place $BASE $BENCH"); ref=$(grep -o "[0-9A-F]\{8\}" <<<"$out" | head -1); [ -n "$ref" ] || return 1
	sleep 2; dc "$1" "wsfinish $ref $BENCH" >/dev/null; sleep 3; echo "$ref"; }
copy_in() { ws_copy_of "$1" "$2"; }

YES=0
for ph in $PHASES; do
	say "=== phase $ph: the container is built by $([ "$ph" = host ] && echo the host || echo the friend)"
	place vm $((HX + 150)) $((HY + 100)) $HZ 45; sleep 3
	if [ "$ph" = host ]; then
		H=$(place_by host) || verdict VOID "the host's container was not placed"
		wait_for 20 eval '[ -n "$(copy_in vm "$H")" ]' || verdict VOID "the friend's game made no copy of the host's container $H"
		V=$(copy_in vm "$H")
	else
		V=$(place_by vm) || verdict VOID "the friend's container was not placed"
		wait_for 20 eval '[ -n "$(copy_in host "$V")" ]' || verdict VOID "the host's game made no copy of the friend's container $V"
		H=$(copy_in host "$V")
	fi
	say "  set-up: host's reference $H, friend's $V ($(dc vm "wsinfo $V" | grep -oE 'copy=[a-z]+|bench=[a-z]+|cell=[0-9A-F]+' | tr '\n' ' '))"
	ri=$(dc vm "refinfo $V"); rwalk vm "$(field "$ri" x)" "$(field "$ri" y)" 120 || true; say "  the friend walks to it: $WALKED"
	for it in $ITEMS; do dc vm "console player.additem ${it%%:*} ${it##*:}" >/dev/null; done; sleep 2
	rmark host "$ph"; rmark vm "$ph"
	for it in $ITEMS; do say "  put ${it%%:*}: $(dc vm "storage put $V ${it%%:*} ${it##*:}")"; sleep 1; done
	sleep 10; before=$(counts "$H" "$V"); say "  before:"; while read -r l; do say "    $l"; done <<<"$before"

	# away: east, walked; the rest by setpos only when the walk can't get 3 cells away
	rwalk vm "$AWAY_X" "$AWAY_Y" 300 || true; say "  away (walk): $WALKED; $(cells_apart "$V") cells from the container"
	how=walk
	if [ "$(cells_apart "$V")" -lt 3 ]; then
		say "  away: the walk did not get 3 cells away: console setpos to ($AWAY_X, $AWAY_Y) the rest of the way"
		dc vm "console player.setpos x $AWAY_X" >/dev/null; dc vm "console player.setpos y $AWAY_Y" >/dev/null; dc vm "console player.setpos z $AWAY_Z" >/dev/null; sleep 12; wait_ingame vm 60; how=setpos
	fi
	say "  away ($how): $(cells_apart "$V") cells from the container; copy state: $(dc vm "wspower copies" | grep -oE "[0-9A-F]{8}( \(not loaded\))?=[0-9]+:$H" | head -1)"
	if [ "${AWAY_LOAD:-1}" = 1 ]; then  # the friend saves there and loads that save in the session (console save/load: the VM's save, kept)
		sv=stash0m6rz$(date +%H%M%S); dc vm "console save $sv" >/dev/null; sleep 8; dc vm "console load $sv" >/dev/null; sleep 20; wait_ingame vm 90
		how="$how + save $sv loaded"; say "  away: the friend saved ($sv) and loaded it; $(dc vm 'net status' | grep -oE 'status=[a-z]+' | head -1)"
	fi
	sleep 20
	mid=$(dc vm "count $PLAYER ${ITEMS%%:*}" | grep -oE '[0-9]+$'); say "  away, before coming back: pockets hold $mid of ${ITEMS%%:*}"

	# back: walked, no loading screen; first to where the walk out got (east of the river the straight line west drifts south
	# onto the bank), then to the container. cells_apart is -1 while the copy is not loaded: not back yet
	rwalk vm "$BACK_X" "$BACK_Y" 300 || true; say "  back (walk to $BACK_X, $BACK_Y): $WALKED"
	for try in 1 2 3; do ri=$(dc vm "refinfo $V"); bx=$(field "$ri" x); by=$(field "$ri" y)
		[ -n "$bx" ] || { bx=$HX; by=$HY; }
		rwalk vm "$bx" "$by" 300 || true; say "  back (walk $try): $WALKED"; ca=$(cells_apart "$V"); [ "$ca" -ge 0 ] && [ "$ca" -le 1 ] && break; done
	sleep 20
	after=$(counts "$H" "$V"); say "  after:"; while read -r l; do say "    $l"; done <<<"$after"
	say "  the friend's container now: $(dc vm "contents $V" | cut -c1-160); the host's: $(dc host "contents $H" | cut -c1-160)"
	if [ "$ph" = host ]; then N=$(copy_in vm "$H"); [ -n "$N" ] && [ "$N" != "$V" ] && { say "  the friend's copy was made again: $N ($(dc vm "contents $N" | cut -c1-160)); after 30 s more:"; sleep 30; say "    $N: $(dc vm "contents $N" | cut -c1-160)"; }; fi
	say "  friend's workshop counters: $(dc vm 'net status' | grep -oE 'workshop: [^|]*' | cut -c1-260)"
	grab_logs "$ph"
	moved=$(paste <(echo "$before") <(echo "$after") | awk '{ for (i=1;i<=NF;i++) { split($i,kv,"="); v[i]=kv[2] } if (v[6]+0 > v[2]+0 || v[7]+0 < v[3]+0 || v[8]+0 < v[4]+0) print $1 }' | tr '\n' ' ')
	duped=$(paste <(echo "$before") <(echo "$after") | awk '{ for (i=1;i<=NF;i++) { split($i,kv,"="); v[i]=kv[2] } if (v[7]+0 > v[3]+0 || v[8]+0 > v[4]+0) print $1 }' | tr '\n' ' ')
	[ -n "$duped" ] && { say "  RESULT $ph ($how): DUPLICATED for $duped"; [ "$ph" = host ] && YES=1; }
	if [ -n "$moved" ]; then say "  RESULT $ph ($how): STASH MOVED for $moved"; [ "$ph" = host ] && YES=1; else say "  RESULT $ph ($how): STASH STAYED"; fi
	# tidy: what came to the pockets back out, the container scrapped by whoever built it
	for it in $ITEMS; do c=$(dc vm "count $PLAYER ${it%%:*}" | grep -oE '[0-9]+$'); [ "${c:-0}" -gt 0 ] && dc vm "console player.removeitem ${it%%:*} $c" >/dev/null; done
	if [ "$ph" = host ]; then dc host "wsscrap $H" >/dev/null; else dc vm "wsscrap $V" >/dev/null; fi; sleep 6
	for it in $ITEMS; do c=$(dc vm "count $PLAYER ${it%%:*}" | grep -oE '[0-9]+$'); [ "${c:-0}" -gt 0 ] && dc vm "console player.removeitem ${it%%:*} $c" >/dev/null; done   # what the scrap's rescue brought
done
[ $YES = 1 ] && [ $STRICT = 1 ] && { _repro_finish; say "REPRO: YES - the friend's things moved, left the container or were doubled"; exit 1; }
[ $YES = 1 ] && verdict YES "the friend's things in the host's container came to the friend's pockets or left the container"
verdict NO "every count stayed as it was"
