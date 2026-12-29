#!/usr/bin/env bash
# Makes a build folder restored from an earlier build of the branch, or of main, usable for this checkout (build.yml).
#
# A checkout gives every file the time of now, so xmake would take all of them for changed and compile everything again.
# Here every file gets one old time, and only those that differ from the commit the folder was built from
# (build/.built-from) keep now. Whatever can't be told for certain throws the folder away: a full build is always right.
set -euo pipefail

from=build/.built-from
drop() { echo "full build: $*"; rm -rf build; exit 0; }

[ -f "$from" ] || drop "no earlier build of this branch or of main"
commit=$(tr -d '\r\n' < "$from")
[[ "$commit" =~ ^[0-9a-f]{40}$ ]] || drop "the earlier build does not say its commit"
git fetch -q --depth 1 origin "$commit" || drop "commit $commit is gone"
# The build's own rules or a library changed: not worth telling what that touches.
git diff --quiet "$commit" HEAD -- xmake.lua lib .gitmodules tools/xwin.lua .github/workflows/build.yml .github/scripts/reuse-build.sh ||
	drop "xmake.lua, a library or the build's own files changed"

git ls-files -z --recurse-submodules | xargs -0 touch -h -d '2020-01-01 00:00:00'
changed=0
while IFS= read -r -d '' file; do
	changed=$((changed + 1))
	if [ -e "$file" ]; then touch "$file"; fi
done < <(git diff --name-only --no-renames -z "$commit" HEAD)
rm -f "$from"
echo "reusing the build of $commit: $changed files changed since"
