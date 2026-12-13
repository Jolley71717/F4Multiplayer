<#
.SYNOPSIS
  Checks every engine address the plugin's source names in the game's own code (tools/engine-audit/README.md).

.DESCRIPTION
  Runs EngineAudit.java in Ghidra headless on an import of Fallout4.exe (made once, no auto-analysis) and writes facts.txt,
  flags.txt and decomp/ to -Out. Exits 1 when flags.txt lists anything.

.EXAMPLE
  powershell -ExecutionPolicy Bypass -File tools/engine-audit/run.ps1 -Repo C:\Users\me\git\wt-batch1
#>
param(
	[string]$Repo = (Resolve-Path "$PSScriptRoot\..\..").Path,
	[string]$Ghidra = "$env:USERPROFILE\tools\ghidra_12.2_PUBLIC",
	[string]$Jdk = "$env:USERPROFILE\tools\jdk-25.0.5.1+2",
	[string]$Project = "$env:USERPROFILE\tools\ghidra-proj",
	[string]$Game = 'C:\Program Files (x86)\Steam\steamapps\common\Fallout 4',
	[string]$Out = "$env:USERPROFILE\tools\engine-audit-out"
)
$ErrorActionPreference = 'Stop'
$exe = Join-Path $Game 'Fallout4.exe'
$bin = Join-Path $Game 'Data\F4SE\Plugins\version-1-11-240-0.bin'
foreach ($p in @($Ghidra, $Jdk, $exe, $bin, $Repo)) { if (-not (Test-Path -LiteralPath $p)) { throw "not found: $p" } }
# analyzeHeadless.bat breaks on a path with parentheses ("Program Files (x86)"): the short 8.3 names, which have none.
$fso = New-Object -ComObject Scripting.FileSystemObject
$exeShort = $fso.GetFile($exe).ShortPath
$binShort = $fso.GetFile($bin).ShortPath
$env:JAVA_HOME = $Jdk
$env:PATH = "$Jdk\bin;$env:PATH"
New-Item -ItemType Directory -Force -Path $Project, $Out | Out-Null
$headless = Join-Path $Ghidra 'support\analyzeHeadless.bat'
$scripts = $PSScriptRoot
$log = Join-Path $Out 'ghidra.log'
if (Test-Path -LiteralPath (Join-Path $Project 'fo4.gpr')) {
	$mode = @('-process', 'Fallout4.exe', '-noanalysis', '-readOnly')
} else {
	$mode = @('-import', $exeShort, '-noanalysis')
}
# The run as a batch file of its own: cmd /c mangles a redirection handed to it among quoted arguments.
$bat = Join-Path $Out 'run.cmd'
$line = (@("call `"$headless`"", "`"$Project`"", 'fo4') + $mode + @('-scriptPath', "`"$scripts`"", '-postScript', 'EngineAudit.java', "`"$Repo`"", $binShort, "`"$Out`"")) -join ' '
Set-Content -LiteralPath $bat -Encoding ascii -Value "@echo off`r`n$line > `"$log`" 2>&1 < nul"
& cmd /c $bat
$flags = Join-Path $Out 'flags.txt'
if (-not (Test-Path -LiteralPath (Join-Path $Out 'facts.txt'))) {
	Get-Content -LiteralPath $log -Tail 30
	throw "no facts.txt: see $log"
}
$n = @(Get-Content -LiteralPath $flags | Where-Object { $_.Trim() }).Count
"engine audit: $n flag(s); facts and flags in $Out"
if ($n -gt 0) { exit 1 }
