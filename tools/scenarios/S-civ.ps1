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
#  Amendment 2 (2026-12-13, before its first run): the -Animals run civhide-arm2 (0ecd7e0) named 0 animals on both copies
#  all run (no '[Civ] animal' line, '(animals 0)' in every [Stats] civ line), so the lane never ran. With -Animals,
#  tools\scenarios\animal_rig.ps1 now teleports both players beside the nearest role-19 entity of the host's world (from
#  its '[Stats] animal world' line) and civ_judge.py runs with --animals: VA (host named >= 2 animals) replaces V, H is not
#  applied. "animal_rig: NONE" -> INVALID (no animal loaded, or only in the sea). The '[Stats] animal' line also says where
#  the scan drops animals (inRange comps skel bhv ai named), for a FAIL or INVALID.
#  Amendment 3 (2026-12-13, before its first run): civ-animals2 (44258b1) had one role-19 entity near the spawn; it was
#  named and paired but never taken. civ_judge.py --animals now needs >= 1 animal NetId (VA) and scores P1 / P2 on animal
#  NetIds only (justification in its header); 'animal <id>: owner path' lines mark a static animal.
#  Amendment 4 (2026-12-13, before its first run): krys's live session showed the CivMax cap makes the guest hide the host's
#  unnamed civilians (they vanished in view). CivHideSurplus is off by default and never hides at the cap; -CivMax is back
#  to the shipped 96 and CivRadiusM is the shipped 400 (not set here). civ_judge.py: X and H are info only; the verdict is
#  V (VA) P1 P2 D. Arm 1 = CivHideSurplus=1 (the conservative hiding must not break P1-D), arm 0 = 0 (the shipped default).
#   tools\scenarios\S-civ.ps1 -Asi bin\v2\Release\AC4Coop.asi -Ini v2\AC4Coop.ini -SaveFrom <Havana save> -Arm 1 [-Animals]
param(
  [Parameter(Mandatory)][string]$Asi,
  [Parameter(Mandatory)][string]$Ini,
  [Parameter(Mandatory)][string]$SaveFrom,
  [Parameter(Mandatory)][ValidateSet(0, 1)][int]$Arm,
  [switch]$Animals,
  [int]$CivMax = 96,
  [int]$Minutes = 6,
  [string[]]$Extra = @(),
  [string]$GameDir = $(if ($env:AC4_GAME_DIR) { $env:AC4_GAME_DIR } else { "D:\SteamLibrary\steamapps\common\Assassin's Creed IV Black Flag" })
)
$ErrorActionPreference = 'Stop'
$here = Split-Path $MyInvocation.MyCommand.Path; $tools = Split-Path $here
$set = @('Pilot.KeepFocus=1', 'Coop.Guards=2', 'Coop.CivilianRelay=1', "Coop.CivHideSurplus=$Arm", 'Log.CivCensus=1', "Coop.CivMax=$CivMax", "Coop.AnimalRelay=$(if ($Animals) { 1 } else { 0 })") + $Extra
$rigLog = Join-Path $env:TEMP 'sciv_animal_rig.log'
if ($Animals) { $rig = Start-Process powershell -ArgumentList @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', "`"$(Join-Path $here 'animal_rig.ps1')`"", '-Repo', "`"$(Split-Path $tools)`"") -RedirectStandardOutput $rigLog -WindowStyle Hidden -PassThru }
$link = & (Join-Path $here 'S-link.ps1') -Asi $Asi -Ini $Ini -Minutes $Minutes -GameDir $GameDir -SaveFrom $SaveFrom -Set ([string[]]$set)
if ($Animals) { if (-not $rig.WaitForExit(60000)) { $rig | Stop-Process -Force } }
$link | Select-Object -Last 6
$rigLine = if ($Animals) { "$(Get-Content $rigLog -ErrorAction SilentlyContinue | Where-Object { $_ -like 'animal_rig:*' } | Select-Object -Last 1)" } else { '' }
if ($Animals) { $rigLine }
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
$jargs = @((Join-Path $tools 'civ_judge.py'), $lh, $lj); if ($Animals) { $jargs += '--animals' }
$j = @(& py -3.14 @jargs); $j
$hl = Get-Content $lh -ErrorAction SilentlyContinue
"host: $(($hl | Select-String '\[Stats\] animal world' | Select-Object -Last 1).Line)"
"guest: $((Get-Content $lj -ErrorAction SilentlyContinue | Select-String '\[Stats\] animal world' | Select-Object -Last 1).Line)"

$jv = "$($j | Select-Object -Last 1)"
$checks = "$($j | Where-Object { $_ -like 'checks: *' })"
"S-civ arm $Arm$(if ($Animals) { ' (animals)' }) L: L=$($r.L) C=$($r.C) $checks"
if (-not $r.L -or -not $r.C) { "S-civ arm $Arm FAIL (link or crash)"; return }
if ($Animals -and $rigLine -notlike '*teleported*') { "S-civ arm $Arm INVALID (animal_rig did not place the players: $rigLine)"; return }
if ($jv -eq 'VERDICT=INVALID') { "S-civ arm $Arm INVALID ($(if ($Animals) { 'the host named no animal' } else { 'the host named under 5 civilians: no crowd at the spawn' }))"; return }
"S-civ arm $Arm " + $(if ($jv -eq 'VERDICT=PASS') { 'PASS' } else { 'FAIL' })   # amendment 4: both arms judged on V/VA P1 P2 D
