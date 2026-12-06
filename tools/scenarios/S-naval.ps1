# S-naval (phase 5a, [Coop] Naval: the host owns its AI ships' hulls). Pre-registered 2026-12-01, before its first run.
# S-link from the Havana boot save with Coop.PeerShip=1, Coop.Naval=1, Dev.NavalTestHitSec=15 (the guest hits one bound AI
# hull through the host every 15 s, 8 % of its max, sticky while it floats), Dev.NavalAiHitSec=20 (the host's nearest AI
# ship hits the guest's ghost every 20 s, 3 % of the guest's max), beside sea_aboard_rig.ps1 -Pvp: both copies to sea, 60 s,
# then S (240 s) with no inputs (both at their helms), then the rig's F travels. Judged with tools\naval_judge.py over S:
#   V   both copies at sea
#   N1  relay: >= 90 % of the guest's test hits (>= 5) applied on the host ("hit applied on host ship ... ok 1") within 2 s
#   N2  damage: the host ship's hull drops within 3 s after >= 50 % of the applied hits that have a host track line (>= 5)
#   N3  mirror: on >= 90 % of >= 20 host track lines of a damaged ship (hull < max) the guest's bound hull of it is within
#       1 % of max of the host's hull on some guest track line within [t, t + 1.5 s]
#   N4  state: every host cripple (+0x7C0 0 -> 1) or sink (hull -> <= 0) in S shows on the guest within 2 s (its bound hull
#       crippled 0 -> 1, or a mirror to <= 0), and there is at least one
#   N5  AI -> guest: >= 90 % of the host's AI test hits (>= 5) applied on the guest within 2 s, and the guest's own hull
#       drops within 3 s after >= 50 % of them (>= 5)
#   C   0 crash contexts;  L  S-link PASS with the L6 reload exception
#   Reported, not judged: real fire (the rig fires nothing), replica events by other attackers, own hits dropped.
#   Run 1 (2026-12-01, d28a263): FAIL on N5 (12/12 AI test hits applied, the guest's hull dropped after 0 of 29: the
#   one-authority drop took the hits the guest itself queued, 70 dropped) and L (one stall 2.1 s before the reload
#   window: the host's map was open). For run 2, checks unchanged: the fix in engine/pvp (events Apply queued pass) and
#   the L6 reload exception's 30 s before the leave (tools/link_l6_reload.py amendment).
#   Run 2 (41244d7): FAIL on N4 only (N1 16/16, N2 13/16, N3 505/506, N5 12/12 and 21/21, L PASS): no cripple or sink
#   happened in S. An AI ship's max hull is 10 and its armour takes an override hit to ~1/8 (run 1: 0.8 -> 0.1), so
#   16 hits of 8 % remove ~1.6. Amendment 2 (before run 3, checks unchanged): Dev.NavalTestHitPct=100 (~1.25 a hit:
#   a cripple at <= 10 % after ~8 hits, a sink on the next hits, inside S).
#   Run 3 (5c2bf4d build line dfa0a4b): FAIL on N3 (390 of 446) and N4 (1 of 2). A host schooner rammed 900 -> -400 sank
#   there, while the guest's setter floored the same value at 1 and crippled its copy (no attacker on the guest, so the
#   cripple rule held), and the mirror did not retry the same value: the two copies split (sunk / crippled), which is
#   also most of N3's misses. For run 4, checks unchanged: the host sends its ship's Sinking / Sunk with the hull; the
#   guest then posts the engine's sink event once and follows the hull raw.
#   Amendment 3 (2026-12-06, [Coop] NavalMaxMirror; N1-N5 unchanged): -Extra adds ini keys; tools\navalmax_judge.py
#   reports M1 (guest max = host max within 0.01 on >= 99 % of >= 20 paired track lines), M2 (hull/max ratio within 0.01
#   on >= 98 % of steady pairs) and M3 (every host cripple on the guest within 1.5 s, no guest cripple without one; n/a
#   when none). With Coop.NavalMaxMirror=1 in -Extra the verdict needs M1-M3 too. Negative control: the same run with
#   NavalMaxMirror=0 must fail M1 (S-rewards run 1 read 10.0 vs 350.0).
#   Negative control (S-shipfire run 4 logs, NavalMaxMirror off): M1 1071/1887 (350 vs 10), M1=False M2=False.
#   Run 5 (9d5f3631, mirror on): INVALID (two rigs drove the copies, see the guard below; informative only: M1 3130/3130).
#   Run 6 (9d5f3631, mirror on): PASS: N1 16/16, N2 16/16, N3 559/565, N4 3/3, N5 12/12 and 12/12, M1 2544/2544, M2
#   2505/2505, M3 1/1 (cripple 00800006), L (L6 reload exception), C 0.
#   tools\scenarios\S-naval.ps1 -Asi bin\v2\DevTools\AC4Coop.asi -Ini v2\AC4Coop.ini -SaveFrom <Havana save>
param(
  [Parameter(Mandatory)][string]$Asi,
  [Parameter(Mandatory)][string]$Ini,
  [Parameter(Mandatory)][string]$SaveFrom,
  [int]$Minutes = 14,
  [string[]]$Extra = @(),
  [string]$Out = $(Join-Path $env:TEMP 'snaval'),
  [string]$GameDir = $(if ($env:AC4_GAME_DIR) { $env:AC4_GAME_DIR } else { "D:\SteamLibrary\steamapps\common\Assassin's Creed IV Black Flag" })
)
$ErrorActionPreference = 'Stop'
$runStart = Get-Date   # crash contexts count only when written during this run (pids are reused; S-boot B5 does the same)
$here = Split-Path $MyInvocation.MyCommand.Path; $tools = Split-Path $here; $repo = Split-Path $tools
$rigLog = "$Out`_rig.log"
$rig = Start-Process powershell -ArgumentList @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', "`"$(Join-Path $here 'sea_aboard_rig.ps1')`"", '-Repo', "`"$repo`"", '-SoakSec', '240', '-Pvp') -RedirectStandardOutput $rigLog -WindowStyle Hidden -PassThru
$set = @('Coop.PeerShip=1', 'Coop.ShipReplaySettleMs=15000', 'Coop.Naval=1', 'Dev.NavalTestHitSec=15', 'Dev.NavalTestHitPct=100', 'Dev.NavalAiHitSec=20', 'Pilot.KeepFocus=1')
$set += $Extra
# run 5 (2026-12-06) INVALID: a first attempt threw in S-boot (a key missing from the ini) and left its rig waiting; it
# drove the next attempt's copies beside that run's own rig. A throwing S-link now stops its rig (as S-fortcapture).
try { $link = & (Join-Path $here 'S-link.ps1') -Asi $Asi -Ini $Ini -Minutes $Minutes -GameDir $GameDir -SaveFrom $SaveFrom -Set $set }
catch { if (-not $rig.HasExited) { $rig | Stop-Process -Force }; "S-naval INVALID (S-link threw: $_)"; return }
if (-not $rig.WaitForExit(60000)) { $rig | Stop-Process -Force }
$link | Select-Object -Last 6
$rigOut = @(Get-Content $rigLog -ErrorAction SilentlyContinue); $rigOut
$m = $link | Select-String '^host (\d+) join (\d+)' | Select-Object -First 1
if (-not $m) { 'S-naval FAIL (no S-link roles)'; return }
$hid = $m.Matches[0].Groups[1].Value; $gid = $m.Matches[0].Groups[2].Value
$lh = Join-Path $GameDir "phase1_log_$hid.txt"; $lj = Join-Path $GameDir "phase1_log_$gid.txt"
Select-String -Path $lh, $lj -Pattern '\[(Naval|Pvp)\] (on|ship damage|needs)' | ForEach-Object { "$(Split-Path $_.Path -Leaf): $($_.Line)" }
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
  "S-naval L: " + (($r.GetEnumerator() | ForEach-Object { "$($_.Key)=$($_.Value)" }) -join ' ') + " (crash contexts $crash)"
  if (-not $r.C) { 'S-naval FAIL (crash context)' } else { 'S-naval INVALID (the rig did not reach phases S and F)' }
  return
}
$j = @(& py -3.14 (Join-Path $tools 'naval_judge.py') $lh $lj $s.Groups[2].Value $f.Groups[2].Value $s.Groups[1].Value $f.Groups[1].Value)
$j
$jl = "$($j | Select-Object -Last 1)"
foreach ($n in 'N1', 'N2', 'N3', 'N4', 'N5') { $r[$n] = [regex]::Match($jl, "\b$n=(\w+)").Groups[1].Value -eq 'True' }
$mj = @(& py -3.14 (Join-Path $tools 'navalmax_judge.py') $lh $lj $s.Groups[2].Value $f.Groups[2].Value $s.Groups[1].Value $f.Groups[1].Value)
$mj
if ($Extra -contains 'Coop.NavalMaxMirror=1') {
  $ml = "$($mj | Select-Object -Last 1)"
  foreach ($n in 'M1', 'M2') { $r[$n] = [regex]::Match($ml, "\b$n=(\w+)").Groups[1].Value -eq 'True' }
  $m3 = [regex]::Match($ml, '\bM3=(\S+)').Groups[1].Value
  if ($m3 -ne 'n/a') { $r.M3 = $m3 -eq 'True' }
}
"S-naval L: " + (($r.GetEnumerator() | ForEach-Object { "$($_.Key)=$($_.Value)" }) -join ' ') + " (crash contexts $crash)"
$falses = @($r.Values | Where-Object { $_ -is [bool] -and -not $_ }).Count
$verdict = if (-not $r.C) { 'FAIL' } elseif (-not $r.V) { 'INVALID (not at sea)' } elseif ($falses) { 'FAIL' } else { 'PASS' }
"S-naval " + $verdict
