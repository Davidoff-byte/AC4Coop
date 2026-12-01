# S-sea-pvp (owner 2026-11-30: "keep collision, and add the shooting idea if we can damage each other"). Pre-registered
# 2026-12-01, before its first run. S-link with the S-sea-aboard config plus Coop.PvpShips=1 and Dev.PvpTestHitSec=20, from
# the Havana boot save, beside sea_aboard_rig.ps1 -Pvp: both copies to sea, 60 s, then S (240 s) with no inputs (both at
# their helms, no sail change, no turn), then the rig's F travels. The host's mod sends a test hit every 20 s
# (Dev.PvpTestHitSec). Judged with tools\pvp_judge.py over S:
#   V    both copies at sea (the rig's "at sea host|guest: yes")
#   PV1  relay: >= 90 % of the host's test hits (>= 5) are applied on the guest ("[Pvp] hit applied ... ok 1") within 2 s
#        (host time): the engine's own ShipDamageEvent queued on the guest's own Jackdaw, the host's ghost as attacker
#   PV2  damage: the guest's own hull drops within 3 s after >= 50 % of the applied hits (>= 5 checked), and is lower at the
#        end of S than at its start (its own gates, armour and HUD decide how much)
#   PV3  mirror: on the host, the ghost's hull is within 1 % of the guest's max hull of the guest's own hull at
#        t - PeerShipDelayMs on >= 90 % of >= 20 track pairs
#   C    0 crash contexts;  L  S-link PASS with the L6 reload exception
#   Reported, not judged: real cannon fire (the rig fires nothing: which button fires at the wheel is not verified; the
#   owner's manual test covers it), the ghost-target damage events suppressed on each copy, captured/relayed real hits.
#   Amendment 1 (2026-12-01, before run 1; checks unchanged): the test hit's payload. Committed cf54875 sent ammo 0,
#   collided 1, no override; the handler then takes the base damage from the attacker entity's weapon lookups
#   (0x1229775..0x122982B), unverified for a ghost Jackdaw. Now the engine's own override pattern (sub_1228720
#   0x1228A86..0x1228AE6): +0x154 1, +0x40 = 3 % of the guest's streamed max hull, +0x50 12, +0x4C 7, +0x58 -1, +0x54 1.0.
#   tools\scenarios\S-sea-pvp.ps1 -Asi bin\v2\DevTools\AC4Coop.asi -Ini v2\AC4Coop.ini -SaveFrom <Havana save>
param(
  [Parameter(Mandatory)][string]$Asi,
  [Parameter(Mandatory)][string]$Ini,
  [Parameter(Mandatory)][string]$SaveFrom,
  [int]$Minutes = 14,
  [string]$Out = $(Join-Path $env:TEMP 'sseapvp'),
  [string]$GameDir = $(if ($env:AC4_GAME_DIR) { $env:AC4_GAME_DIR } else { "D:\SteamLibrary\steamapps\common\Assassin's Creed IV Black Flag" })
)
$ErrorActionPreference = 'Stop'
$runStart = Get-Date   # crash contexts count only when written during this run (pids are reused; S-boot B5 does the same)
$here = Split-Path $MyInvocation.MyCommand.Path; $tools = Split-Path $here; $repo = Split-Path $tools
$rigLog = "$Out`_rig.log"
$rig = Start-Process powershell -ArgumentList @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', "`"$(Join-Path $here 'sea_aboard_rig.ps1')`"", '-Repo', "`"$repo`"", '-SoakSec', '240', '-Pvp') -RedirectStandardOutput $rigLog -WindowStyle Hidden -PassThru
$set = @('Coop.PeerShip=1', 'Coop.PeerShipDeck=1', 'Coop.PeerShipWater=1', 'Coop.PeerShipSails=1', 'Coop.ShipReplaySettleMs=15000',
         'Coop.PvpShips=1', 'Dev.PvpTestHitSec=20', 'Pilot.KeepFocus=1')
$link = & (Join-Path $here 'S-link.ps1') -Asi $Asi -Ini $Ini -Minutes $Minutes -GameDir $GameDir -SaveFrom $SaveFrom -Set $set
if (-not $rig.WaitForExit(60000)) { $rig | Stop-Process -Force }
$link | Select-Object -Last 6
$rigOut = @(Get-Content $rigLog -ErrorAction SilentlyContinue); $rigOut
$m = $link | Select-String '^host (\d+) join (\d+)' | Select-Object -First 1
if (-not $m) { 'S-sea-pvp FAIL (no S-link roles)'; return }
$hid = $m.Matches[0].Groups[1].Value; $gid = $m.Matches[0].Groups[2].Value
$lh = Join-Path $GameDir "phase1_log_$hid.txt"; $lj = Join-Path $GameDir "phase1_log_$gid.txt"
Select-String -Path $lh, $lj -Pattern '\[Pvp\] (on|ship damage)' | ForEach-Object { "$(Split-Path $_.Path -Leaf): $($_.Line)" }
$crash = @(Get-ChildItem $GameDir -Filter 'AC4Coop_crashctx_*.txt' -ErrorAction SilentlyContinue | Where-Object { $_.Name -like "AC4Coop_crashctx_$hid`_*" -or $_.Name -like "AC4Coop_crashctx_$gid`_*" } | Where-Object LastWriteTime -ge $runStart).Count
function PhaseLines($name) { [regex]::Match("$($rigOut | Where-Object { $_ -like "phase $name at*" })", 'guestLogLine (\d+) hostLogLine (\d+)') }
$s = PhaseLines 'S'; $f = PhaseLines 'F'
$r = [ordered]@{ L = [bool]($link | Select-String '^S-link PASS') }
$ll = "$($link | Select-String '^S-link L: ' | Select-Object -Last 1)"
if (-not $r.L -and $ll -match 'L6=False' -and $ll -notmatch 'L[1-5]=False') {
  $l6r = @(& py -3.14 (Join-Path $tools 'link_l6_reload.py') $lh $lj); $l6r
  $r.L = "$($l6r | Select-Object -Last 1)" -match '^L6R=True'
}
$r.C = $crash -eq 0
$r.V = ("$rigOut" -match 'at sea host: yes') -and ("$rigOut" -match 'at sea guest: yes')
if (-not $s.Success -or -not $f.Success) {
  "S-sea-pvp L: " + (($r.GetEnumerator() | ForEach-Object { "$($_.Key)=$($_.Value)" }) -join ' ') + " (crash contexts $crash)"
  if (-not $r.C) { 'S-sea-pvp FAIL (crash context)' } else { 'S-sea-pvp INVALID (the rig did not reach phases S and F)' }
  return
}
$j = @(& py -3.14 (Join-Path $tools 'pvp_judge.py') $lh $lj $s.Groups[2].Value $f.Groups[2].Value $s.Groups[1].Value $f.Groups[1].Value 250)
$j
$jl = "$($j | Select-Object -Last 1)"
foreach ($n in 'PV1', 'PV2', 'PV3') { $r[$n] = [regex]::Match($jl, "\b$n=(\w+)").Groups[1].Value -eq 'True' }
"S-sea-pvp L: " + (($r.GetEnumerator() | ForEach-Object { "$($_.Key)=$($_.Value)" }) -join ' ') + " (crash contexts $crash)"
$falses = @($r.Values | Where-Object { $_ -is [bool] -and -not $_ }).Count
$verdict = if (-not $r.C) { 'FAIL' } elseif (-not $r.V) { 'INVALID (not at sea)' } elseif ($falses) { 'FAIL' } else { 'PASS' }
"S-sea-pvp " + $verdict
