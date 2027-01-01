#!/bin/bash
# maptravel.sh <host|vm> <markerRefHex> <regex on the marker's name>
#
# That game's player fast travels as a player does, with the pad: the Pip-Boy opened (B), its pages turned to the map (right
# trigger), the cursor moved onto the marker (left stick), the marker chosen (A) and the question answered with its Yes. The
# marker must be on the player's map already and in the Commonwealth. Nothing is chosen unless the page shows the wanted name
# under the cursor. Exit 0 when the player stands at the marker, 1 when not, 2 for a wrong call.
#
# How the cursor finds the marker. The page draws a world spot at offset + scale * n, n = 0..1 across the world map from its
# north-west corner (friendmap says the offset and the scale). The cursor has a movie of its own, whose
# corners line up with the page's window (measured on the rig 2026-12-31). A marker outside the window is reached by holding the
# stick at the window's edge, which pans the map.
# How fast the two go differs from PC to PC (on one the 0.35 px a ms of the first overshot from edge to edge, 2027-01-01), so the
# cursor's pace is measured at each push, and a pan that went too far is followed by one half as long.
. "$(dirname "${BASH_SOURCE[0]}")/env.sh"
set +eu
who=$1; mark=$2; want=$3
[[ $who =~ ^(host|vm)$ && $mark =~ ^[0-9A-Fa-f]{1,8}$ && -n $want ]] || { sed -n '2,3p' "$0"; exit 2; }
say() { echo "$who: $*"; }
pad() { dc "$who" "pad $*" >/dev/null; }
menu_up() { dc "$who" menus | grep -oE '^open=[^ ]*' | grep -q "$1:"; }
await() { local n=$1 i; shift; for ((i = 0; i < n * 2; i++)); do "$@" && return 0; sleep 0.5; done; return 1; }
logtail() {
	dc "$who" "log flush" >/dev/null
	if [ "$who" = host ]; then tail -n 400 "$HOST_F4SE/F4Multiplayer.log"
	else vmssh 'Get-Content "$env:USERPROFILE\Documents\My Games\Fallout4\F4SE\F4Multiplayer.log" -Tail 400'; fi | tr -d '\r'
}
# movie <menu> <path> [depth]: that object's lines, from the last reading alone
movie() {
	case "$(dc "$who" "gfx $1 $2 ${3:-1}")" in error*|"") return 1 ;; esac
	logtail | awk -v H="gfx: $2 type=" '{ i = index($0, "gfx: "); if (!i) next; s = substr($0, i) } index(s, H) == 1 { t = ""; next } { t = t s "\n" } END { printf "%s", t }'
}
at() { grep -E "\.$1 x=" | tail -1 | sed -E 's/.* x=([-0-9.]+) y=([-0-9.]+) w=([-0-9.]+).*/\1 \2 \3/'; }
cursor() { movie CursorMenu root | at Cursor_mc; }
page() { movie PipboyMenu root.Menu_mc.CurrentPage | at WorldMapHolder_mc; }
named() { movie PipboyMenu root.Menu_mc.CurrentPage.SelectionInfo_mc | sed -nE "s/.*Location_tf .*text='([^']*)'.*/\1/p" | tail -1; }
on_map() { dc "$who" friendmap | grep -q 'map=world'; }
leave() { local i; for i in 1 2 3 4; do menu_up PipboyMenu || menu_up MessageBoxMenu || return 0; pad button b 120; sleep 1.5; done; }
pos() { dc "$who" "$1" | grep -oE ' [xy]=[-0-9.]+' | head -2 | cut -d= -f2 | paste -sd' '; }

target=$(pos "refinfo $mark"); [ -n "$target" ] || { say "no such marker $mark"; exit 1; }
pad stick l 0 0 300; sleep 1.2   # the press a pad starts with is lost
for i in 1 2 3; do menu_up PipboyMenu && break; pad button b 120; await 6 menu_up PipboyMenu; done   # a press with the weapon coming up is not taken
menu_up PipboyMenu || { say "the Pip-Boy did not open"; exit 1; }
sleep 2
for i in 1 2 3 4 5 6; do on_map && break; pad trigger r 1 150; sleep 1.6; done
on_map || { say "no world map in the Pip-Boy"; leave; exit 1; }
fit=$(dc "$who" friendmap | grep -oE ' w(scale|offset)=[-0-9.]+' | cut -d= -f2 | paste -sd' ')

