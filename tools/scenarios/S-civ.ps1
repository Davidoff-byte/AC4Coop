# S-civ ([Coop] CivilianRelay / AnimalRelay: the host's civilians, and with -Animals its animals, are driven on the guest's
# own bodies; the guest's spare civilians near the host are hidden). Runs S-link with the shipped defaults plus
# Coop.CivilianRelay=1 Log.CivCensus=1 Coop.CivHideSurplus=<Arm> from the Havana boot save; both players stay at the save's
# spawn, which is in the town crowd. Pre-registered 2026-12-13, before the first run (docs/v2/design/civilian-relay.md s6):
#   V P1 P2 X D   tools\civ_judge.py on the two logs (its header has the thresholds); V False -> INVALID
#   C             0 crash contexts from either copy
#   L             S-link PASS (with the L6 reload exception, tools\link_l6_reload.py)
#  Arm 0 (CivHideSurplus=0) is the negative control for X and must read X False (the guest's own crowd stays visible, so
#  the extras check can see it); P1 P2 D still apply to it. The hiding is credited only if arm 1 PASSes and arm 0 reads
#  CONTROL OK. The relay itself (P1 P2 D) is credited by arm 1 alone.
#  Amendment 1 (2026-12-13, before its first run): arm 0 on c7a162e read CONTROL BLIND (host 11 civilians, coverage 1.0:
#  every guest crowd body near the host was taken, none left over). Both arms now run with Coop.CivMax=6 (-CivMax), below
#  the crowd, so the guest keeps unpaired bodies near the host; arm 1 adds check H (civ_judge.py: median hidden >= 1).
#  V (host ours >= 5) still applies. If arm 0 still reads CONTROL BLIND at CivMax=6, the hiding stays unproven at this spot.
#   tools\scenarios\S-civ.ps1 -Asi bin\v2\Release\AC4Coop.asi -Ini v2\AC4Coop.ini -SaveFrom <Havana save> -Arm 1 [-Animals]
param(
  [Parameter(Mandatory)][string]$Asi,
  [Parameter(Mandatory)][string]$Ini,
  [Parameter(Mandatory)][string]$SaveFrom,
  [Parameter(Mandatory)][ValidateSet(0, 1)][int]$Arm,
  [switch]$Animals,
  [int]$CivMax = 6,
  [int]$Minutes = 6,
  [string[]]$Extra = @(),
  [string]$GameDir = $(if ($env:AC4_GAME_DIR) { $env:AC4_GAME_DIR } else { "D:\SteamLibrary\steamapps\common\Assassin's Creed IV Black Flag" })
)
$ErrorActionPreference = 'Stop'
$here = Split-Path $MyInvocation.MyCommand.Path; $tools = Split-Path $here
$set = @('Pilot.KeepFocus=1', 'Coop.Guards=2', 'Coop.CivilianRelay=1', "Coop.CivHideSurplus=$Arm", 'Log.CivCensus=1', "Coop.CivMax=$CivMax", "Coop.AnimalRelay=$(if ($Animals) { 1 } else { 0 })") + $Extra
$link = & (Join-Path $here 'S-link.ps1') -Asi $Asi -Ini $Ini -Minutes $Minutes -GameDir $GameDir -SaveFrom $SaveFrom -Set ([string[]]$set)
$link | Select-Object -Last 6
$m = $link | Select-String '^host (\d+) join (\d+)' | Select-Object -First 1
if (-not $m) { 'S-civ FAIL (no S-link roles)'; return }
$hp = $m.Matches[0].Groups[1].Value; $gp = $m.Matches[0].Groups[2].Value
$lh = Join-Path $GameDir "phase1_log_$hp.txt"; $lj = Join-Path $GameDir "phase1_log_$gp.txt"
$r = [ordered]@{ L = [bool]($link | Select-String '^S-link PASS') }
$ll = "$($link | Select-String '^S-link L: ' | Select-Object -Last 1)"
if (-not $r.L -and $ll -match 'L6=False' -and $ll -notmatch 'L[1-5]=False') {
  $l6r = @(& py -3.14 (Join-Path $tools 'link_l6_reload.py') $lh $lj); $l6r
  $r.L = "$($l6r | Select-Object -Last 1)" -match '^L6R=True'
}
$crash = @(Get-ChildItem $GameDir -Filter "AC4Coop_crashctx_*" -ErrorAction SilentlyContinue | Where-Object { $_.Name -match "_($hp|$gp)_" })
$r.C = $crash.Count -eq 0
$jargs = @((Join-Path $tools 'civ_judge.py'), $lh, $lj); if ($Arm -eq 0) { $jargs += '--control' }
$j = @(& py -3.14 @jargs); $j
$jv = "$($j | Select-Object -Last 1)"
$checks = "$($j | Where-Object { $_ -like 'checks: *' })"
"S-civ arm $Arm$(if ($Animals) { ' (animals)' }) L: L=$($r.L) C=$($r.C) $checks"
if (-not $r.L -or -not $r.C) { "S-civ arm $Arm FAIL (link or crash)"; return }
if ($jv -eq 'VERDICT=INVALID') { "S-civ arm $Arm INVALID (the host named under 5 civilians: no crowd at the spawn)"; return }
if ($Arm -eq 0) {
  $relay = $checks -match 'P1=True' -and $checks -match 'P2=True' -and $checks -match 'D=True'
  "S-civ arm 0 " + $(if ($jv -eq 'VERDICT=CONTROL OK') { 'CONTROL OK (X False)' } else { 'CONTROL BLIND (X True with hiding off: the check cannot tell the flag)' }) + " relay P1/P2/D $(if ($relay) { 'True' } else { 'False' })"
} else {
  "S-civ arm 1 " + $(if ($jv -eq 'VERDICT=PASS') { 'PASS' } else { 'FAIL' })
}
