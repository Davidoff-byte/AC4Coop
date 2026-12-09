# S-capture (2026-12-07, polish pass, loot): the real boarding plunder reaches the partner. S-board-real's set-up with
# [Coop] SharedRewards=1 and board_real_rig -CaptureSec 240: after the host boards the guest-crippled ship, the rig kills
# every fighter within 30 m of the host (pilot lifehit) and taps A at the prompts, so the engine's capture runs on the host.
# Pre-registered 2026-12-07 before run 1. Judged from the logs:
#   K0 VALID iff the rig reports "boarded yes" (else INVALID: no boarding)
#   K1 the host's log has "[Rewards] plunder captured, sent ship <crippled id> ... test 0 ... sent 1 of 1" at least once
#      (else INVALID-capture if the ship never left the boarded state; FAIL if it did: the tap missed a capture)
#   K2 for every item of K1's sends, the guest logs "plunder from peer 0 seq <seq> ship <id> test 0: eligible 1 ... granted 1"
#   K3 each K2 grant is followed by "seq <seq> landed 1" on the guest
#   C 0 crash contexts; L S-link PASS (or only L6, excused by link_l6_reload.py, as S-board-real)
#   Amendment 3 (2026-12-08, before run 8): K3 also counts a grant the engine's crew max refused (its own line, now = max);
#   the guest held 20 of 20 crew in runs 3 and 5 (type 56 = crew; sub_1B49500 / sub_19DB9F0, read with idalib). Runs 3 and
#   5 stay FAIL as recorded.
#   tools\scenarios\S-capture.ps1 -Asi ... -Ini v2\AC4Coop.ini -SaveFrom <Havana save>
param(
  [Parameter(Mandatory)][string]$Asi,
  [Parameter(Mandatory)][string]$Ini,
  [Parameter(Mandatory)][string]$SaveFrom,
  [int]$Minutes = 16,
  [string[]]$Extra = @(),       # added 2026-12-09 (infrastructure, oracle unchanged): more ini keys, e.g. Coop.CoordGate=1
  [string]$Out = $(Join-Path $env:TEMP 'scapture'),
  [string]$GameDir = $(if ($env:AC4_GAME_DIR) { $env:AC4_GAME_DIR } else { "D:\SteamLibrary\steamapps\common\Assassin's Creed IV Black Flag" })
)
$ErrorActionPreference = 'Stop'
$runStart = Get-Date
$here = Split-Path $MyInvocation.MyCommand.Path; $tools = Split-Path $here; $repo = Split-Path $tools
$rigLog = "$Out`_rig.log"
$rig = Start-Process powershell -ArgumentList @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', "`"$(Join-Path $here 'board_real_rig.ps1')`"", '-Repo', "`"$repo`"", '-CaptureSec', '240', '-ObserveSec', '60') -RedirectStandardOutput $rigLog -WindowStyle Hidden -PassThru
$set = @('Coop.PeerShip=1', 'Coop.ShipReplaySettleMs=15000', 'Coop.Naval=1', 'Coop.Boarding=1', 'Dev.NavalTestHitSec=10', 'Dev.NavalTestHitPct=100', 'Dev.BoardTestSec=9999', 'Pilot.KeepFocus=1', 'Coop.SharedRewards=1', 'Coop.OwnedSpecRedirect=1', 'Coop.ClientLookupGuard=1') + $Extra
try { $link = & (Join-Path $here 'S-link.ps1') -Asi $Asi -Ini $Ini -Minutes $Minutes -GameDir $GameDir -SaveFrom $SaveFrom -Set $set }
catch { if (-not $rig.HasExited) { $rig | Stop-Process -Force }; "$('S-capture') INVALID (S-link threw: $_)"; return }   # never leave the rig waiting
if (-not $rig.WaitForExit(60000)) { $rig | Stop-Process -Force }
$link | Select-Object -Last 6
$rigOut = @(Get-Content $rigLog -ErrorAction SilentlyContinue); $rigOut
$m = $link | Select-String '^host (\d+) join (\d+)' | Select-Object -First 1
if (-not $m) { 'S-capture FAIL (no S-link roles)'; return }
$hid = $m.Matches[0].Groups[1].Value; $gid = $m.Matches[0].Groups[2].Value
$lh = Join-Path $GameDir "phase1_log_$hid.txt"; $lj = Join-Path $GameDir "phase1_log_$gid.txt"
Select-String -Path $lh, $lj -Pattern '\[Board\] (on|host ship)' | ForEach-Object { "$(Split-Path $_.Path -Leaf): $($_.Line)" }
$crash = @(Get-ChildItem $GameDir -Filter 'AC4Coop_crashctx_*.txt' -ErrorAction SilentlyContinue | Where-Object { $_.Name -like "AC4Coop_crashctx_$hid`_*" -or $_.Name -like "AC4Coop_crashctx_$gid`_*" } | Where-Object LastWriteTime -ge $runStart).Count
$r = [ordered]@{ L = [bool]($link | Select-String '^S-link PASS') }
$ll = "$($link | Select-String '^S-link L: ' | Select-Object -Last 1)"
if (-not $r.L -and $ll -match 'L6=False' -and $ll -notmatch 'L[1-5]=False') {
  $l6r = @(& py -3.14 (Join-Path $tools 'link_l6_reload.py') $lh $lj); $l6r
  $r.L = "$($l6r | Select-Object -Last 1)" -match '^L6R=True'
}
$r.C = $crash -eq 0
$valid = [bool]($rigOut | Where-Object { $_ -match 'boarded yes' })
$crip = [regex]::Match("$($rigOut | Where-Object { $_ -like 'crippled *' } | Select-Object -First 1)", '^crippled ([0-9A-F]{8})').Groups[1].Value
$sends = @(Select-String -Path $lh -Pattern "\[Rewards\] plunder captured, sent ship $crip seq (\d+) test 0 items(( \d+:\d+)+) sent 1 of 1")
$capEnd = "$($rigOut | Where-Object { $_ -like 'capture: ship*' } | Select-Object -First 1)"
"crippled $crip; host sends $($sends.Count); $capEnd"
$sends | ForEach-Object { "  host: $($_.Line.Trim())" }
Select-String -Path $lj -Pattern '\[Rewards\] plunder from peer' | ForEach-Object { "  guest: $($_.Line.Trim())" }
$r.K1 = $sends.Count -ge 1
$k2 = $true; $k3 = $true
foreach ($s in $sends) {
  $seq = $s.Matches[0].Groups[1].Value
  $items = @($s.Matches[0].Groups[2].Value.Trim() -split ' ')
  # amendment 2 (after run 2): an item of count 0 has nothing to grant: it must log "eligible 1 ... count 0 granted 0"
  $pos = @($items | Where-Object { [int]($_ -split ':')[1] -gt 0 }).Count
  $g = @(Select-String -Path $lj -Pattern "plunder from peer 0 seq $seq ship $crip test 0: eligible 1 .* granted 1")
  $z = @(Select-String -Path $lj -Pattern "plunder from peer 0 seq $seq ship $crip test 0: eligible 1 .* count 0 granted 0")
  if ($g.Count -ne $pos -or $z.Count -ne ($items.Count - $pos)) { $k2 = $false }
  $l = @(Select-String -Path $lj -Pattern "plunder from peer 0 seq $seq landed 1")
  # amendment 3 (2026-12-08, before run 8): crew (56) is capped by the engine (sub_1B49500 grants it only while count <
  # max, sub_19DB9F0); a grant the guest's max refused lands as "seq <seq> type T not landed: now N max N (at the engine's
  # max)" (builds from 2026-12-08). Only that exact line, with now = max, counts beside "landed 1".
  $cap = @(Select-String -Path $lj -Pattern "plunder seq $seq type \d+ not landed: now (\d+) max (\d+) \(at the engine's max\)" | Where-Object { $_.Matches[0].Groups[1].Value -eq $_.Matches[0].Groups[2].Value })
  if ($cap.Count) { "  K3 capped (engine max): $($cap.Count) item(s) of seq $seq" }
  if ($l.Count + $cap.Count -ne $g.Count) { $k3 = $false }
}
$r.K2 = $r.K1 -and $k2; $r.K3 = $r.K1 -and $k3
"S-capture L: VALID=$valid " + (($r.GetEnumerator() | ForEach-Object { "$($_.Key)=$($_.Value)" }) -join ' ') + " (crash contexts $crash)"
if (-not $r.C) { 'S-capture FAIL (crash context)' }
elseif (-not $valid) { 'S-capture INVALID (no boarding)' }
elseif (-not $r.K1 -and -not $capEnd) { 'S-capture INVALID-capture (the boarding never ended: the rig did not finish it)' }
elseif (@($r.Values | Where-Object { -not $_ }).Count) { 'S-capture FAIL' } else { 'S-capture PASS' }