found=0; was=""; pushed=no
pace=0.35       # px a ms with the stick full over
pan=700; lastedge="0 0"
for ((i = 0; i < 40; i++)); do
	c=$(cursor); p=$(page); [ -n "$c" ] && [ -n "$p" ] || { sleep 1; continue; }
	read -r mx my mt tx ty near <<<"$(awk -v r="$pace" -v t="$target" -v f="$fit" -v c="$c" -v p="$p" 'BEGIN {
		split(t, w, " "); split(f, k, " "); split(c, u, " "); split(p, h, " "); s = h[3] / 2048
		px = h[1] + s * (k[2] + k[1] * (w[1] + 135168) / 249856); py = h[2] + s * (30 + k[2] + k[1] * (102400 - w[2]) / 249856)
		x = 50 + (px - 46) * 0.6103; y = 63.4 + (py - 74.5) * 0.6155
		dx = x - u[1]; dy = y - u[2]; far = sqrt(dx * dx + dy * dy); v = far > 60 ? 1 : 0.4; if (far < 40 * r * v) v = far < 6 * r ? 0.15 : far / (40 * r); ms = far / (r * v); if (ms > 900) ms = 900; if (ms < 40) ms = 40
		if (far < 0.01) far = 0.01
		printf "%.2f %.2f %d %.0f %.0f %.1f", v * dx / far, -v * dy / far, ms, x, y, far }')"
	# a press at the window's edge isn't taken: the map is panned until the marker is well inside, as far as it goes
	edge=$(awk -v x="$tx" -v y="$ty" 'BEGIN { print (x > 485 ? 1 : x < 100 ? -1 : 0), (y > 365 ? -1 : y < 100 ? 1 : 0) }')
	if [ "$edge" != "0 0" ] && [ "$p$edge" != "$was" ]; then
		was=$p$edge
		# the other way than last time, in x or in y: the last pan went past it
		awk -v a="$lastedge" -v b="$edge" 'BEGIN { split(a, p, " "); split(b, q, " "); exit !(p[1] * q[1] < 0 || p[2] * q[2] < 0) }' && pan=$((pan > 120 ? pan / 2 : 60))
		lastedge=$edge
		pad stick l $edge $pan; sleep "$(awk -v m="$pan" 'BEGIN { print m / 1000 + 0.35 }')"; [ "$(page)" = "$p" ] && [ "$pushed" != yes ] && { pushed=yes; was=""; }; continue   # the first push may only bring the cursor to the edge
	fi
	if awk -v n="$near" 'BEGIN { exit !(n < 7) }'; then
		name=$(named); [[ $name =~ $want ]] && { found=1; break; }
		say "on the spot ($tx,$ty) the page shows '$name'"; pad stick r 0 1 200; sleep 0.8; continue   # closer: other marks lie over it
	fi
	pad stick l "$mx" "$my" "$mt"; sleep "$(awk -v m="$mt" 'BEGIN { print m / 1000 + 0.35 }')"
	pace=$(awk -v r="$pace" -v a="$c" -v b="$(cursor)" -v x="$mx" -v y="$my" -v m="$mt" 'BEGIN {
		n = split(b, q, " "); split(a, p, " "); full = m * sqrt(x * x + y * y)
		if (n < 2) { print r; exit }
		got = sqrt((q[1] - p[1]) ^ 2 + (q[2] - p[2]) ^ 2) / full
		# it ended at the edge, where no aim of ours lies: it is faster than thought, how much can only be tried
		if (q[1] <= 52 || q[1] >= 531 || q[2] <= 65 || q[2] >= 400) got = got > r * 1.6 ? got : r * 1.6
		else if (full < 30) got = r   # too short to measure
		 print (got < 0.1 ? 0.1 : got > 4 ? 4 : got) }')
done
[ $found = 1 ] || { say "the cursor never found $mark ($want): cursor $c, map $p, pace $pace, pan $pan ms, last name '$name'"; leave; exit 1; }
say "on the map: '$name'"
pad button a 120
Q=root.Menu_mc.CurrentPage.MessageHolder_mc   # the question comes up in the page itself: Yes (chosen), No, Place Marker
asked() { box=$(movie PipboyMenu $Q 8); body=$(sed -nE "s/.*\.Body_tf .*text='(.*)' color.*/\1/p" <<<"$box" | tail -1); [ -n "$body" ]; }
await 5 asked || { say "no question came for '$name'"; leave; exit 1; }
yes=$(grep -v 'Body_tf' <<<"$box" | sed -nE "s/.*text='([^']+)' color.*/\1/p" | grep -vE '^ *$|^Item$' | head -1)
[[ $body = "Fast travel"* && ${yes^^} = YES ]] || { say "not the question for a fast travel: '$body', first answer '$yes'"; leave; exit 1; }
say "'$body' $yes"
pad button a 120
left() { ! menu_up PipboyMenu; }
await 15 left || { say "the game did not travel (it refuses with enemies near): $(dc "$who" "enemies 4000" | cut -c1-200)"; leave; exit 1; }
gone() { ! menu_up LoadingMenu && ! menu_up PipboyMenu; }
await 90 gone || { say "still loading"; exit 1; }
sleep 3
there=$(pos pos); d=$(awk -v a="$there" -v b="$target" 'BEGIN { split(a, p, " "); split(b, q, " "); printf "%.0f", sqrt((p[1] - q[1]) ^ 2 + (p[2] - q[2]) ^ 2) }')
say "at $there, $d from the marker"
[ "$d" -le 8000 ]   # the spot beside a big place can be 5500 from its marker
