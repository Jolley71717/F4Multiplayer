#!/bin/bash
# missing-piece.sh: a friend builds a piece of a plugin the host's game lacks, at one of the host's settlements (Sanctuary). The host's
# game can't make it, so the answer must come at once, not after the 15 seconds a request waits, and the notice names the plugin's
# file. The piece stays the friend's. A piece both games have, built right after, must still become the host's.
# The plugin is F4MPLack.esp: one static object, written here byte by byte and put on the VM only, never on the host. Nothing of the
# rig's own add-ons or load order is changed: the VM's Plugins.txt is kept beside itself (Plugins.txt.f4mplack) and put back byte
# for byte at the end, the file is taken off, and the VM's game starts again without it.
# Set-up by console and dev channel, said here: Sanctuary made the host's (SetOwnedByPlayer), and the builds are wsreport place (the
# rig's stand-in for a build: a piece made and reported as workshop mode's own is).
# REPRO: YES when a check fails, NO when all held, VOID when the plugin did not load on the VM.
cd "$(dirname "$0")" || exit 2
. ./lib.sh
. "$RIG/rigops.sh"
REPRO_YES_EXIT=1
BENCH=000250FE; BOTH=${BOTH:-00118F57}   # Sanctuary's workbench; the workshop's sleeping bag
FILE=F4MPLack.esp; MAX_WAIT=${MAX_WAIT:-2}
run_cap 960
need_session
BAD=""; bad() { say "FAIL $*"; BAD="$BAD $1;"; }

