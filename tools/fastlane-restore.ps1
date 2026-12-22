# Puts a player's own mod files back after a lane ran on a test build, and only then lets the next run have the game.
#
#   & tools\fastlane-restore.ps1 -Backup <folder> -Plugins <...\Data\F4SE\Plugins> [-OnRestored { ... }]
#       [-TimeoutSeconds 1800] [-GameProcess Fallout4]
#
# For a script that deploys a build, starts the game and runs a lane: call it in the script's `finally`. The backup holds
# F4Multiplayer.dll, .pdb and .ini, and F4Multiplayer-dir, the mod's own folder.
#   1. stops the game and waits until its process is gone. One just stopped can take many seconds to go, and holds the
#      dll until then: a script that waited 5 s once left its test build installed for the next run;
#   2. copies the backup over the installed files, and compares every one of them with it by hash;
#   3. tries both again until all match, for at most -TimeoutSeconds;
#   4. runs -OnRestored (where the script lets go of whatever keeps others off the game) only when they all match.
# Nothing is copied when the backup lacks one of the three files. Files the backup does not have are left alone.
#
# -OnRestored may call the caller's functions. A $script: variable in it is this script's, not the caller's.
#
# Exit code ($LASTEXITCODE): 0 restored, 1 not. After a 1, -OnRestored did not run: put the files back by hand.
[CmdletBinding(PositionalBinding = $false)]
param(
	[Parameter(Mandatory)][string]$Backup,
	[Parameter(Mandatory)][string]$Plugins,
	[scriptblock]$OnRestored,
	[int]$TimeoutSeconds = 1800,
	[string]$GameProcess = 'Fallout4'
)
$ErrorActionPreference = 'Stop'

try {
	$from = (Resolve-Path -LiteralPath $Backup).ProviderPath.TrimEnd('\')
	$to = (Resolve-Path -LiteralPath $Plugins).ProviderPath.TrimEnd('\')
	$files = [ordered]@{}  # the backup's file -> where it goes
	foreach ($name in 'F4Multiplayer.dll', 'F4Multiplayer.pdb', 'F4Multiplayer.ini') {
		if (-not (Test-Path -LiteralPath "$from\$name" -PathType Leaf)) { throw "the backup has no $name" }
		$files["$from\$name"] = "$to\$name"
	}
	$dir = "$from\F4Multiplayer-dir"
	if (Test-Path -LiteralPath $dir) {
		foreach ($f in Get-ChildItem -LiteralPath $dir -Recurse -File -Force) { $files[$f.FullName] = "$to\F4Multiplayer" + $f.FullName.Substring($dir.Length) }
	}
} catch {
	Write-Host "NOT RESTORED: $_"
	exit 1
}

function Test-Same([string]$a, [string]$b) {
	(Test-Path -LiteralPath $b -PathType Leaf) -and (Get-FileHash -LiteralPath $a).Hash -eq (Get-FileHash -LiteralPath $b).Hash
}

$deadline = (Get-Date).AddSeconds($TimeoutSeconds)
$why = ''
$restored = $false
do {
	try {
		Get-Process -Name $GameProcess -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue
		for ($i = 0; $i -lt 30 -and (Get-Process -Name $GameProcess -ErrorAction SilentlyContinue); $i++) { Start-Sleep -Seconds 1 }
		if (Get-Process -Name $GameProcess -ErrorAction SilentlyContinue) { throw "$GameProcess is still running" }
		foreach ($f in $files.Keys) {
			if (Test-Same $f $files[$f]) { continue }
			[void](New-Item -ItemType Directory -Force (Split-Path $files[$f]))
			Copy-Item -LiteralPath $f -Destination $files[$f] -Force
		}
		$differ = @($files.Keys | Where-Object { -not (Test-Same $_ $files[$_]) })
		if ($differ) { throw "$($differ.Count) file(s) differ from the backup, first $($files[$differ[0]])" }
		$restored = $true
	} catch {
		if ("$_" -ne $why) { $why = "$_"; Write-Host "restore: $why (trying again)" }
		if ((Get-Date) -lt $deadline) { Start-Sleep -Seconds 2 }
	}
} while (-not $restored -and (Get-Date) -lt $deadline)

if (-not $restored) {
	Write-Host "NOT RESTORED after $TimeoutSeconds s: $why. Put $from back over $to by hand before anyone starts the game."
	exit 1
}
Write-Host "restored: $($files.Count) files, all as in the backup"
if ($OnRestored) { & $OnRestored }
exit 0
