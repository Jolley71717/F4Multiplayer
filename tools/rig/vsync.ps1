# vsync.ps1 [-Set N] [-AfterMs MS] [-GamePath PATH]: reads, and with -Set writes, the running game's vsync: the renderer's
# present interval (RendererData +0x40; 0 = no vsync), found through the Address Library like tools/addrcheck.ps1 finds
# its addresses. For the rig's vsync_other_mod check on a build without the `vsync` dev command (main's DLL): it plays
# another mod that turns vsync off for loading screens. -AfterMs waits that long before the write (the other mod putting
# its own back while the loading screen is up). Prints "vsync=N refresh=R" (R: the screen's refresh rate in Hz) as read
# after any write, and with -Set "before=N": the value just before the write. -Set takes 0 to 4, as the dev command. Touches
# nothing else.
param(
	[ValidateRange(-1, 4)][int]$Set = -1,
	[int]$AfterMs = 0,
	[string]$GamePath = 'F:\SteamLibrary\steamapps\common\Fallout 4'
)

$ErrorActionPreference = 'Stop'

$RENDERER_DATA = 2704429  # ID::BSGraphics::GetRendererData (lib/commonlibf4/include/RE/IDs.h)

# The Address Library file of the version this folder holds.
$ver = (Get-Item -LiteralPath (Join-Path $GamePath 'Fallout4.exe')).VersionInfo.FileVersion -replace '\.', '-'
$bin = Join-Path $GamePath "Data\F4SE\Plugins\version-$ver.bin"
$db = [IO.File]::ReadAllBytes($bin)
$count = [BitConverter]::ToUInt64($db, 0)
$offset = $null
for ($i = 0; $i -lt $count; $i++) {
	$at = 8 + $i * 16
	if ([BitConverter]::ToUInt64($db, $at) -eq $RENDERER_DATA) { $offset = [BitConverter]::ToUInt64($db, $at + 8); break }
}
if ($null -eq $offset) { throw "ID $RENDERER_DATA not in $bin" }

Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
public static class RigMemory {
	[DllImport("kernel32.dll", SetLastError = true)] public static extern IntPtr OpenProcess(int access, bool inherit, int pid);
	[DllImport("kernel32.dll", SetLastError = true)] public static extern bool ReadProcessMemory(IntPtr h, IntPtr at, byte[] buffer, int size, out IntPtr done);
	[DllImport("kernel32.dll", SetLastError = true)] public static extern bool WriteProcessMemory(IntPtr h, IntPtr at, byte[] buffer, int size, out IntPtr done);
	[DllImport("kernel32.dll")] public static extern bool CloseHandle(IntPtr h);
	public static byte[] Read(IntPtr h, long at, int size) {
		var buffer = new byte[size]; IntPtr done;
		if (!ReadProcessMemory(h, new IntPtr(at), buffer, size, out done)) throw new Exception("read failed: " + Marshal.GetLastWin32Error());
		return buffer;
	}
	public static void Write(IntPtr h, long at, byte[] bytes) {
		IntPtr done;
		if (!WriteProcessMemory(h, new IntPtr(at), bytes, bytes.Length, out done)) throw new Exception("write failed: " + Marshal.GetLastWin32Error());
	}
}
'@

$game = Get-Process Fallout4 | Select-Object -First 1
$access = 0x0010 -bor 0x0400  # PROCESS_VM_READ, PROCESS_QUERY_INFORMATION
if ($Set -ge 0) { $access = $access -bor 0x0020 -bor 0x0008 }  # PROCESS_VM_WRITE, PROCESS_VM_OPERATION
$h = [RigMemory]::OpenProcess($access, $false, $game.Id)
if ($h -eq [IntPtr]::Zero) { throw "could not open the game's process" }
try {
	$base = $game.MainModule.BaseAddress.ToInt64()
	$renderer = [BitConverter]::ToInt64([RigMemory]::Read($h, $base + [int64]$offset, 8), 0)
	if ($renderer -eq 0) { throw 'no renderer yet' }
	if ($Set -ge 0) {
		if ($AfterMs -gt 0) { Start-Sleep -Milliseconds $AfterMs }
		$before = [BitConverter]::ToUInt32([RigMemory]::Read($h, $renderer + 0x40, 4), 0)  # what was there just before the write
		[RigMemory]::Write($h, $renderer + 0x40, [BitConverter]::GetBytes([uint32]$Set))
	}
	$data = [RigMemory]::Read($h, $renderer, 0x48)
	$num = [BitConverter]::ToUInt32($data, 0x1C); $den = [BitConverter]::ToUInt32($data, 0x20)
	$refresh = if ($den) { [int]($num / $den) } else { 0 }
	"vsync=$([BitConverter]::ToUInt32($data, 0x40)) refresh=$refresh$(if ($Set -ge 0) { " before=$before" })"
} finally {
	[void][RigMemory]::CloseHandle($h)
}
