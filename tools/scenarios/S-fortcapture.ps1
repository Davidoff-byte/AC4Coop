# S-fortcapture ([Coop] FortCapture: a naval fort captured on one copy is captured on the other). Pre-registered
# 2026-12-01, before its first run. S-link with Coop.PeerShip=1, Coop.ShipReplaySettleMs=15000, Coop.Forts=1,
# Coop.FortCapture=1, Dev.FortTestHitSec=1 and the default guard / kill sync, from the Havana boot save, beside
# fortcapture_rig.ps1: both Jackdaws parked 700 m north of the fort at (-6452.6, 797.0) (docs/v2/design/forts.md s4),
# the towers felled by the host's dev hits (replayed on the guest), then the host goes ashore at the fort's centre and
# kills every character within 130 m (pilot lifehit; the fort's commander is identified only in the game's data, so all
# of them), then 150 s observed.
# Judged with tools\fortcapture_judge.py (K = the land phase, F = the end; "friendly" = sub_1B84CC0 on the fort's
# FortTowerManager, the engine's own test that its towers spare the player):
#   K0  precondition: the towers fell on both copies before K (census destroyed 1)
#   K1  the host's fort turned friendly in K..F (the land capture happened there)
#   K2  the guest's fort is friendly within 30 s of the host's
#   K3  the guest logged the outcome of the host's capture message (its own chain or the sync applied it)
#   C0  control: the guest's fort stays hostile (friendly 0) from K until the host's capture (>= 1 sample)
#   C   0 crash contexts;  L  S-link PASS with the L6 reload exception
# Verdict: PASS iff K0-K3, C0, C, L; INVALID (not a test of the sync) if K0 or K1 fails (the rig did not fell the towers
# or did not capture the fort on the host: the data chain wanted something the rig did not do).
# Reported, not judged: every ActionFortTowerManager::Execute on each copy, which path made the guest friendly, the
# kills, the HUD of each copy after F (frames %TEMP%\sfortcapture_host|guest.png, after the measured phase).
#   Run 1 (3e9602c build 2C9DC791): FAIL on C (3 crash contexts) and K1-K3 (no capture); K0 held (the host's watch
#   logged the fort leaving the world, dist 711). The land phase never reached the fort: pilot ground at z 60 +-3 m found
#   no ground (the fort's centre is at z 32.8), the fallback teleport onto a tower spot was followed 10 s later by a
#   world reload (Edward back at Dry Tortuga), round 1 "killed" the host's own crew (Pirate) by our ship, and three of
#   those queued test kills ran on bodies the reload freed (crash contexts at eip 0x006F5F88 from the pilot's command
#   runner, the copy alive); round 2 killed 25 NPCs at Dry Tortuga. The fort icons logged two kinds: settings 0F5EAD98 /
#   flags 23081009 (Dry Tortuga, (2577, 348)) and 0F5EADAC / 23081809 (the hostile ones, ours included).
#   Amendment 1 (before run 2; bars unchanged): the ground probe searches z 0..80 at the centre, then at each tower's
#   spot; kills skip Pirate / NavalNPC (our crew) and stay within 80 m of Edward; no kill after a world reload.
#   tools\scenarios\S-fortcapture.ps1 -Asi ... -Ini v2\AC4Coop.ini -SaveFrom <Havana save>
param(
  [Parameter(Mandatory)][string]$Asi,
  [Parameter(Mandatory)][string]$Ini,
  [Parameter(Mandatory)][string]$SaveFrom,
  [int]$Minutes = 26,
  [double]$ParkX = -6524, [double]$ParkY = 1471, [double]$FortX = -6452.6, [double]$FortY = 797.0,
  [string]$Out = $(Join-Path $env:TEMP 'sfortcapture'),
  [string]$GameDir = $(if ($env:AC4_GAME_DIR) { $env:AC4_GAME_DIR } else { "D:\SteamLibrary\steamapps\common\Assassin's Creed IV Black Flag" })
)
$ErrorActionPreference = 'Stop'
$runStart = Get-Date
$here = Split-Path $MyInvocation.MyCommand.Path; $tools = Split-Path $here; $repo = Split-Path $tools
$rigLog = "$Out`_rig.log"
$rig = Start-Process powershell -ArgumentList @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', "`"$(Join-Path $here 'fortcapture_rig.ps1')`"", '-Repo', "`"$repo`"", '-LockTag', "`"$Asi`"",
  '-ParkX', "$ParkX", '-ParkY', "$ParkY", '-FortX', "$FortX", '-FortY', "$FortY") -RedirectStandardOutput $rigLog -WindowStyle Hidden -PassThru
