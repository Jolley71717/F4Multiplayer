# Closes the GitHub issues whose fix has shipped in a final release (vX.Y.Z, never an rc), with a comment saying which
# version. An issue is closed when it ships, not when its fix merges. See docs\RELEASING.md, "Closing shipped issues".
#
#   tools\close-shipped-issues.ps1 -Tag v0.29.10           (dry run: prints what it would do)
#   tools\close-shipped-issues.ps1 -Tag v0.29.10 -Apply    (comments and closes)
#
# A fix PR is a merged PR whose title or body says "Fixes", "Fixed", "Closes", "Resolves" or "Fix for" and then #N
# (a bare mention is not a fix). The issue ships in -Tag when a fix PR's merge commit is an ancestor of the tag and no
# fix PR for it is still open; a PR merged into another branch counts once main (and so the tag) holds its commit.
# An open issue whose fix shipped in an earlier final tag is closed too, naming the first final tag that holds it.
# Needs only gh and git.
param(
	[Parameter(Mandatory = $true)][string]$Tag,
	[switch]$Apply
)

# The comment on each closed issue. {0} is the version without its "v". Plain words for players; no names, no ids.
$CommentTemplate = 'Fixed in {0} (GitHub and Nexus). Please update, and reopen this or file a new report if it still happens.'

$ErrorActionPreference = 'Stop'
Set-Location (Split-Path $PSScriptRoot -Parent)
$env:Path = "C:\Program Files\Git\cmd;C:\Program Files\GitHub CLI;" + $env:Path

if ($Tag -notmatch '^v\d+\.\d+\.\d+$') { throw "-Tag takes a final release tag such as v0.29.10, not '$Tag' (an rc never closes an issue)" }

function Invoke-Native {
	param([string]$Exe, [string[]]$Arguments)
	$out = & $Exe @Arguments
	if ($LASTEXITCODE -ne 0) { throw "$Exe $($Arguments -join ' ') failed (exit $LASTEXITCODE)" }
	return $out
}

$tagSha = git rev-parse --verify --quiet "$Tag^{commit}"
if (-not $tagSha) { throw "There is no tag $Tag here (git fetch --tags first)" }

# Final tags, oldest first, that are not newer than -Tag.
$finalTags = @(git tag --list 'v*' | Where-Object { $_ -match '^v\d+\.\d+\.\d+$' } |
	Sort-Object { [version]$_.Substring(1) })
$finalTags = @($finalTags | Where-Object { [version]$_.Substring(1) -le [version]$Tag.Substring(1) })

$repo = (Invoke-Native gh @('repo', 'view', '--json', 'nameWithOwner', '--jq', '.nameWithOwner')) | Select-Object -First 1

# Every PR (merged and open), with the issues its title or body links with a fix word.
$prJson = Invoke-Native gh @('pr', 'list', '--state', 'all', '--limit', '2000', '--json', 'number,title,body,state,mergeCommit,baseRefName')
$prs = @(($prJson -join "`n") | ConvertFrom-Json | ForEach-Object { $_ })  # unrolled: Windows PowerShell 5.1 hands back a JSON array as one object
$fixRegex = '(?i)\b(?:fix(?:es|ed)?|close[sd]?|resolve[sd]?|fix for)\s*:?\s+(?:' + [regex]::Escape($repo) + ')?#(\d+)'
$fixes = @{}   # issue number -> list of PRs
foreach ($pr in $prs) {
	if ($pr.state -eq 'CLOSED') { continue }   # closed unmerged: fixes nothing
	$text = "$($pr.title)`n$($pr.body)"
	$seen = @{}
	foreach ($m in [regex]::Matches($text, $fixRegex)) {
		$n = [int]$m.Groups[1].Value
		if ($seen.ContainsKey($n)) { continue }
		$seen[$n] = $true
		if (-not $fixes.ContainsKey($n)) { $fixes[$n] = New-Object System.Collections.ArrayList }
		[void]$fixes[$n].Add($pr)
	}
}

$issueJson = Invoke-Native gh @('issue', 'list', '--state', 'open', '--limit', '2000', '--json', 'number,title')
$issues = @(($issueJson -join "`n") | ConvertFrom-Json | ForEach-Object { $_ })

# The first final tag (up to -Tag) holding a commit, or '' when none does.
$tagCache = @{}
function Get-FirstFinalTag([string]$sha) {
	if ($tagCache.ContainsKey($sha)) { return $tagCache[$sha] }
	$first = ''
	git cat-file -e "$sha^{commit}" 2>$null
	if ($LASTEXITCODE -eq 0) {
		$holding = @(git tag --contains $sha)
		foreach ($t in $finalTags) {
			if ($holding -contains $t) { $first = $t; break }
		}
	}
	$tagCache[$sha] = $first
	return $first
}

$closed = @()
$skipped = @()
foreach ($issue in ($issues | Sort-Object number)) {
	$n = [int]$issue.number
	if (-not $fixes.ContainsKey($n)) { $skipped += "#$n no fix PR"; continue }
	$prList = @($fixes[$n])
	$open = @($prList | Where-Object { $_.state -eq 'OPEN' })
	if ($open.Count -gt 0) { $skipped += "#$n fix PR still open (#$($open[0].number))"; continue }
	$best = ''
	foreach ($pr in $prList) {
		if (-not $pr.mergeCommit -or -not $pr.mergeCommit.oid) { continue }
		$t = Get-FirstFinalTag $pr.mergeCommit.oid
		if ($t -and (-not $best -or [version]$t.Substring(1) -lt [version]$best.Substring(1))) { $best = $t }
	}
	if (-not $best) { $skipped += "#$n fix not in $Tag (PR #$($prList[0].number))"; continue }
	$closed += [pscustomobject]@{ Number = $n; Tag = $best; Pr = $prList[0].number }
}

$mode = 'DRY RUN'
if ($Apply) { $mode = 'APPLY' }
"$mode for $Tag ($repo)"
foreach ($c in $closed) {
	$version = $c.Tag.Substring(1)
	$comment = $CommentTemplate -f $version
	if ($Apply) {
		try {
			Invoke-Native gh @('issue', 'comment', "$($c.Number)", '--body', $comment) | Out-Null
			Invoke-Native gh @('issue', 'close', "$($c.Number)", '--reason', 'completed') | Out-Null
			"closed #$($c.Number): fixed in $version (PR #$($c.Pr))"
		} catch {
			Write-Warning "Could not close #$($c.Number): $($_.Exception.Message)"
		}
	} else {
		"would close #$($c.Number): fixed in $version (PR #$($c.Pr))"
	}
}
""
"Summary: $($closed.Count) to close, $($skipped.Count) skipped"
foreach ($reason in 'no fix PR', 'fix PR still open', "fix not in $Tag") {
	$these = @($skipped | Where-Object { $_ -like "*$reason*" })
	"  skipped, ${reason}: $($these.Count)"
	foreach ($s in $these) { "    $s" }
}
