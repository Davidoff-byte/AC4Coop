# S-rewards ([Coop] SharedRewards: the engine's own naval rewards for both players). Pre-registered 2026-12-01, before its
# first run. Static map: docs/v2/design/shared-rewards.md (the sink reward is the ship's floating drops, gated on its last
# attacker; the capture reward is the boarding plunder).
# S-link from the Havana boot save with Coop.PeerShip=1, Coop.ShipReplaySettleMs=15000, Coop.Naval=1,
# Coop.SharedRewards=1 (window 180 s), Dev.RewardGuestHitSec=3 (the guest's Jackdaw hits the nearest bound AI hull, sticky
# while it floats, 100 % of max, as a real engine event relayed to the host), Dev.RewardHostHitSec=2 (the host's Jackdaw
# hits, 1 % of max, every other ship the guest engages: targets numbered as seen, the even ones), Dev.RewardPlunderTestSec=20
# (each copy sends a synthetic plunder of 100 reales, inventory type 1, twice: the host alternately for the guest's newest
# target and for a ship the guest never engaged, the guest for the ship it hit last), beside sea_aboard_rig.ps1 -Pvp: both
# copies to sea, 60 s, then S (300 s) with no inputs (both at their helms), then the rig's F travels. Judged with
# tools\rewards_judge.py over S. "Expected eligible" for a decision at host time T on a copy about ship X is derived
# from that copy's own hit lines, not from the module: host "[Rewards] dev host hit ship X ... ok 1", guest "[Naval] hit
# relayed to the host: ... ship X ... ok 1"; eligible if one lies in [T-179 s, T-0.1 s], not eligible if none lies in
# [T-181 s, T+0.5 s], else ambiguous (not judged, reported).
#   V   both copies at sea
#   G1  sink, engaged arm: every host "gate supply" line with att ghost and expected eligible has swapped 1 and rolled 1
#       (the engine's own gate passed and rolled); at least 2 such lines
#   G2  sink, control arm: every host "gate supply" line with att ghost and expected not eligible has swapped 0 and
#       rolled 0 (the engine's gate failed as without the feature); at least 1
#   G3  only ghosts: no gate line (either copy, either kind) with att none / ours / other has swapped 1
#   G4  once: no (ship, kind) gate line twice on one copy
#   P1  host -> guest plunders: every guest decision matches its expectation (ambiguous excluded); every grant has read 1
#       and after - before == count; at least 2 granted and 1 not eligible
#   P2  guest -> host plunders: every host decision matches; every grant read 1 and after - before == count; at least 1
#       granted
#   D   dedup: every test plunder sent 2 of 2 has exactly one decision line and one "duplicate, not applied" line on the
#       receiver, and no (sender, seq) is decided twice; at least 3 such plunders
#   C   0 crash contexts;  L  S-link PASS with the L6 reload exception (tools\link_l6_reload.py)
#   Reported, not judged: survivors gate lines (their extra condition can skip the roll), guest gate lines (its bound
#   hulls carry no attacker), drops (roll < p), the host's own hull (the AI fights back at the host it hits), the real
#   boarding plunder tap (the rig cannot fight a boarding: UNVERIFIED live).
#   tools\scenarios\S-rewards.ps1 -Asi bin\v2\rewards\AC4Coop.asi -Ini v2\AC4Coop.ini -SaveFrom <Havana save>
# Amendment 1 (2026-12-05, after run 1 FAIL on G1, G2, P1, P2; the run 1 verdict stands):
#   (a) The guest's test hit is 100 % of the host's max hull (from its AI ship stream), not of its own bound hull's max.
#       In run 1 that read 10.0 where the host's was 350.0, so the hits did 10 and no ship sank by a ghost hit in S.
#   (b) P1 / P2 check the count on the module's "landed" line, read on later ticks until it moves (up to 3 s). The give
#       lands after its call: in run 1 "after" equalled "before" on all 13 grants, and each next "before" was exactly +100.
#       The bar is the same: the count rose by exactly count.
#   The decision rules, G1-G4, D, C and L are unchanged.
# Amendment 2 (2026-12-05, after run 2 FAIL on C; the run 2 verdict stands): run 3 passes -Ini with the template plus
#   Coop.PropCacheGuard=1. Run 2's guest crashed 76 s into S at 0x00539D6E; its log's last line is a replay-built hull
#   (0080000C). That is the open crash that key guards, its third time, each on the guest after a replay build. Every check is unchanged.
param(
  [Parameter(Mandatory)][string]$Asi,
  [Parameter(Mandatory)][string]$Ini,
  [Parameter(Mandatory)][string]$SaveFrom,
  [int]$Minutes = 15,
  [string]$Out = $(Join-Path $env:TEMP 'srewards'),
  [string]$GameDir = $(if ($env:AC4_GAME_DIR) { $env:AC4_GAME_DIR } else { "D:\SteamLibrary\steamapps\common\Assassin's Creed IV Black Flag" })
)
$ErrorActionPreference = 'Stop'
$runStart = Get-Date   # crash contexts count only when written during this run (pids are reused; S-boot B5 does the same)
$here = Split-Path $MyInvocation.MyCommand.Path; $tools = Split-Path $here; $repo = Split-Path $tools
$rigLog = "$Out`_rig.log"
$rig = Start-Process powershell -ArgumentList @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', "`"$(Join-Path $here 'sea_aboard_rig.ps1')`"", '-Repo', "`"$repo`"", '-SoakSec', '300', '-Pvp') -RedirectStandardOutput $rigLog -WindowStyle Hidden -PassThru
$set = @('Coop.PeerShip=1', 'Coop.ShipReplaySettleMs=15000', 'Coop.Naval=1', 'Coop.SharedRewards=1', 'Dev.RewardGuestHitSec=3', 'Dev.RewardHostHitSec=2', 'Dev.RewardPlunderTestSec=20', 'Pilot.KeepFocus=1')
$link = & (Join-Path $here 'S-link.ps1') -Asi $Asi -Ini $Ini -Minutes $Minutes -GameDir $GameDir -SaveFrom $SaveFrom -Set $set
if (-not $rig.WaitForExit(60000)) { $rig | Stop-Process -Force }
$link | Select-Object -Last 6
$rigOut = @(Get-Content $rigLog -ErrorAction SilentlyContinue); $rigOut
$m = $link | Select-String '^host (\d+) join (\d+)' | Select-Object -First 1
if (-not $m) { 'S-rewards FAIL (no S-link roles)'; return }
$hid = $m.Matches[0].Groups[1].Value; $gid = $m.Matches[0].Groups[2].Value
$lh = Join-Path $GameDir "phase1_log_$hid.txt"; $lj = Join-Path $GameDir "phase1_log_$gid.txt"
Select-String -Path $lh, $lj -Pattern '\[(Naval|Rewards|Build)\] (on|sink|capture|needs|asi|.*refused)' | ForEach-Object { "$(Split-Path $_.Path -Leaf): $($_.Line)" }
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
  "S-rewards L: " + (($r.GetEnumerator() | ForEach-Object { "$($_.Key)=$($_.Value)" }) -join ' ') + " (crash contexts $crash)"
  if (-not $r.C) { 'S-rewards FAIL (crash context)' } else { 'S-rewards INVALID (the rig did not reach phases S and F)' }
  return
}
$j = @(& py -3.14 (Join-Path $tools 'rewards_judge.py') $lh $lj $s.Groups[2].Value $f.Groups[2].Value $s.Groups[1].Value $f.Groups[1].Value)
$j
$jl = "$($j | Select-Object -Last 1)"
foreach ($n in 'G1', 'G2', 'G3', 'G4', 'P1', 'P2', 'D') { $r[$n] = [regex]::Match($jl, "\b$n=(\w+)").Groups[1].Value -eq 'True' }
"S-rewards L: " + (($r.GetEnumerator() | ForEach-Object { "$($_.Key)=$($_.Value)" }) -join ' ') + " (crash contexts $crash)"
$falses = @($r.Values | Where-Object { $_ -is [bool] -and -not $_ }).Count
$verdict = if (-not $r.C) { 'FAIL' } elseif (-not $r.V) { 'INVALID (not at sea)' } elseif ($falses) { 'FAIL' } else { 'PASS' }
"S-rewards " + $verdict