$set = @('Coop.PeerShip=1', 'Coop.ShipReplaySettleMs=15000', 'Coop.Forts=1', 'Coop.FortCapture=1', 'Dev.FortTestHitSec=1', 'Pilot.KeepFocus=1')
try { $link = & (Join-Path $here 'S-link.ps1') -Asi $Asi -Ini $Ini -Minutes $Minutes -GameDir $GameDir -SaveFrom $SaveFrom -Set $set }
catch { if (-not $rig.HasExited) { $rig | Stop-Process -Force }; "$('S-fortcapture') INVALID (S-link threw: $_)"; return }   # never leave the rig waiting
if (-not $rig.WaitForExit(60000)) { $rig | Stop-Process -Force }
$link | Select-Object -Last 6
$rigOut = @(Get-Content $rigLog -ErrorAction SilentlyContinue); $rigOut
$m = $link | Select-String '^host (\d+) join (\d+)' | Select-Object -First 1
if (-not $m) { 'S-fortcapture FAIL (no S-link roles)'; return }
$hid = $m.Matches[0].Groups[1].Value; $gid = $m.Matches[0].Groups[2].Value
$lh = Join-Path $GameDir "phase1_log_$hid.txt"; $lj = Join-Path $GameDir "phase1_log_$gid.txt"
Select-String -Path $lh, $lj -Pattern '\[Fort\] (on|capture on)' | ForEach-Object { "$(Split-Path $_.Path -Leaf): $($_.Line)" }
$crash = @(Get-ChildItem $GameDir -Filter 'AC4Coop_crashctx_*.txt' -ErrorAction SilentlyContinue | Where-Object { $_.Name -like "AC4Coop_crashctx_$hid`_*" -or $_.Name -like "AC4Coop_crashctx_$gid`_*" } | Where-Object LastWriteTime -ge $runStart).Count
function PhaseLines($name) { [regex]::Match("$($rigOut | Where-Object { $_ -like "phase $name at*" })", 'guestLogLine (\d+) hostLogLine (\d+)') }
$k = PhaseLines 'K'; $f = PhaseLines 'F'
$r = [ordered]@{ L = [bool]($link | Select-String '^S-link PASS') }
$ll = "$($link | Select-String '^S-link L: ' | Select-Object -Last 1)"
if (-not $r.L -and $ll -match 'L6=False' -and $ll -notmatch 'L[1-5]=False') {
  $l6r = @(& py -3.14 (Join-Path $tools 'link_l6_reload.py') $lh $lj); $l6r
  $r.L = "$($l6r | Select-Object -Last 1)" -match '^L6R=True'
}
$r.C = $crash -eq 0
if (-not $k.Success -or -not $f.Success) {
  "S-fortcapture L: " + (($r.GetEnumerator() | ForEach-Object { "$($_.Key)=$($_.Value)" }) -join ' ') + " (crash contexts $crash)"
  if (-not $r.C) { 'S-fortcapture FAIL (crash context)' } else { 'S-fortcapture INVALID (the rig did not reach phases K and F)' }
  return
}
$j = @(& py -3.14 (Join-Path $tools 'fortcapture_judge.py') $lh $lj $k.Groups[2].Value $f.Groups[2].Value $k.Groups[1].Value $f.Groups[1].Value)
$j
$jl = "$($j | Select-Object -Last 1)"
foreach ($n in 'K0', 'K1', 'K2', 'K3', 'C0') { $r[$n] = [regex]::Match($jl, "\b$n=(\w+)").Groups[1].Value -eq 'True' }
"S-fortcapture L: " + (($r.GetEnumerator() | ForEach-Object { "$($_.Key)=$($_.Value)" }) -join ' ') + " (crash contexts $crash)"
$falses = @($r.Values | Where-Object { $_ -is [bool] -and -not $_ }).Count
$verdict = if (-not $r.C) { 'FAIL' } elseif (-not $r.K0 -or -not $r.K1) { 'INVALID (the towers did not fall or the host did not capture)' } elseif ($falses) { 'FAIL' } else { 'PASS' }
"S-fortcapture " + $verdict
