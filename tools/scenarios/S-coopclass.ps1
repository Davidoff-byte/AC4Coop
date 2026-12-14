# S-coopclass (docs/v2/re/coop-classes.md live check): the S-anim rig twice on the same game copy, first a control with
# [Coop] CoopClasses=0, then with 1, then tools\coopclass_judge.py (C1-C3) over both. Each S-anim run also judges
# animation identity (C4: the ON run must not be worse than control). C5 (reload / hand-back) is not in this rig.
# The live-run flags (CoordGate, SaveFollow=0, SwapKeepsWorld, SwapHidePuppet, PuppetLook=3) are set on both runs.
#   tools\scenarios\S-coopclass.ps1 -Asi bin\v2\DevTools\AC4Coop.asi -Ini v2\AC4Coop.ini -GameDir D:\AC4-SDKRUN\game
param(
  [Parameter(Mandatory)][string]$Asi,
  [Parameter(Mandatory)][string]$Ini,
  [Parameter(Mandatory)][string]$GameDir,
  [int]$Minutes = 6,
  [string]$Out = $(Join-Path $env:TEMP 'scoopclass')
)
$ErrorActionPreference = 'Stop'
$here = Split-Path $MyInvocation.MyCommand.Path; $tools = Split-Path $here; $repo = Split-Path $tools
. (Join-Path $here 'old_defaults.ps1')
$live = @('Coop.CoordGate=1', 'Coop.SaveFollow=0', 'Coop.SwapKeepsWorld=1', 'Coop.SwapHidePuppet=1', 'Coop.PuppetLook=3')
$runs = @{}
foreach ($classes in 0, 1) {
  "===== run CoopClasses=$classes ====="
  $rigLog = "$Out$classes`_rig.log"
  $rig = Start-Process powershell -ArgumentList @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', "`"$(Join-Path $here 'foot_rig.ps1')`"", '-Repo', "`"$repo`"", '-Out', "`"$Out$classes`"", '-WalkSec', ([math]::Max(120, $Minutes * 60 - 280))) -RedirectStandardOutput $rigLog -WindowStyle Hidden -PassThru
  $set = Add-OldDefaults (@('Coop.Avatar=2', 'Coop.NavReplica=0', 'Coop.PuppetRetarget=10', 'Coop.PuppetSkinDiag=1', "Coop.CoopClasses=$classes") + $live)
  $link = & (Join-Path $here 'S-link.ps1') -Asi $Asi -Ini $Ini -Minutes $Minutes -GameDir $GameDir -Set $set
  if (-not $rig.WaitForExit(60000)) { $rig | Stop-Process -Force }
  $link | Select-Object -Last 6
  $m = $link | Select-String '^host (\d+) join (\d+)' | Select-Object -First 1
  if (-not $m) { "run $classes FAIL (no S-link roles)"; $runs[$classes] = $null; continue }
  $h = $m.Matches[0].Groups[1].Value; $j = $m.Matches[0].Groups[2].Value
  $la = Join-Path $GameDir "phase1_log_$h.txt"; $lb = Join-Path $GameDir "phase1_log_$j.txt"
  foreach ($pair in @(@($la, $lb), @($lb, $la))) {
    "--- anim identity owner $($pair[0]) viewer $($pair[1])"
    & py -3.14 (Join-Path $tools 'anim_identity.py') $pair[0] $pair[1] | Select-Object -Last 8
  }
  $runs[$classes] = [pscustomobject]@{ Host = $la; Join = $lb; Link = [bool]($link | Select-String '^S-link PASS') }
  "run $classes logs: host $la join $lb link=$($runs[$classes].Link)"
}
if (-not $runs[0] -or -not $runs[1]) { 'S-coopclass INVALID (a run did not start)'; return }
"===== judge ====="
& py -3.14 (Join-Path $tools 'coopclass_judge.py') --off $runs[0].Host $runs[0].Join --on $runs[1].Host $runs[1].Join
$rc = $LASTEXITCODE
$pass = $rc -eq 0 -and $runs[1].Link
"S-coopclass " + $(if ($pass) { 'PASS' } elseif ($rc -eq 2) { 'INVALID' } else { 'FAIL' }) + " (judge rc=$rc, link off=$($runs[0].Link) on=$($runs[1].Link))"
