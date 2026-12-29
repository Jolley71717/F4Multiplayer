#!/bin/bash
# testmod.sh: the repository's own test plugin (tools/rig/testmod) on both machines for one plan (the header line `testmod`),
# sourced by runplan.sh. Built here if this PC has the Papyrus compiler and its own settings let scripts run, else the two files in $STAGE/testmod. Both machines'
# load orders are kept beside themselves (Plugins.txt.f4mptest) and put back byte for byte.
TESTMOD_FILES=("F4MPTest.esp" "F4MPTest - Main.ba2"); TESTMOD_DIR=""
TESTMOD_HOST_ORDER="$(cygpath -u "${LOCALAPPDATA:-$HOME/AppData/Local}" 2>/dev/null)/Fallout4/Plugins.txt"
_vm_order='$o = "$env:LOCALAPPDATA\Fallout4\Plugins.txt"; $k = "$o.f4mptest"; '

testmod_find() {  # the built files' folder to TESTMOD_DIR
	local f d
	if powershell -NoProfile -File "$(cygpath -w "$RIG_DIR/testmod/build.ps1")" ${TESTMOD_SOURCES:+-Sources "$TESTMOD_SOURCES"} > "$A_OUT/testmod-build.txt" 2>&1; then d="$RIG_DIR/../../build/testmod"; else d="$STAGE/testmod"; fi
	for f in "${TESTMOD_FILES[@]}"; do [ -f "$d/$f" ] || { echo "no $f: build it (tools/rig/testmod/README.md) or put it in $STAGE/testmod"; return 1; }; done
	TESTMOD_DIR=$d
}
testmod_absent() {  # neither machine has the plugin, its archive or a load order set aside
	local f; for f in "${TESTMOD_FILES[@]}"; do
		[ -e "$HOST_GAME/Data/$f" ] && { echo "host has $f"; return 1; }
		[ -n "$(sha_vm "$(_vm_win "$VM_GAME/Data/$f")")" ] && { echo "vm has $f"; return 1; }
	done
	[ -e "$TESTMOD_HOST_ORDER.f4mptest" ] && { echo "host has a load order set aside (Plugins.txt.f4mptest)"; return 1; }
	[ "$(vmssh "${_vm_order}Test-Path -LiteralPath \$k" | tr -d '\r' | tail -1)" = False ] || { echo "vm has a load order set aside, or didn't answer"; return 1; }
}
testmod_install() {
	local f; for f in "${TESTMOD_FILES[@]}"; do _put "$TESTMOD_DIR/$f" "$f" || return 1; done
	cp -f "$TESTMOD_HOST_ORDER" "$TESTMOD_HOST_ORDER.f4mptest" && printf '\r\n*F4MPTest.esp\r\n' >> "$TESTMOD_HOST_ORDER" || { echo "the host's load order was not written"; return 1; }
	[ "$(vmssh "${_vm_order}Copy-Item -LiteralPath \$o \$k -Force; [IO.File]::AppendAllText(\$o, \"\`r\`n*F4MPTest.esp\`r\`n\"); (Select-String -LiteralPath \$o -SimpleMatch '*F4MPTest.esp' -Quiet)" | tr -d '\r' | tail -1)" = True ] || { echo "the VM's load order was not written"; return 1; }
	echo "F4MPTest.esp $(sha_host "$TESTMOD_DIR/F4MPTest.esp" | cut -c1-16) on both"
}
testmod_remove() {
	local f; for f in "${TESTMOD_FILES[@]}"; do
		rm -f "$HOST_GAME/Data/$f"
		vmssh "Remove-Item -LiteralPath '$(_vm_win "$VM_GAME/Data/$f")' -Force -ErrorAction SilentlyContinue" >/dev/null
	done
	[ -e "$TESTMOD_HOST_ORDER.f4mptest" ] && mv -f "$TESTMOD_HOST_ORDER.f4mptest" "$TESTMOD_HOST_ORDER"
	vmssh "${_vm_order}if (Test-Path -LiteralPath \$k) { Move-Item -LiteralPath \$k \$o -Force }" >/dev/null
	testmod_absent
}
