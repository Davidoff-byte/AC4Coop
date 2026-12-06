# S-aim (2026-12-06): [Coop] PuppetOverlay (the owner's bugs 2 and 7: the partner stuck aiming at the sky; sheathe / draw
# / aim not shown) and PuppetBlendLerp (pistol aim accuracy). S-link from the Havana boot save with the shipped defaults,
# [Log] Ctl=1, Coop.PuppetOverlay=-Overlay, Coop.PuppetBlendLerp=-Lerp, beside aim_rig.ps1 (the guest holds -Inputs with the
# right stick sweeping, then idles). Judged by tools\aim_judge.py; the checks and bars are pre-registered in
# docs/v2/evidence/flags-2026-12-06.md. -Probe only prints, per hold / idle window, the guest's overlay aliases (which
# input raises one); it has no verdict.
#   tools\scenarios\S-aim.ps1 -Asi bin\v2\DevTools\AC4Coop.asi -Ini v2\AC4Coop.ini -SaveFrom <Havana save> -Overlay 1 -Lerp 0
param(
  [Parameter(Mandatory)][string]$Asi,
  [Parameter(Mandatory)][string]$Ini,
  [Parameter(Mandatory)][string]$SaveFrom,
  [int]$Overlay = 1,
  [int]$Lerp = 0,
  [string[]]$Inputs = @('Y'),
  [int]$Reps = 6,
  [switch]$Probe,
  [int]$Minutes = 6,
  [string]$Out = $(Join-Path $env:TEMP 'saim'),
  [string]$GameDir = $(if ($env:AC4_GAME_DIR) { $env:AC4_GAME_DIR } else { "D:\SteamLibrary\steamapps\common\Assassin's Creed IV Black Flag" })
)
$ErrorActionPreference = 'Stop'
$runStart = Get-Date
$here = Split-Path $MyInvocation.MyCommand.Path; $tools = Split-Path $here; $repo = Split-Path $tools
$rigLog = "$Out`_rig.log"
$rig = Start-Process powershell -ArgumentList @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', "`"$(Join-Path $here 'aim_rig.ps1')`"", '-Repo', "`"$repo`"", '-Inputs', ($Inputs -join ','), '-Reps', $Reps) -RedirectStandardOutput $rigLog -WindowStyle Hidden -PassThru
$set = @('Log.Ctl=1', "Coop.PuppetOverlay=$Overlay", "Coop.PuppetBlendLerp=$Lerp", 'Pilot.KeepFocus=1')
try { $link = & (Join-Path $here 'S-link.ps1') -Asi $Asi -Ini $Ini -Minutes $Minutes -GameDir $GameDir -SaveFrom $SaveFrom -Set $set } catch { if ($rig -and -not $rig.HasExited) { $rig | Stop-Process -Force }; throw }
if (-not $rig.WaitForExit(60000)) { $rig | Stop-Process -Force }
$link | Select-Object -Last 6
$rigOut = @(Get-Content $rigLog -ErrorAction SilentlyContinue); $rigOut
$m = $link | Select-String '^host (\d+) join (\d+)' | Select-Object -First 1
if (-not $m) { 'S-aim FAIL (no S-link roles)'; return }
$hid = $m.Matches[0].Groups[1].Value; $gid = $m.Matches[0].Groups[2].Value
$lh = Join-Path $GameDir "phase1_log_$hid.txt"; $lj = Join-Path $GameDir "phase1_log_$gid.txt"
$crash = @(Get-ChildItem $GameDir -Filter 'AC4Coop_crashctx_*.txt' -ErrorAction SilentlyContinue | Where-Object { $_.Name -like "AC4Coop_crashctx_$hid`_*" -or $_.Name -like "AC4Coop_crashctx_$gid`_*" } | Where-Object LastWriteTime -ge $runStart).Count
if ($Probe) { & py -3.14 (Join-Path $tools 'aim_judge.py') probe $lj $rigLog; "S-aim probe done (crash contexts $crash)"; return }
$r = [ordered]@{ L = [bool]($link | Select-String '^S-link PASS') }
$ll = "$($link | Select-String '^S-link L: ' | Select-Object -Last 1)"
if (-not $r.L -and $ll -match 'L6=False' -and $ll -notmatch 'L[1-5]=False') {
  $l6r = @(& py -3.14 (Join-Path $tools 'link_l6_reload.py') $lh $lj); $l6r
  $r.L = "$($l6r | Select-Object -Last 1)" -match '^L6R=True'
}
$r.C = $crash -eq 0
$gpeer = '1'   # two copies: the host is peer 0, the guest peer 1
$j = @(& py -3.14 (Join-Path $tools 'aim_judge.py') test $lh $lj $gpeer); $j
$jl = "$($j | Select-Object -Last 1)"
# amendment 1 (before run 2): V2 and OV2 judged; OV1 reported only
"OV1 (reported since amendment 1): $([regex]::Match($jl, '\bOV1=(\w+)').Groups[1].Value)"
foreach ($n in 'V', 'V2', 'OV2') { $r[$n] = [regex]::Match($jl, "\b$n=(\w+)").Groups[1].Value -eq 'True' }
"S-aim L: " + (($r.GetEnumerator() | ForEach-Object { "$($_.Key)=$($_.Value)" }) -join ' ') + " (crash contexts $crash; Overlay $Overlay Lerp $Lerp)"
$verdict = if (-not $r.C) { 'FAIL' } elseif (-not $r.V -or -not $r.V2) { 'INVALID (no overlay raised)' } elseif ($r.Values -contains $false) { 'FAIL' } else { 'PASS' }
"S-aim " + $verdict
