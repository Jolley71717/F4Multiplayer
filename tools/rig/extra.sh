#!/bin/bash
# extra.sh: a second F4SE plugin beside F4Multiplayer for a rig run (runplan.sh --extra <owner/repo>#<pr>), sourced by
# runplan.sh. The same rule as F4Multiplayer's own builds: only a build.yml run of a pull request the repository owner opened
# in that repository (no fork), whose DLL and PDB have the sha256 that run printed in its own log ("BUILD-HASH <sha256> <name>.dll").
#
# Which repositories may be named is local: $STAGE/extra-builds.conf, one "<owner/repo> <plugin name>" per line (# comments),
# never in this repository. The repository's owner must be this repository's owner. The plugin goes into Data/F4SE/Plugins as
# <plugin name>.dll and .pdb on both machines, and comes out again after the run (it must not be there before it).
EXTRA_CONF="$STAGE/extra-builds.conf"
EXTRA_REPO=""; EXTRA_PR=""; EXTRA_NAME=""; EXTRA_DLL=""; EXTRA_PDB=""; EXTRA_SHA=""; EXTRA_SAID=""

# extra_fetch <owner/repo>#<pr>: checks and fetches; sets EXTRA_*; dies (runplan's die) on any refusal
extra_fetch() {
	local spec=$1 line owner me cross sha branch author run dir log wd wp hd hp
	[[ $spec =~ ^([A-Za-z0-9_.-]+/[A-Za-z0-9_.-]+)#([0-9]+)$ ]] || die "--extra wants <owner/repo>#<pr>"
	EXTRA_REPO=${BASH_REMATCH[1]}; EXTRA_PR=${BASH_REMATCH[2]}
	[ -f "$EXTRA_CONF" ] || die "--extra: no $EXTRA_CONF (the repositories a rig run may take a second plugin from)"
	line=$(tr -d '\r' < "$EXTRA_CONF" | grep -vE '^[[:blank:]]*(#|$)' | awk -v r="$EXTRA_REPO" '$1 == r { print; exit }')
	[ -n "$line" ] || die "--extra: $EXTRA_REPO is not in $EXTRA_CONF"
	EXTRA_NAME=$(awk '{ print $2 }' <<<"$line")
	[[ $EXTRA_NAME =~ ^[A-Za-z0-9_-]+$ ]] && [ "$EXTRA_NAME" != F4Multiplayer ] || die "--extra: $EXTRA_CONF gives $EXTRA_REPO no usable plugin name ('$EXTRA_NAME')"
	me=$(gh repo view --json owner -q .owner.login); owner=${EXTRA_REPO%%/*}
	[ -n "$me" ] && [ "$owner" = "$me" ] || die "--extra: $EXTRA_REPO is not owned by this repository's owner ('${me:-?}')"
	read -r cross sha branch author < <(gh pr view "$EXTRA_PR" -R "$EXTRA_REPO" --json isCrossRepository,headRefOid,headRefName,author -q '"\(.isCrossRepository) \(.headRefOid) \(.headRefName) \(.author.login)"')
	[ -n "$sha" ] || die "--extra: gh could not read $EXTRA_REPO PR #$EXTRA_PR"
	[ "$cross" = false ] || die "--extra: $EXTRA_REPO PR #$EXTRA_PR comes from a fork"
	[ "$author" = "$me" ] || die "--extra: $EXTRA_REPO PR #$EXTRA_PR was opened by '${author:-?}', not by the owner"
	run=$(gh run list -R "$EXTRA_REPO" --workflow build.yml --branch "$branch" --limit 40 --json databaseId,headSha,conclusion -q "[.[] | select(.headSha == \"$sha\" and .conclusion == \"success\")][0].databaseId // empty")
	[ -n "$run" ] || die "--extra: no successful build.yml run of $EXTRA_REPO PR #$EXTRA_PR's head ${sha:0:10}"
	dir="$STAGE/builds/$EXTRA_NAME-run$run"
	[ -n "$(find "$dir" -name "$EXTRA_NAME.dll" 2>/dev/null | head -1)" ] || gh run download "$run" -R "$EXTRA_REPO" -D "$dir" >/dev/null || die "--extra: run $run's artifact could not be downloaded"
	EXTRA_DLL=$(find "$dir" -name "$EXTRA_NAME.dll" | head -1); EXTRA_PDB=$(find "$dir" -name "$EXTRA_NAME.pdb" | head -1)
	[ -f "$EXTRA_DLL" ] && [ -f "$EXTRA_PDB" ] || die "--extra: run $run's artifact holds no $EXTRA_NAME.dll and .pdb"
	log=$(gh run view "$run" -R "$EXTRA_REPO" --log 2>/dev/null)
	wd=$(grep -oE "BUILD-HASH [0-9a-f]{64} [ *]?$EXTRA_NAME\\.dll" <<<"$log" | tail -1 | cut -d' ' -f2)
	wp=$(grep -oE "BUILD-HASH [0-9a-f]{64} [ *]?$EXTRA_NAME\\.pdb" <<<"$log" | tail -1 | cut -d' ' -f2)
	hd=$(sha_host "$EXTRA_DLL"); hp=$(sha_host "$EXTRA_PDB")
	[ -n "$wd" ] && [ "$hd" = "$wd" ] || die "REFUSED: the downloaded $EXTRA_NAME.dll's sha256 $hd is not the '${wd:-none}' run $run printed"
	[ -n "$wp" ] && [ "$hp" = "$wp" ] || die "REFUSED: the downloaded $EXTRA_NAME.pdb's sha256 $hp is not the '${wp:-none}' run $run printed"
	mkdir -p "$(dirname "$DLL_LOCK")"
	grep -qE "^$hd " "$DLL_LOCK" 2>/dev/null || echo "$hd dll run=$run commit=$sha repo=$EXTRA_REPO pr=$EXTRA_PR $(date -u +%FT%TZ)" >> "$DLL_LOCK"
	grep -qE "^$hp " "$DLL_LOCK" 2>/dev/null || echo "$hp pdb run=$run commit=$sha repo=$EXTRA_REPO pr=$EXTRA_PR $(date -u +%FT%TZ)" >> "$DLL_LOCK"
	EXTRA_SHA=$hd
	EXTRA_SAID="$EXTRA_NAME from $EXTRA_REPO PR #$EXTRA_PR at ${sha:0:10} (CI run $run, hashes as it printed them)"
}

# extra_absent: neither machine has the plugin now (before the install, and after the removal)
extra_absent() {
	local f; for f in dll pdb; do
		[ -e "$HOST_PLUGINS/$EXTRA_NAME.$f" ] && { echo "host has $EXTRA_NAME.$f"; return 1; }
		[ -n "$(sha_vm "$(_vm_win "$VM_PLUGINS/$EXTRA_NAME.$f")")" ] && { echo "vm has $EXTRA_NAME.$f"; return 1; }
	done; return 0
}
# extra_install: the fetched DLL and PDB on both machines (rigops' _put: sha256 checked on each); refused when not locked
extra_install() {
	_refuse_unlocked "$EXTRA_DLL" && _refuse_unlocked "$EXTRA_PDB" || return 1
	_put "$EXTRA_DLL" "F4SE/Plugins/$EXTRA_NAME.dll" && _put "$EXTRA_PDB" "F4SE/Plugins/$EXTRA_NAME.pdb" && echo "$EXTRA_NAME installed on both (${EXTRA_SHA:0:16})"
}
# extra_remove: the plugin's DLL and PDB taken off both machines again (only those two files)
extra_remove() {
	local f; for f in dll pdb; do
		rm -f "$HOST_PLUGINS/$EXTRA_NAME.$f"
		vmssh "Remove-Item -LiteralPath '$(_vm_win "$VM_PLUGINS/$EXTRA_NAME.$f")' -Force -ErrorAction SilentlyContinue" >/dev/null
	done
	extra_absent
}
