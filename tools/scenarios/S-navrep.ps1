# S-navrep (movement SDK phase 4, docs/v2/design/nav-replica.md): S-foot's two-copy rig (the pilot walks the host on the
# Dry Tortuga fort dock; nobody needs to touch the games) with [Coop] NavReplica=1 PuppetNav=1 on both copies, then
# tools\navrep_judge.py on each log: the copy that watches the walked host is the one that must PASS; the other is
# reported. PASS iff S-link passes, at least one log judges PASS and none FAIL (INVALID = too little movement to judge).
#   tools\scenarios\S-navrep.ps1 -Asi bin\v2\DevTools\AC4Coop.asi -Ini v2\AC4Coop.ini -GameDir D:\AC4-MOVESDK\game [-Minutes 6]
param(
  [Parameter(Mandatory)][string]$Asi,
  [Parameter(Mandatory)][string]$Ini,
  [int]$Minutes = 6,
  [string]$Out = $(Join-Path $env:TEMP 'snavrep'),
  [string]$GameDir = $(if ($env:AC4_GAME_DIR) { $env:AC4_GAME_DIR } else { "D:\SteamLibrary\steamapps\common\Assassin's Creed IV Black Flag" })
)
$ErrorActionPreference = 'Stop'
$here = Split-Path $MyInvocation.MyCommand.Path; $tools = Split-Path $here; $repo = Split-Path $tools
. (Join-Path $here 'old_defaults.ps1')   # keys a run does not set keep their pre-2026-11-29 default
$rigLog = "$Out`_rig.log"
$rig = Start-Process powershell -ArgumentList @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', "`"$(Join-Path $here 'foot_rig.ps1')`"", '-Repo', "`"$repo`"", '-Out', "`"$Out`"", '-WalkSec', ([math]::Max(120, $Minutes * 60 - 280))) -RedirectStandardOutput $rigLog -WindowStyle Hidden -PassThru
$link = & (Join-Path $here 'S-link.ps1') -Asi $Asi -Ini $Ini -Minutes $Minutes -GameDir $GameDir -Set (Add-OldDefaults 'Coop.Avatar=2','Coop.NavReplica=1','Coop.PuppetNav=1')
if (-not $rig.WaitForExit(60000)) { $rig | Stop-Process -Force }
$link | Select-Object -Last 6
Get-Content $rigLog -ErrorAction SilentlyContinue
$m = $link | Select-String '^host (\d+) join (\d+)' | Select-Object -First 1
if (-not $m) { 'S-foot FAIL (no S-link roles)'; return }
$h = $m.Matches[0].Groups[1].Value; $j = $m.Matches[0].Groups[2].Value
$la = Join-Path $GameDir "phase1_log_$h.txt"; $lb = Join-Path $GameDir "phase1_log_$j.txt"
$verdicts = foreach ($p in @($la, $lb)) {
  $o = & py -3.14 (Join-Path $tools 'navrep_judge.py') $p; $rc = $LASTEXITCODE
  "--- $p"; $o
  [pscustomobject]@{ Log = $p; Rc = $rc }
}
$verdicts | Where-Object { $_ -is [string] }
$rcs = @($verdicts | Where-Object { $_ -isnot [string] } | ForEach-Object { $_.Rc })
$link2 = [bool]($link | Select-String '^S-link PASS')
# The viewer of the walked host judges 0 (PASS); the host's view of a standing guest is INVALID (too little movement) or PASS.
$pass = $link2 -and ($rcs -contains 0) -and -not ($rcs -contains 1)
"S-navrep " + $(if ($pass) { 'PASS' } else { 'FAIL' }) + " (link=$link2 judge rc=$($rcs -join ','))"
