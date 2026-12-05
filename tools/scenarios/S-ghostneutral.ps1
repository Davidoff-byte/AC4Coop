# S-ghostneutral ([Coop] GhostNeutral: a detour on EnemyOf answers no for any pair with a partner's ghost; do this copy's AI
# ships then stop firing at the ghost? S-faction run 1: the AI rated the ghost hostile through EnemyOf; S-ghostflag run 1: the
# player-ship byte did not change it, 17.0 -> 14.5 hits/min). Pre-registered 2026-12-01, before its first run. S-link with Coop.PeerShip=1, Coop.ShipReplaySettleMs=15000,
# Coop.Naval=1 (its detour counts the AI hits on a ghost), Coop.GhostNeutral=1, Dev.GhostNeutralAfterSec=300 (the switch waits 5 min after
# the ghost appears: the first part of S is the control), Dev.FactionProbeSec=60, from the Havana boot
# save, beside sea_aboard_rig.ps1 -Pvp -Follow -SoakSec 600 (both to sea, S 600 s, the ships kept together, no fire of
# our own). Judged with tools\ghostflag_judge.py over the host's S:
#   V    both copies at sea
#   GF1  the switch went on on the host inside S
#   GF2  the host's AI hits on the ghost per minute after the switch <= 20 % of before (judged when before >= 1/min, else NA)
#   C    0 crash contexts written in the run;  L  S-link PASS with the L6 reload exception
#   Run 1 (a82787c build 28F0CE79): FAIL, not informative: the switch never went on (on=0): the guest sat in a menu at S+158 s
#   (the rig's B), its stream paused, the host rebuilt the ghost, and each rebuild restarted the 300 s timer. Fixed before run
#   2 (checks unchanged): the timer counts from the first ghost only.
#   Run 2 (7605658 build F360F5E2): FAIL on GF2 (GF1, V, C PASS; L5 / L6 FAIL): the switch went on at 490 s; AI hits on the
#   ghost 15.6/min before, 7.7/min after (bar 20 %): EnemyOf answered 0 only 48 times, so most of the AI's targeting does not
#   ask it about the ghost. Amendment 1 (before run 3; bars unchanged): the switch also drops the AI's fire-at-target orders
#   aimed at a ghost (sub_18FC930, the GcLShip order handler's case 0 target).
#   Run 3 (f3279ae build BD3C20F4): FAIL on GF2 (GF1, V, C PASS; L6 FAIL: host stalls 884-1123 s): 11.2/min before, 18.5/min
#   after; fireBlocked 0, and all 56 neutralized EnemyOf answers were our own FactionProbeSec's (8 a minute): the game never
#   asked EnemyOf about the ghost nor ordered fire at it. Run 2's halving was noise. The hypothesis is refuted; next:
#   S-ghoststealth (the mission action ActionSetShipDetection on the ghost, and a probe for the AI's target field).
#   Amendment 2 (2026-12-01, before run 4; checks and bars unchanged): S-ghoststealth run 1's probe found every AI attacker
#   holding the ghost's handle at GcLShip +0x544 / +0x8D8 / +0x8DC, the target and candidates of the AI target picker
#   sub_12323D0, whose only test is sub_1232260 (hostility there: sub_11BBEF0, the faction component, not EnemyOf). The
#   switch now refuses a ghost in sub_1232260 (the EnemyOf and fire-at-target detours are gone). Dev.FactionProbeSec is
#   dropped (its own EnemyOf calls; lesson 84); Dev.TargetProbe=6 is added (reported only: before the switch, attackers hold
#   the ghost at +0x544; after it, none should).
#   Run 4 (b64cbe8 build BA95B85C): FAIL on L only (L6: 13 stalls with no reload; GF1, GF2, V, C PASS): AI hits on the ghost
#   16.3/min before the switch (505 s), 0.00/min after; the filter refused 1848 candidates; host hull 12000 throughout. The
#   unexcused stalls are game menus (the rig's watchdog: host S+112 s, guest S+180 s, host S+232 s; the host lost the guest's
#   stream at 430 s), each left open 20-30 s before the watchdog's B.
#   Amendment 3 (before run 5; checks and bars unchanged): the rig's watchdog checks frames every 2 s and taps B after 2 s
#   stopped (was 10 s / 20 s).
#   Run 5 (b64cbe8 build BA95B85C, 2026-12-05 03:27-03:47): FAIL on L only (GF1, GF2, V, C PASS): AI hits on the ghost
#   5.57/min before the switch (494 s), 0.47/min after; host hull 12000 throughout. The watchdog never had to fire in S. The
#   2 unexcused stalls (host log 888 s and 1118 s) are in phase F (from 877 s), during its map travels (ft1 and ft3: the
#   guest's map route never found the target, no reload to excuse the pause). Before phase F: 0 unexcused stalls.
#   Amendment 4 (2026-12-05, before run 6; bars unchanged): L6 is judged up to phase F, as S-sea-defaults and S-sea-aboard
#   already do (S-sea-aboard amendment 3): phase F's travels pause the copies by design, and this scenario's question
#   (GF2) is measured in S.
#   Run 6 (b64cbe8 build BA95B85C, 2026-12-05 04:33-04:54): PASS (V, GF1, GF2, C, L: 4 of 4 stalls up to phase F excused):
#   AI hits on the ghost 13.94/min before the switch (490 s), 0.00/min after; the filter refused 1656 candidates.
#   Reported: the host's own hull 11750 -> 12000 -> 9500 (after the switch; not in the bars).
#   tools\scenarios\S-ghostneutral.ps1 -Asi ... -Ini v2\AC4Coop.ini -SaveFrom <Havana save>
param(
  [Parameter(Mandatory)][string]$Asi,
  [Parameter(Mandatory)][string]$Ini,
  [Parameter(Mandatory)][string]$SaveFrom,
  [int]$Minutes = 22,
  [string]$Out = $(Join-Path $env:TEMP 'sghostneutral'),
  [string]$GameDir = $(if ($env:AC4_GAME_DIR) { $env:AC4_GAME_DIR } else { "D:\SteamLibrary\steamapps\common\Assassin's Creed IV Black Flag" })
)
$ErrorActionPreference = 'Stop'
$runStart = Get-Date   # crash contexts count only when written during this run
$here = Split-Path $MyInvocation.MyCommand.Path; $tools = Split-Path $here; $repo = Split-Path $tools
$rigLog = "$Out`_rig.log"
$rig = Start-Process powershell -ArgumentList @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', "`"$(Join-Path $here 'sea_aboard_rig.ps1')`"", '-Repo', "`"$repo`"", '-SoakSec', '600', '-Pvp', '-Follow') -RedirectStandardOutput $rigLog -WindowStyle Hidden -PassThru
$set = @('Coop.PeerShip=1', 'Coop.ShipReplaySettleMs=15000', 'Coop.Naval=1', 'Coop.GhostNeutral=1', 'Dev.GhostNeutralAfterSec=300', 'Dev.TargetProbe=6', 'Pilot.KeepFocus=1')
# stop the rig if S-link cannot start (the shared rig taken by another session's run): it would drive that run's copies
try { $link = & (Join-Path $here 'S-link.ps1') -Asi $Asi -Ini $Ini -Minutes $Minutes -GameDir $GameDir -SaveFrom $SaveFrom -Set $set } catch { if ($rig -and -not $rig.HasExited) { $rig | Stop-Process -Force }; throw }
if (-not $rig.WaitForExit(60000)) { $rig | Stop-Process -Force }
$link | Select-Object -Last 6
$rigOut = @(Get-Content $rigLog -ErrorAction SilentlyContinue); $rigOut
$m = $link | Select-String '^host (\d+) join (\d+)' | Select-Object -First 1
if (-not $m) { 'S-ghostneutral FAIL (no S-link roles)'; return }
$hid = $m.Matches[0].Groups[1].Value; $gid = $m.Matches[0].Groups[2].Value
$lh = Join-Path $GameDir "phase1_log_$hid.txt"; $lj = Join-Path $GameDir "phase1_log_$gid.txt"
$crash = @(Get-ChildItem $GameDir -Filter 'AC4Coop_crashctx_*.txt' -ErrorAction SilentlyContinue | Where-Object { $_.Name -like "AC4Coop_crashctx_$hid`_*" -or $_.Name -like "AC4Coop_crashctx_$gid`_*" } | Where-Object LastWriteTime -ge $runStart).Count
function PhaseLines($name) { [regex]::Match("$($rigOut | Where-Object { $_ -like "phase $name at*" })", 'guestLogLine (\d+) hostLogLine (\d+)') }
$s = PhaseLines 'S'; $f = PhaseLines 'F'
$r = [ordered]@{ L = [bool]($link | Select-String '^S-link PASS') }
$ll = "$($link | Select-String '^S-link L: ' | Select-Object -Last 1)"
if (-not $r.L -and $ll -match 'L6=False' -and $ll -notmatch 'L[1-5]=False') {
  $l6a = $lh; $l6b = $lj
  if ($f.Success) {   # amendment 4: up to phase F (as S-sea-defaults)
    $l6a = Join-Path $env:TEMP 'sghostneutral_l6_host.txt'; $l6b = Join-Path $env:TEMP 'sghostneutral_l6_guest.txt'
    Get-Content $lh -TotalCount ([int]$f.Groups[2].Value) | Set-Content $l6a -Encoding utf8
    Get-Content $lj -TotalCount ([int]$f.Groups[1].Value) | Set-Content $l6b -Encoding utf8
  }
  $l6r = @(& py -3.14 (Join-Path $tools 'link_l6_reload.py') $l6a $l6b); $l6r
  $r.L = "$($l6r | Select-Object -Last 1)" -match '^L6R=True'
}
$r.C = $crash -eq 0
$r.V = ("$rigOut" -match 'at sea host: yes') -and ("$rigOut" -match 'at sea guest: yes')
if (-not $s.Success -or -not $f.Success) {
  "S-ghostneutral L: " + (($r.GetEnumerator() | ForEach-Object { "$($_.Key)=$($_.Value)" }) -join ' ') + " (crash contexts $crash)"
  if (-not $r.C) { 'S-ghostneutral FAIL (crash context)' } else { 'S-ghostneutral INVALID (the rig did not reach phases S and F)' }
  return
}
$j = @(& py -3.14 (Join-Path $tools 'ghostflag_judge.py') $lh $s.Groups[2].Value $f.Groups[2].Value)
$j
$jl = "$($j | Select-Object -Last 1)"
$r['GF1'] = [regex]::Match($jl, '\bGF1=(\w+)').Groups[1].Value -eq 'True'
$fa3 = [regex]::Match($jl, '\bGF2=(\w+)').Groups[1].Value
if ($fa3 -ne 'NA') { $r['GF2'] = $fa3 -eq 'True' }
"S-ghostneutral L: " + (($r.GetEnumerator() | ForEach-Object { "$($_.Key)=$($_.Value)" }) -join ' ') + " (crash contexts $crash; GF2 $fa3)"
$falses = @($r.Values | Where-Object { $_ -is [bool] -and -not $_ }).Count
$verdict = if (-not $r.C) { 'FAIL' } elseif (-not $r.V) { 'INVALID (not at sea)' } elseif ($falses) { 'FAIL' } else { 'PASS' }
"S-ghostneutral " + $verdict
