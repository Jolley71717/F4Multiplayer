# save-without-mod-menu.sh: the multiplayer menu pressed by its buttons' names (as address-password.sh does). Sourced.
labels() { dc "$1" mpmenu | sed -nE "s/.*buttons='(.*)' body='.*/\1/p"; }
has() { local l; local IFS='|'; for l in $(labels "$1"); do [[ $l =~ $2 ]] && return 0; done; return 1; }
press() {
	local i=0 l; local IFS='|'
	for l in $(labels "$1"); do
		if [[ $l =~ $2 ]]; then dc "$1" "mpmenu press $i" >/dev/null; sleep 1.2; return 0; fi
		i=$((i + 1))
	done
	return 1
}
go() { local who=$1 re; shift; for re in "$@"; do wait_for 8 has "$who" "$re" && press "$who" "$re" || { say "no button '$re' on that page of $who's menu"; return 1; }; done; }
fresh() { dc "$1" "mpmenu close" >/dev/null; sleep 1; dc "$1" focus >/dev/null; dc "$1" "mpmenu panel" >/dev/null; sleep 1.5; }
shut() { dc "$1" "mpmenu close" >/dev/null; }