# ---- the plugin: a header that names Fallout4.esm, and one STAT, 01000800
hex() { local h; h=$(printf '%08x' "$1"); printf '%s' "${h:6:2}${h:4:2}${h:2:2}${h:0:2}"; }                    # 32 bits, little-endian
hex16() { local h; h=$(printf '%04x' "$1"); printf '%s' "${h:2:2}${h:0:2}"; }
text() { printf '%s' "$1" | od -An -v -tx1 | tr -d ' \n'; }
sub() { printf '%s' "$(text "$1")$(hex16 $((${#2} / 2)))$2"; }                                                  # sub <tag> <its bytes, hex>
record() { printf '%s' "$(text "$1")$(hex $((${#3} / 2)))$(hex 0)$(hex "$2")$(hex 0)$(hex16 131)$(hex16 0)$3"; }   # record <type> <id> <its fields, hex>
plugin() {
	local stat head
	stat=$(record STAT 0x01000800 "$(sub EDID "$(text F4MPLackPiece)00")$(sub OBND 000000000000000000000000)$(sub MODL "$(text MarkerX.nif)00")")
	head=$(record TES4 0 "$(sub HEDR "0000803f$(hex 2)$(hex 0x801)")$(sub CNAM "$(text F4Multiplayer)00")$(sub SNAM "$(text 'A test plugin. Not for play.')00")$(sub MAST "$(text Fallout4.esm)00")$(sub DATA 0000000000000000)")
	printf '%s' "$head$(text GRUP)$(hex $((24 + ${#stat} / 2)))$(text STAT)$(hex 0)$(hex 0)$(hex 0)$stat"
}
write_plugin() { local h i; h=$(plugin); for ((i = 0; i < ${#h}; i += 2)); do printf "\\x${h:i:2}"; done > "$1"; }
if [ "$1" = write ]; then write_plugin "${2:?a file}"; exit; fi   # to look at it without a game

ON_VM="$(_vm_win "$VM_GAME/Data/$FILE")"; ORDER='$o = "$env:LOCALAPPDATA\Fallout4\Plugins.txt"; $k = "$o.f4mplack"; '
vm_stopped() { [ "$(vmssh 'if (Get-Process Fallout4 -ErrorAction SilentlyContinue) { "up" } else { "down" }' | tr -d '[:space:]')" = down ]; }
stop_vm() { vmssh 'Stop-Process -Name Fallout4 -Force -ErrorAction SilentlyContinue' >/dev/null; wait_for 40 vm_stopped; sleep 2; }
clean() { [ "$(vmssh "${ORDER}(Test-Path -LiteralPath \$k) -or (Test-Path -LiteralPath '$ON_VM')" | tr -d '[:space:]')" = False ]; }
take_off() {
	stop_vm || say "the VM's game did not stop"
	vmssh "${ORDER}if (Test-Path -LiteralPath \$k) { Move-Item -LiteralPath \$k \$o -Force }; Remove-Item -LiteralPath '$ON_VM' -Force -ErrorAction SilentlyContinue" >/dev/null
	if clean; then say "end: $FILE is off the VM and its load order is back"; else say "end: LOOK AT THE VM: $FILE or Plugins.txt.f4mplack is still there"; fi
	ops_restart_vm SanctuaryExt
}

clean || verdict VOID "the VM has $FILE or a load order set aside already (take it out by hand first), or did not answer"
[ -e "$HOST_GAME/Data/$FILE" ] && verdict VOID "the host has $FILE: it must lack it"
write_plugin "$REPRO_OUT/$FILE"
on_end take_off
stop_vm || verdict VOID "the VM's game did not stop"
scp -q -i "$VM_KEY" -o LogLevel=ERROR -o ConnectTimeout=20 "$REPRO_OUT/$FILE" "$VM_SSH:$VM_GAME/Data/$FILE"
[ "$(sha_vm "$ON_VM")" = "$(sha_host "$REPRO_OUT/$FILE")" ] || verdict VOID "$FILE did not reach the VM whole"
r=$(vmssh "${ORDER}Copy-Item -LiteralPath \$o \$k; [IO.File]::AppendAllText(\$o, \"\`r\`n*$FILE\`r\`n\"); (Test-Path -LiteralPath \$k) -and (Select-String -LiteralPath \$o -SimpleMatch '*$FILE' -Quiet)" | tr -d '[:space:]')
[ "$r" = True ] || verdict VOID "the VM's load order was not written"
ops_restart_vm SanctuaryExt || verdict VOID "the VM's game did not come back with $FILE"
need_session

# ---- the piece's form ID on the VM: its plugin's place in the load order there
PIECE=""
for ((i = 1; i < 254; i++)); do
	id=$(printf '%02X000800' $i)
	r=$(dc vm "mods forms $id"); grep -qF "ours $id ($FILE)" <<<"$r" && { PIECE=$id; break; }
	grep -qF "ours $id (?)" <<<"$r" && break   # past the last plugin
done
[ -n "$PIECE" ] || verdict VOID "$FILE is not in the VM's load order"
say "the piece is $PIECE on the VM; $(dc host "mods" | cut -c1-120)"

dc host "console $BENCH.cf \"WorkshopScript.SetOwnedByPlayer\" 1" >/dev/null
_owned() { dc host "scriptvars $BENCH WorkshopScript OwnedByPlayer" | grep -q 'OwnedByPlayer=true'; }
wait_for 20 _owned || verdict VOID "Sanctuary did not become the host's"
# The host opens the workshop once, with a real E, as a host does: before that there is no workshop data to add a friend's piece to.
if ! _ws_in host; then ws_enter_real host $BENCH || verdict VOID "the host's real E opened no workshop mode ($ENTER_SAID)"; fi
ws_leave host
sleep 3

# build <base>: made and reported on the VM, asked of the host: REF and SEQ, and T0, the second its request went
answer() { rsince vm build | grep -E "WorkshopSync: request $SEQ \(build\) at workbench $BENCH: " | head -1; }
_answered() { [ -n "$(answer)" ]; }
_asked() { SEQ=$(rsince vm build | sed -nE "s/.*WorkshopSync: our $REF \(base $1\) at workbench $BENCH asked of the host as request ([0-9]+).*/\1/p" | head -1); [ -n "$SEQ" ]; }
build() {
	rmark vm build; SEQ=""
	REF=$(dc vm "wsreport place $1 $BENCH" | grep -oE '[0-9A-F]{8}' | head -1)
	[ -n "$REF" ] || { bad "build: $1 was not made on the VM"; return 1; }
	wait_for 10 _asked "$1" || { bad "build: $1 was not asked of the host"; return 1; }
}
_ms() { sed -nE 's/.*([0-9]{2}):([0-9]{2}):([0-9]{2})\.([0-9]{3}).*/\1 \2 \3 \4/p' <<<"$1" | awk '{ print ($1 * 3600 + $2 * 60 + $3) * 1000 + $4 }'; }   # a log line's time of day

# Our notice alone: the ones a join brings are waited out first.
_quiet() { [ -z "$(rhud vm)" ]; }
sleep 12   # what the join had to say is over (a notice stands some 4 s)
_queue() { dc vm 'net status' | grep -oE 'hud: .{0,120}' | head -1; }
# an entry of the HUD's list that shows no text in the dump: read by its own path
MSGS=root.HUDNotificationsGroup_mc.Messages_mc
blanks() {
	local i all
	rmark vm blank; dc vm "gfx HUDMenu $MSGS 4" >/dev/null; sleep 0.3; all=$(rsince vm blank | grep -F "gfx: $MSGS.")
	for i in $(grep -oE 'Messages_mc\.instance[0-9]+ ' <<<"$all" | sort -u | sed 's/.*\.//; s/ //'); do
		grep -qE "$i\..*MessageText_tf .*text='" <<<"$all" && continue
		say "lacks: an entry without a text: $(grep -oE "$i x=.*" <<<"$all" | head -1)"; ENTRY=$i
		rmark vm blank2; for p in "$MSGS.$i" "$MSGS.$i.HUDMessageItemInternal_mc"; do say "lacks: $p: $(dc vm "gfx HUDMenu $p 3")"; done
		sleep 0.3; rsince vm blank2 | grep -oE "gfx: .*text='[^']*'" | sed 's/.*text=/lacks: its own text: /' | while read -r l; do say "$l"; done
	done
}
ENTRY=""
# The HUD's list is dumped over and over from before the build: a notice with nothing behind it is gone after some 4 s, and a first
# look after the answer had been read came 4.6 s late (2026-12-24, twice "no notice"). rhud repeats old text once the list is empty,
# so the dumps in the log since the build are what counts.
LOOK="$REPRO_OUT/look"; : > "$LOOK"; N0=$(_queue | grep -oE 'shown=[0-9]+')
( end=$((SECONDS + 60)); while [ -e "$LOOK" ] && [ $SECONDS -lt $end ]; do dc vm "gfx HUDMenu $MSGS 4" >/dev/null; done ) & LOOKS=$!
sleep 2
# ---- 1. the piece the host lacks
if build $PIECE; then
	if wait_for 20 _answered; then
		a=$(answer); q=$(rsince vm build | grep -E "asked of the host as request $SEQ" | head -1)
		grep -qF "the host's game lacks its plugin" <<<"$a" || bad "lacks: the answer was another one: ${a#*WorkshopSync: }"
		ta=$(_ms "$a"); tq=$(_ms "$q"); gap=$((${ta:-0} - ${tq:-0}))
		say "lacks: answered after $gap ms: ${a#*WorkshopSync: }"
		if [ -z "$ta" ] || [ -z "$tq" ]; then bad "lacks: the log lines' times could not be read"
		elif [ $gap -gt $((MAX_WAIT * 1000)) ]; then bad "lacks: the answer took $gap ms"; fi
		seen() { rsince vm build | grep -F "gfx: $MSGS." | grep -F 'MessageText_tf' | grep -F "$FILE" | head -1; }
		wait_for 25 eval '[ -n "$(seen)" ]'; SEEN=$(seen); rm -f "$LOOK"; wait $LOOKS
		say "lacks: notices given to the HUD: $N0 before, $(_queue | grep -oE 'shown=[0-9]+') after; $(rsince vm build | grep -cF "gfx: $MSGS type=") looks at its list"
		if [ -n "$SEEN" ]; then say "lacks: on the HUD: $(sed -E "s/.*text=//; s/ color=.*//" <<<"$SEEN")"; else bad "lacks: no notice named $FILE"; fi
		sleep 3; r=$(dc vm "refinfo $REF")
		grep -q 'no such reference' <<<"$r" && bad "lacks: the friend's piece is gone"
		[ -n "$BAD" ] || say "PASS lacks: answered at once, told which file, the piece is still the friend's"
	else bad "lacks: no answer in 20 s"; fi
fi

# ---- 2. a piece both have
B=$BAD
if build $BOTH; then
	if wait_for 20 _answered; then a=$(answer); grep -qE ': applied, the host.s [0-9A-F]{8}' <<<"$a" || bad "both: not the host's: ${a#*WorkshopSync: }"
	else bad "both: no answer in 20 s"; fi
	[ "$BAD" != "$B" ] || say "PASS both: ${a#*WorkshopSync: }"
fi
[ -z "$BAD" ] || verdict YES "$BAD"
verdict NO "answered at once with the file's name, and a piece both have still became the host's"
