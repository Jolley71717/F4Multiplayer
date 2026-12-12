<#
.SYNOPSIS
  Asks the analyzed Ghidra project of Fallout4.exe one question (tools/engine-audit/README.md).

.EXAMPLE
  powershell -ExecutionPolicy Bypass -File tools/engine-audit/ask.ps1 who ID:2200873
  powershell -ExecutionPolicy Bypass -File tools/engine-audit/ask.ps1 text SwitchFromPowerArmor
  powershell -ExecutionPolicy Bypass -File tools/engine-audit/ask.ps1 dec +98BE40
  powershell -ExecutionPolicy Bypass -File tools/engine-audit/ask.ps1 calls PowerArmor_SwitchFromPowerArmor
  powershell -ExecutionPolicy Bypass -File tools/engine-audit/ask.ps1 -Name   # once after the full analysis: puts CommonLibF4's and our names on it
#>
[CmdletBinding(PositionalBinding = $false)]
param(
	[switch]$Name,
	[string]$Repo = '',
	[string]$CommonLib = '',
	[string]$Ghidra = "$env:USERPROFILE\tools\ghidra_12.2_PUBLIC",
	[string]$Jdk = "$env:USERPROFILE\tools\jdk-25.0.5.1+2",
	[string]$Project = "$env:USERPROFILE\tools\ghidra-full",
	[string]$Game = 'C:\Program Files (x86)\Steam\steamapps\common\Fallout 4',
	[Parameter(Position = 0, ValueFromRemainingArguments = $true)][string[]]$Question
)
$ErrorActionPreference = 'Stop'
$bin = Join-Path $Game 'Data\F4SE\Plugins\version-1-11-240-0.bin'
foreach ($p in @($Ghidra, $Jdk, $bin, (Join-Path $Project 'fo4full.gpr'))) { if (-not (Test-Path -LiteralPath $p)) { throw "not found: $p (the full analysis: tools/engine-audit/README.md)" } }
# (Windows PowerShell has no $PSScriptRoot in a default value)
if (-not $Repo) { $Repo = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path }
if (-not $CommonLib) { $CommonLib = Join-Path $Repo 'lib\commonlibf4\include' }
# Ghidra's batch file breaks on a path with parentheses: the game's files by their 8.3 short names.
$binShort = (New-Object -ComObject Scripting.FileSystemObject).GetFile($bin).ShortPath
$env:JAVA_HOME = $Jdk
$env:PATH = "$Jdk\bin;$env:PATH"
$headless = Join-Path $Ghidra 'support\analyzeHeadless.bat'
$work = Join-Path $env:TEMP "engine-ask-$PID"
New-Item -ItemType Directory -Force -Path $work | Out-Null
$answer = Join-Path $work 'answer.txt'
$log = Join-Path $work 'ghidra.log'
if ($Name) {
	# Saved into the project (no -readOnly): the names stay.
	$line = "call `"$headless`" `"$Project`" fo4full -process Fallout4.exe -noanalysis -scriptPath `"$PSScriptRoot`" -postScript NameGame.java `"$Repo`" $binShort `"$CommonLib`""
} else {
	if (-not $Question) { throw 'ask: who|calls|text|dec|fn <target>, or -Name' }
	# cmd expands %...% even in quotes, and the call below expands them a second time: quadrupled, it is a plain %
	$q = ($Question | ForEach-Object { "`"$($_ -replace '%', '%%%%')`"" }) -join ' '
	$line = "call `"$headless`" `"$Project`" fo4full -process Fallout4.exe -noanalysis -readOnly -scriptPath `"$PSScriptRoot`" -postScript Ask.java $binShort `"$answer`" $q"
}
$bat = Join-Path $work 'run.cmd'
Set-Content -LiteralPath $bat -Encoding ascii -Value "@echo off`r`n$line > `"$log`" 2>&1 < nul"
& cmd /c $bat
if ($Name) {
	Select-String -LiteralPath $log -Pattern 'NameGame:|ERROR' | ForEach-Object { $_.Line }
} elseif (Test-Path -LiteralPath $answer) {
	Get-Content -LiteralPath $answer
} else {
	Select-String -LiteralPath $log -Pattern 'ERROR|Exception' | Select-Object -First 5 | ForEach-Object { $_.Line }
	throw "no answer: see $log"
}
Remove-Item -Recurse -Force -LiteralPath $work -ErrorAction SilentlyContinue
