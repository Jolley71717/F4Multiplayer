#!/bin/sh
# Runs TLC on one model: ./run.sh <Spec> <config.cfg> [more TLC options].
# The output also goes to traces/<config>.out, with home folders in paths shortened to ~ and each trace step showing only
# the variables it changed (-difftrace). The exit code is TLC's (124 when the time limit ran out).
# Environment:
#   TLA2TOOLS    the jar (default: tla2tools.jar here)
#   JAVA         a Java 11+ binary (default: java)
#   JAVA_OPTS    the JVM's options (default: -XX:+UseParallelGC; add -Xmx1g to keep a run small)
#   TLC_WORKERS  TLC's worker threads (default: auto, one per core; 1 for a run that must stay light)
#   TLC_TIMEOUT  minutes before TLC is stopped (default: none; needs `timeout`, as in GNU coreutils)
set -e
cd "$(dirname "$0")"
[ $# -ge 2 ] || { echo "usage: $0 <Spec> <config.cfg> [TLC options]" >&2; exit 2; }
spec="$1"; cfg="$2"; shift 2
name="$(basename "$cfg" .cfg)"
jar="${TLA2TOOLS:-tla2tools.jar}"
java="${JAVA:-java}"
mkdir -p traces
meta="$(mktemp -d)"
status="$meta/status"
limit=""
[ -z "${TLC_TIMEOUT:-}" ] || limit="timeout ${TLC_TIMEOUT}m"
set +e
{
	# shellcheck disable=SC2086 # JAVA_OPTS and the limit are lists of words
	$limit "$java" ${JAVA_OPTS:--XX:+UseParallelGC} -cp "$jar" tlc2.TLC -workers "${TLC_WORKERS:-auto}" -difftrace \
		-metadir "$meta/states" "$@" -config "$cfg" "$spec.tla" 2>&1
	echo $? > "$status"
} | sed -E 's#[A-Za-z]:[\/]Users[\/][^\/]+#~#g; s#/(home|Users)/[^/]+#~#g' | tee "traces/$name.out"
code="$(cat "$status" 2>/dev/null || echo 1)"
rm -rf "$meta"
exit "$code"
