#!/usr/bin/env bash
# hold.sh: keeps the two games up for looks by hand (dev channel), until $STAGE/hold.go is there or 20 minutes are over.
# Never part of a plan that proves something.
cd "$(dirname "${BASH_SOURCE[0]}")" && . ./lib.sh || exit 2
REPRO_YES_EXIT=1; run_cap 1260; need_session
rm -f "$STAGE/hold.go"; say "HELD: look away; touch $STAGE/hold.go to go on"
for _ in $(seq 1 600); do [ -e "$STAGE/hold.go" ] && break; sleep 2; done
rm -f "$STAGE/hold.go"; verdict NO "held and let go"
