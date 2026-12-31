#!/bin/bash
# player-id-file.sh: the player id file of each of the rig's games (F4Multiplayer_player.id) after the first start on a build that
# keeps one for each Steam account, against the copy the run's backup took before it. Nothing a file holds is printed.
#   player-id-file.sh           on both machines the file still has its number, now names an account (a second line: two numbers of
#                               16 digits), and no second file was made beside it
#   player-id-file.sh session   the host's saved session is written in layout 55 or later: it keeps which account a player's id is for
# REPRO: YES when a check fails, NO when all held, VOID when the backup has no file from before the build to compare with.
cd "$(dirname "$0")" || exit 2
. ./lib.sh
REPRO_YES_EXIT=1
run_cap 180

if [ "$1" = session ]; then
	f=$(ls -t "$HOST_F4SE"/F4Multiplayer.dev.*.session 2>/dev/null | head -1); [ -n "$f" ] || verdict VOID "the host has no saved session of the dev channel"
	n=$(od -An -tu2 -j4 -N2 "$f" | tr -d '[:space:]')
	[ "${n:-0}" -ge 55 ] && verdict NO "the saved session is written in layout $n"
	verdict YES "the saved session is written in layout ${n:-?}, which keeps no accounts"
fi

B=$(ls -dt "$STAGE"/backup/plan-*/ 2>/dev/null | head -1); [ -n "$B" ] || verdict VOID "no backup of a plan's run"
BAD=""; bad() { say "FAIL $*"; BAD="$BAD $1;"; }
NAME=F4Multiplayer_player.id
now_text() {
	if [ "$1" = host ]; then cat "$HOST_F4SE/$NAME" 2>/dev/null
	else vmssh "Get-Content \"\$env:USERPROFILE\\Documents\\My Games\\Fallout4\\F4SE\\$NAME\""; fi | tr -d '\r'
}
now_count() {
	if [ "$1" = host ]; then ls "$HOST_F4SE"/F4Multiplayer_player*.id 2>/dev/null | wc -l
	else vmssh "@(Get-ChildItem \"\$env:USERPROFILE\\Documents\\My Games\\Fallout4\\F4SE\" -Filter 'F4Multiplayer_player*.id').Count"; fi | tr -d '[:space:]'
}
line() { sed -n "$2p" <<<"$1" | tr -d '[:space:]'; }
OLD=0
for w in host vm; do
	b=$(tr -d '\r' < "$B$w/$NAME" 2>/dev/null); t=$(now_text $w); c=$(ls "$B$w"/F4Multiplayer_player*.id 2>/dev/null | wc -l | tr -d '[:space:]'); n=$(now_count $w)
	[[ $(line "$b" 1) =~ ^[0-9a-fA-F]{16}$ ]] || { say "$w: the backup has no player id file: nothing to compare"; continue; }
	[ -z "$(line "$b" 2)" ] || { say "$w: the backup's file names an account already: not one from before this build"; continue; }
	OLD=$((OLD + 1)); was=$BAD
	[ "$(line "$t" 1)" = "$(line "$b" 1)" ] || bad "$w: its number changed"
	[[ $(sed -n 2p <<<"$t") =~ ^[0-9a-f]{16}\ [0-9a-f]{16}$ ]] || bad "$w: it names no account"
	[ "$n" = "$c" ] || bad "$w: there are ${n:-?} files, $c before"
	[ "$BAD" != "$was" ] || say "PASS $w: the same number, now one account's, and no second file"
done
[ -z "$BAD" ] || verdict YES "$BAD"
[ $OLD = 2 ] || verdict VOID "$OLD of 2 machines had a file from before this build"
verdict NO "both files kept their number and now name an account"
