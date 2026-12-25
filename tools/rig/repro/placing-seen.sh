#!/bin/bash
# placing-seen.sh: the piece one player holds in workshop mode is seen by the other, before it is built (PR #1247).
#
# CLAIM    The other player's game shows a see-through copy where the builder has the piece; it follows, and goes as the piece is put down or put back.
#          A save and a load while one is shown leave nothing of it behind, and it is shown again after.
# COVERS   PlacingRules (sender, shown), kPlacing both ways, PlacingPreview's hang, fade and take-off, the sweep before a save and a load.
# SCENE    The host's Sanctuary, both on open ground. The friend holds a new floor from the build menu, with real keys and mouse. Then the host takes hold of
#          that floor (the pad's A), with the friend watching.
# HAPPENED The builder's own game says what it holds (`placing`, ours) and the other game made a copy of it and hung it.
# CHECK    `placing` in both games: place, fade, whether it hangs; the log's "fade found"; a picture of the friend's screen (looked at by a person).
# BREAK    0.37.0 has no such command and shows nothing.
# BACK     The floor scrapped, the friend's quick save is the VM's own.
# REPRO: NO all as said (exit 0). YES something else, named (exit 1). VOID the scene was not reached (exit 2).
cd "$(dirname "$0")" || exit 2
. ./lib.sh
REPRO_YES_EXIT=1; run_cap 900; need_session
MODE=${1:-}; B=000250FE; BAD=""; PUT=""
bad() { BAD="$BAD $1;"; say "FAIL $1"; }
pl() { dc "$1" placing; }
ours() { pl "$1" | sed -nE 's/.*; ours base=([0-9A-F]+) at=\(([-0-9]+),([-0-9]+),([-0-9]+)\) canPlace=([a-z]+).*/\1 \2 \3 \4 \5/p'; }
theirs() { pl "$1" | sed -nE 's/.*; player [0-9]+ base=([0-9A-F]+) copy=true hung=true at=\(([-0-9]+),([-0-9]+),([-0-9]+)\) scale=[0-9.]+ fade=([0-9.]+) culled=([a-z]+).*/\1 \2 \3 \4 \5 \6/p'; }
seen() { [ -n "$(theirs "$1")" ]; }
gone() { [ "$(field "$(pl "$1")" shown)" = 0 ]; }
# same <who holds> <who sees>: both say the same object at the same place (16 units), with the fade for it
same() {
	local o t; sleep 1.5; o=$(ours "$1"); t=$(theirs "$2"); SAME="held: ${o:-nothing}; shown: ${t:-nothing}"
	awk -v o="$o" -v t="$t" 'BEGIN { split(o, a, " "); split(t, b, " "); if (a[1] == "" || a[1] != b[1] || b[6] != "false") exit 1; for (i = 2; i <= 4; i++) if ((a[i] - b[i])^2 > 256) exit 1; want = a[5] == "true" ? 0.5 : 0.25; exit (b[5] - want)^2 > 0.0001 }'
}
fades() { rsince "$1" "$2" | grep -oE 'fade found at [0-9.]+, written [0-9.]+; found changed [0-9]+' | sort | uniq -c | tail -4 | paste -sd/ -; }
back() { dc host "pad button b 100" >/dev/null; sleep 1; for w in host vm; do dc $w "workshop exit" >/dev/null; done; [ -z "$PUT" ] || dc vm "wsscrap $PUT" >/dev/null; dc host "pad unplug" >/dev/null; dc vm "pad unplug" >/dev/null; }
on_end back
for w in host vm; do case "$(dc $w status)" in *Sanctuary*) ;; *) say "set-up: $w to Sanctuary (console coc)"; dc $w "console coc SanctuaryExt" >/dev/null; sleep 5; wait_ingame $w 60;; esac; done
_owned() { dc host "scriptvars $B WorkshopScript OwnedByPlayer" | grep -q 'OwnedByPlayer=true'; }
dc host "console $B.cf \"WorkshopScript.SetOwnedByPlayer\" 1" >/dev/null; wait_for 20 _owned || verdict VOID "Sanctuary did not become the host's"
_ws_in vm || ws_enter_real vm $B || verdict VOID "the friend's E opened no workshop mode ($ENTER_SAID)"; rwalk vm -78900 89950 60
_ws_in host || ws_enter_real host $B || verdict VOID "the host's E opened no workshop mode ($ENTER_SAID)"; rwalk host -79750 89150 60

# The friend holds a new floor; the host sees it
rmark host new; rmark vm new; gone host || bad "something was shown before anybody held a piece ($(pl host))"
ws_top vm && ws_nav vm STRUCTURES WOOD FLOORS || verdict VOID "the friend's build menu: $WS_NAV"
[ -n "$(ours vm)" ] || verdict VOID "the friend holds nothing the game would tell of ($(pl vm))"
if wait_for 10 seen host; then say "the host's game shows the friend's piece"; else bad "the host's game never showed it ($(pl host); $(rsince host new | grep 'PlacingPreview' | tail -2 | cut -c20-220 | paste -sd/ -))"; fi
same vm host || bad "not where the friend has it: $SAME"; say "$SAME"
ws_green vm || { say "never green at $(pos_of vm) ($(ws_state vm | grep -oE 'canPlace=[a-z]+ placeStatus=[0-9]+')): the friend walks to other open ground"; rwalk vm -79100 90250 80; ws_green vm; } || verdict VOID "$BAD the friend's floor never turned green ($(ws_state vm | cut -c1-200))"; same vm host || bad "after it moved: $SAME"; say "moved, may be put down: $SAME"
G=$(field "$(ws_state vm)" held); rkey vm $VK_ENTER; sleep 1.5
[ "$(field "$(dc vm "refinfo $G")" deleted)" = false ] && [ "$(field "$(ws_state vm)" held)" != "$G" ] || verdict VOID "Enter put nothing down"; PUT=$G
# (the menu hands the friend the next floor at once: put away with Tab)
ws_top vm; wait_for 5 gone host && say "put down and the next one put away: the host's game shows nothing" || bad "still shown after the friend let go ($(pl host))"
host_ref() { dc vm "wspower copies" | grep -oE "(^|[ :,])$1(\s\(not loaded\))?=[0-9]+:[0-9A-F]{8}" | grep -oE '[0-9A-F]{8}$' | head -1; }
_made() { [ -n "$(host_ref "$PUT")" ]; }; wait_for 20 _made || verdict VOID "the floor never became the host's"; H=$(host_ref "$PUT"); say "the floor stands: $PUT, the host's $H; fades: $(fades host new)"

