# S-board (phase 5b, [Coop] Boarding: a boarding and its outcome cross copies). Pre-registered 2026-12-01, before its first
# run. A plumbing test: no real boarding (that needs a player at the prompt), the boarding sub-chart's own events instead.
# S-link from the Havana boot save with Coop.PeerShip=1, Coop.Naval=1, Coop.Boarding=1, Dev.NavalTestHitSec=10 with
# Dev.NavalTestHitPct=100 (the guest hits one bound AI hull through the host every 10 s, until it is crippled), and
# Dev.BoardTestSec=10 (10 s after a bound hull reads crippled the guest posts its boarding start *0x04DEAE0C on it, 20 s
# later the end *0x04DEAE04 and the sink event *0x04DEADE0), beside sea_aboard_rig.ps1 -Pvp: both copies to sea, 60 s,
# then S (240 s) with no inputs, then the rig's F travels. Judged with tools\board_judge.py over S:
#   V   both copies at sea;  INVALID when no host ship is crippled in S (B0: nothing to board)
#   B1  start: the guest reads its boarding (statechart idx 49) within 1 s of the dev start, and the host logs it within
#       2 s of that
#   B2  hold: the host's ship does not read sinking or sunk between the start and the outcome
#   B3  outcome: the guest sends outcome 4 (sink) within 4 s of the dev end, the host applies it (ok) within 2 s, and its
#       ship reads sinking or sunk within 3 s after
#   C   0 crash contexts;  L  S-link PASS with the L6 reload exception
#   Run 1 (2026-12-01, 8995fa9): INVALID (no cripple in S). Every target was a class-1 gunboat (17 of 19 streamed ships
#   were class 1), and gunboats sink without a cripple: 3 of 3 hit to 0 went Normal -> Sinking (01 -> 04). Amendment 1
#   (before run 2, checks unchanged): with Dev.BoardTestSec the guest's test hits only boardable classes (2 Schooner to
#   6 ManOfWar); none in range = no hits (then INVALID again).
#   Run 2 (dfa0a4b): FAIL (B1 PASS; B2: the host's crippled ship timed out and sank 0.6 s after the guest's start; B3: the
#   end event left idx 49 set beside Sinking, so no outcome; a crash 0x00539D6E on the guest). For run 3, checks
#   unchanged: the host posts the Boarded start on its own ship when the guest boards it (the guest's copy did not time
#   out while Boarded), and a boarding also ends when the ship reads Sinking or Sunk.
#   tools\scenarios\S-board.ps1 -Asi bin\v2\DevTools\AC4Coop.asi -Ini v2\AC4Coop.ini -SaveFrom <Havana save>
param(
  [Parameter(Mandatory)][string]$Asi,
  [Parameter(Mandatory)][string]$Ini,
  [Parameter(Mandatory)][string]$SaveFrom,
  [int]$Minutes = 14,
  [string]$Out = $(Join-Path $env:TEMP 'sboard'),
  [string]$GameDir = $(if ($env:AC4_GAME_DIR) { $env:AC4_GAME_DIR } else { "D:\SteamLibrary\steamapps\common\Assassin's Creed IV Black Flag" })
)
$ErrorActionPreference = 'Stop'
$runStart = Get-Date   # crash contexts count only when written during this run (pids are reused; S-boot B5 does the same)
$here = Split-Path $MyInvocation.MyCommand.Path; $tools = Split-Path $here; $repo = Split-Path $tools
$rigLog = "$Out`_rig.log"
$rig = Start-Process powershell -ArgumentList @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', "`"$(Join-Path $here 'sea_aboard_rig.ps1')`"", '-Repo', "`"$repo`"", '-SoakSec', '240', '-Pvp') -RedirectStandardOutput $rigLog -WindowStyle Hidden -PassThru
$set = @('Coop.PeerShip=1', 'Coop.ShipReplaySettleMs=15000', 'Coop.Naval=1', 'Coop.Boarding=1', 'Dev.NavalTestHitSec=10',
         'Dev.NavalTestHitPct=100', 'Dev.BoardTestSec=10', 'Pilot.KeepFocus=1')
$link = & (Join-Path $here 'S-link.ps1') -Asi $Asi -Ini $Ini -Minutes $Minutes -GameDir $GameDir -SaveFrom $SaveFrom -Set $set
if (-not $rig.WaitForExit(60000)) { $rig | Stop-Process -Force }
$link | Select-Object -Last 6
$rigOut = @(Get-Content $rigLog -ErrorAction SilentlyContinue); $rigOut
$m = $link | Select-String '^host (\d+) join (\d+)' | Select-Object -First 1
if (-not $m) { 'S-board FAIL (no S-link roles)'; return }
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
  "S-board L: " + (($r.GetEnumerator() | ForEach-Object { "$($_.Key)=$($_.Value)" }) -join ' ') + " (crash contexts $crash)"
  if (-not $r.C) { 'S-board FAIL (crash context)' } else { 'S-board INVALID (the rig did not reach phases S and F)' }
  return
}
$j = @(& py -3.14 (Join-Path $tools 'board_judge.py') $lh $lj $s.Groups[2].Value $f.Groups[2].Value $s.Groups[1].Value $f.Groups[1].Value)
$j
$jl = "$($j | Select-Object -Last 1)"
$invalid = $jl -match 'INVALID'
foreach ($n in 'B1', 'B2', 'B3') { $r[$n] = [regex]::Match($jl, "\b$n=(\w+)").Groups[1].Value -eq 'True' }
"S-board L: " + (($r.GetEnumerator() | ForEach-Object { "$($_.Key)=$($_.Value)" }) -join ' ') + " (crash contexts $crash)"
$falses = @($r.Values | Where-Object { $_ -is [bool] -and -not $_ }).Count
$verdict = if (-not $r.C) { 'FAIL' } elseif (-not $r.V) { 'INVALID (not at sea)' } elseif ($invalid) { 'INVALID (no ship crippled in S)' } elseif ($falses) { 'FAIL' } else { 'PASS' }
"S-board " + $verdict
