# S-smoke ([Coop] SmokeSync, the owner's bug 5: our smoke bombs on the partner's copy too, and the guards there dazed).
# Runs S-link with the shipped defaults plus Coop.SmokeSync=<Arm> from the Havana boot save beside smoke_rig.ps1 (both
# players at a soldier group; 3 rounds of a guest throw then a host throw at a soldier both copies have), then judges
# with tools\smoke_judge.py. Pre-registered 2026-12-09, before the first run:
#   V    each copy logs >= 3 sent throws in phase T; else INVALID
#   SM1  every throw replayed on the other copy (same point within 0.1 m, within 1.0 s, a non-null smoke)
#   SM2  >= 2 of the guest's 3 throws followed within 3 s (amendment 2 of smoke-2026-12-09.md; was 6 s) by a daze of a host-owned guard on the host
#   C    0 crash contexts from either copy
#   L    S-link PASS (with the L6 reload exception, tools\link_l6_reload.py)
#  Arm 0 (SmokeSync=0) is the negative control and must FAIL SM2 (no smoke on the host, no daze there); V and SM1 do not
#  apply to arm 0 (it sends nothing). SmokeSync is credited only if arm 1 PASSes and arm 0 fails SM2.
#  Amendment 3 (smoke-2026-12-09.md, before run 4): both arms set Coop.OwnNear=0 and Coop.OwnCombat=0, so the host keeps
#  the group (SM2 is about host-owned guards; a near or engagement claim moved 00000016 to the guest in one run), and
#  Dev.SmokeWatch=1, so arm 0 logs the guest's throws ('sent 0') and the host's dazes. Arm 0 needs >= 3 guest throws
#  seen (judge T), else the control is INVALID.
#   tools\scenarios\S-smoke.ps1 -Asi bin\v2\DevTools\AC4Coop.asi -Ini v2\AC4Coop.ini -SaveFrom <Havana save> -Arm 1
param(
  [Parameter(Mandatory)][string]$Asi,
  [Parameter(Mandatory)][string]$Ini,
  [Parameter(Mandatory)][string]$SaveFrom,
  [Parameter(Mandatory)][ValidateSet(0, 1)][int]$Arm,
  [int]$Minutes = 6,
  [string[]]$Extra = @(),
  [string]$Out = $(Join-Path $env:TEMP 'ssmoke'),
  [string]$GameDir = $(if ($env:AC4_GAME_DIR) { $env:AC4_GAME_DIR } else { "D:\SteamLibrary\steamapps\common\Assassin's Creed IV Black Flag" })
)
$ErrorActionPreference = 'Stop'
$here = Split-Path $MyInvocation.MyCommand.Path; $tools = Split-Path $here; $repo = Split-Path $tools
$rigLog = "$Out`_rig.log"
$rig = Start-Process powershell -ArgumentList @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', "`"$(Join-Path $here 'smoke_rig.ps1')`"", '-Repo', "`"$repo`"") -RedirectStandardOutput $rigLog -WindowStyle Hidden -PassThru
$link = & (Join-Path $here 'S-link.ps1') -Asi $Asi -Ini $Ini -Minutes $Minutes -GameDir $GameDir -SaveFrom $SaveFrom -Set ([string[]](@('Pilot.KeepFocus=1', "Coop.SmokeSync=$Arm", 'Coop.OwnNear=0', 'Coop.OwnCombat=0', 'Dev.SmokeWatch=1') + $Extra))
if (-not $rig.WaitForExit(60000)) { $rig | Stop-Process -Force }
$link | Select-Object -Last 6
$rigOut = @(Get-Content $rigLog -ErrorAction SilentlyContinue); $rigOut
$m = $link | Select-String '^host (\d+) join (\d+)' | Select-Object -First 1
if (-not $m) { 'S-smoke FAIL (no S-link roles)'; return }
$hp = $m.Matches[0].Groups[1].Value; $gp = $m.Matches[0].Groups[2].Value
$lh = Join-Path $GameDir "phase1_log_$hp.txt"; $lj = Join-Path $GameDir "phase1_log_$gp.txt"
$k = [regex]::Match("$($rigOut | Where-Object { $_ -like 'phase T at*' })", 'guestLogLine (\d+) hostLogLine (\d+)')
if (-not $k.Success) { 'S-smoke INVALID (the rig did not reach the throw phase)'; return }
$j = @(& py -3.14 (Join-Path $tools 'smoke_judge.py') $lh $lj $k.Groups[2].Value $k.Groups[1].Value)
$j
$jl = "$($j | Select-Object -Last 1)"
function Flag($n) { [regex]::Match($jl, "\b$n=(\w+)").Groups[1].Value -eq 'True' }
$r = [ordered]@{ L = [bool]($link | Select-String '^S-link PASS') }
$ll = "$($link | Select-String '^S-link L: ' | Select-Object -Last 1)"
if (-not $r.L -and $ll -match 'L6=False' -and $ll -notmatch 'L[1-5]=False') {
  $l6r = @(& py -3.14 (Join-Path $tools 'link_l6_reload.py') $lh $lj); $l6r
  $r.L = "$($l6r | Select-Object -Last 1)" -match '^L6R=True'
}
$crash = @(Get-ChildItem $GameDir -Filter "AC4Coop_crashctx_*" -ErrorAction SilentlyContinue | Where-Object { $_.Name -match "_($hp|$gp)_" })
$r.C = $crash.Count -eq 0
foreach ($n in 'V', 'SM1', 'SM2') { $r[$n] = Flag $n }
"S-smoke arm $Arm L: " + (($r.GetEnumerator() | ForEach-Object { "$($_.Key)=$($_.Value)" }) -join ' ')
if ($Arm -eq 0) {
  $t = [int][regex]::Match($jl, '\bT=(\d+)').Groups[1].Value
  "S-smoke arm 0 " + $(if (-not $r.L -or -not $r.C) { 'FAIL (link or crash)' } elseif ($t -lt 3) { "CONTROL INVALID (guest throws seen $t < 3: no watch)" } elseif ($r.SM2) { 'CONTROL SAW A DAZE (the check cannot tell the flag)' } else { 'CONTROL OK (SM2 False)' })
} else {
  $verdict = if (-not $r.L -or -not $r.C) { 'FAIL' } elseif (-not $r.V) { 'INVALID (fewer than 3 throws a copy)' } elseif ($r.Values -contains $false) { 'FAIL' } else { 'PASS' }
  "S-smoke arm 1 " + $verdict
}