# The host takes hold of it with the pad; the friend sees that, saves and loads
grabbed=""; for d in 220 170 280; do
	rwalk host "$H" $d 0.6; dc host "turnto $H 300 aim" >/dev/null; sleep 1; [ "$(field "$(ws_state host)" selected)" = "$H" ] || continue
	dc host "pad button a 100" >/dev/null; sleep 1.5; [ "$(field "$(ws_state host)" held)" = "$H" ] && { grabbed=1; break; }
done
if [ -z "$grabbed" ]; then say "NOT RUN: the host never took hold of the floor ($(ws_state host | cut -c1-200))"; bad "the grabbed piece, the save and the load were not reached"
else
	rmark vm grab; dc host "pad stick r 0.4 0 500" >/dev/null; sleep 1
	wait_for 10 seen vm && say "the friend's game shows what the host holds" || bad "the friend's game never showed the grabbed piece ($(pl vm))"
	same host vm || bad "grabbed, not where the host has it: $SAME"; say "$SAME"
	if [ "$MODE" = picture ]; then   # the held piece away from where it stood, alone on the ground, then the same after it was let go
		p=$(pos_of host); rwalk host $(awk -v p="$p" 'BEGIN { split(p, a, " "); printf "%.0f %.0f", a[1] - 60, a[2] - 420 }') 60; sleep 2; same host vm || bad "walked with, not where the host has it: $SAME"; say "the host walked with it: $SAME"
		read -r _ sx sy sz _ <<<"$(theirs vm)"; [ -n "$sz" ] || verdict VOID "$BAD nothing is shown to look at"; ws_leave vm; rwalk vm "$((sx + 420)) $((sy + 60))" 60
		q=$(dc vm pos); read -r ax az <<<"$(awk -v x="$(field "$q" x)" -v y="$(field "$q" y)" -v z="$(field "$q" z)" -v a="$sx" -v b="$sy" -v c="$sz" 'BEGIN { p = 57.29578; dx = a - x; dy = b - y; dz = c - z - 110; printf "%.2f %.2f", -atan2(dz, sqrt(dx * dx + dy * dy)) * p, atan2(dx, dy) * p }')"
		dc vm "console player.setangle x $ax" >/dev/null; dc vm "console player.setangle z $az" >/dev/null; sleep 1; say "looked at from $(pos_of vm): $(theirs vm)"
		bash "$STAGE/film/vmrec.sh" 6 >/dev/null; sleep 10; scp -q -i "$VM_KEY" -o LogLevel=ERROR "$VM_SSH:C:/F4MP/rec.mp4" "$REPRO_OUT/rec.mp4" 2>/dev/null && say "the friend's screen: $REPRO_OUT/rec.mp4" || bad "no recording"
		[ -z "$BAD" ] || verdict YES "$BAD"; verdict NO "the held piece alone on the ground is recorded"
	fi
	t=$(theirs vm); b=$(ws_copy_of vm "$H"); dc vm "turnto ${b:-$PUT} 300 aim" >/dev/null; sleep 1   # its own copy of that floor stands where it was; the shown one is beside it
	bash "$STAGE/film/vmrec.sh" 6 >/dev/null; sleep 10; scp -q -i "$VM_KEY" -o LogLevel=ERROR "$VM_SSH:C:/F4MP/rec.mp4" "$REPRO_OUT/rec.mp4" 2>/dev/null && say "the friend's screen: $REPRO_OUT/rec.mp4"
	ws_leave vm; sleep 1; if rquicksave vm; then say "the friend saved while it was shown: $(cut -c1-120 <<<"$QUICK_SAVED")"; else verdict VOID "$BAD the friend's quick save was not written"; fi
	wait_for 10 seen vm && say "shown again after the save" || bad "not shown again after the save ($(pl vm))"
	rmark vm load; if rquickload vm; then
		wait_for 25 seen vm && say "shown again after the load" || bad "not shown again after the load ($(pl vm))"; same host vm || bad "after the load, not where the host has it: $SAME"
	else bad "the friend's quick load did not run"; fi
	say "fades in the friend's game: $(fades vm grab)"
	dc host "pad button b 100" >/dev/null; wait_for 6 gone vm && say "the host put it back: the friend's game shows nothing" || bad "still shown after the host put it back ($(pl vm))"
fi
for w in host vm; do n=$(field "$(pl $w)" fadesChanged); [ "${n:-0}" = 0 ] || say "note: $w's engine changed the fade $n times"; done
[ -z "$BAD" ] || verdict YES "$BAD"
verdict NO "each saw what the other held, where it was held, and nothing of it stayed"
