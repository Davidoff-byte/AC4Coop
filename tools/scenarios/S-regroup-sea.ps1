# S-regroup-sea ([Coop] RegroupKey at sea: holding your wheel, the regroup moves your Jackdaw 80 m off the side of the
# partner's ship). Pre-registered 2026-12-01, before its first run. S-link from the Havana boot save with Coop.PeerShip=1,
# Coop.ShipReplaySettleMs=15000, Coop.RegroupKey=117, beside regroup_sea_rig.ps1: both to sea, 60 s, then three rounds of
# the host sailing off at full sail for 75 s and the guest's regroup press (the DevTools pilot's regroup command, the
# key's own action: a hidden rig cannot press a real key, S-regroup run 1). Judged with tools\regroup_sea_judge.py:
#   V    both copies at sea
#   SR1  the guest's ship moved on >= 3 presses, every press sent
#   SR2  3-9 s and 10-16 s after each move the host's ghost is within 150 m of the guest's ship (on the guest)
#   SR3  on those lines the guest still holds its wheel (captain 1) and its player is within 20 m of its ship
#   SR4  5-20 s after each move the host sees the guest's ghost within 200 m of its own ship
#   C    0 crash contexts written in the run;  L  S-link PASS with the L6 reload exception
#   Reported: refusals, the distance before each move, the write's read-back.
#   Run 1 (d034f01 build E53F4F70): FAIL on SR1 (1 of 3 moved) and SR2. The move worked: from 917 m the guest's ship was
#   written beside the host's ghost exactly, kept its wheel, its player went with it (13.8 m from the ship), the host saw it
#   (174 m). SR2 failed on the host's own speed (full sail: 153 m at +3 s, 227 m at +10 s). Rounds 2-3: the host was 2.4
#   and 5 km off at full sail, no ghost: refused, as designed.
#   Amendment 1 (before run 2): the host raises one sail step and sails 60 s; SR2 becomes: arrived beside (the first line
#   within 6 s has the ghost within 150 m) and held (on the +3 s and +10 s lines our ship within 60 m of its written spot:
#   no snap-back; run 1's drift read 19 m / 31 m). Other checks unchanged.
#   Run 2 (12715fd build F482A1CB): FAIL on SR2 only (move 1: its ship sailed on 69 m from its spot, bar 60, while 79 m
#   from the ghost). SR1 3/3, SR3, SR4 PASS: arrived 82-92 m beside, captain 1, player 12-13 m from its ship, the host saw
#   it at 89-106 m.
#   Amendment 2 (before run 3): SR2's hold = on the +3 s and +10 s lines our ship is still >= 80 % of the move's distance
#   from where it was (no snap-back; a spot bar measured its own sail). Other checks unchanged.
#   tools\scenarios\S-regroup-sea.ps1 -Asi ... -Ini v2\AC4Coop.ini -SaveFrom <Havana save>
param(
  [Parameter(Mandatory)][string]$Asi,
  [Parameter(Mandatory)][string]$Ini,
  [Parameter(Mandatory)][string]$SaveFrom,
  [int]$Minutes = 16,
  [string]$GameDir = $(if ($env:AC4_GAME_DIR) { $env:AC4_GAME_DIR } else { "D:\SteamLibrary\steamapps\common\Assassin's Creed IV Black Flag" })
)
$ErrorActionPreference = 'Stop'
$runStart = Get-Date   # crash contexts count only when written during this run (pids are reused; S-boot B5 does the same)
$here = Split-Path $MyInvocation.MyCommand.Path; $tools = Split-Path $here; $repo = Split-Path $tools
$rigLog = Join-Path $env:TEMP 'sregroupsea_rig.log'
$rig = Start-Process powershell -ArgumentList @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', "`"$(Join-Path $here 'regroup_sea_rig.ps1')`"", '-Repo', "`"$repo`"") -RedirectStandardOutput $rigLog -WindowStyle Hidden -PassThru
$link = & (Join-Path $here 'S-link.ps1') -Asi $Asi -Ini $Ini -Minutes $Minutes -GameDir $GameDir -SaveFrom $SaveFrom -Set @('Coop.PeerShip=1', 'Coop.ShipReplaySettleMs=15000', 'Coop.RegroupKey=117', 'Pilot.KeepFocus=1')
if (-not $rig.WaitForExit(60000)) { $rig | Stop-Process -Force }
$link | Select-Object -Last 6
$rigOut = @(Get-Content $rigLog -ErrorAction SilentlyContinue); $rigOut
$m = $link | Select-String '^host (\d+) join (\d+)' | Select-Object -First 1
if (-not $m) { 'S-regroup-sea FAIL (no S-link roles)'; return }
$hid = $m.Matches[0].Groups[1].Value; $gid = $m.Matches[0].Groups[2].Value
$lh = Join-Path $GameDir "phase1_log_$hid.txt"; $lj = Join-Path $GameDir "phase1_log_$gid.txt"
$crash = @(Get-ChildItem $GameDir -Filter 'AC4Coop_crashctx_*.txt' -ErrorAction SilentlyContinue | Where-Object { $_.Name -like "AC4Coop_crashctx_$hid`_*" -or $_.Name -like "AC4Coop_crashctx_$gid`_*" } | Where-Object LastWriteTime -ge $runStart).Count
$r = [ordered]@{ L = [bool]($link | Select-String '^S-link PASS') }
$ll = "$($link | Select-String '^S-link L: ' | Select-Object -Last 1)"
if (-not $r.L -and $ll -match 'L6=False' -and $ll -notmatch 'L[1-5]=False') {
  $l6r = @(& py -3.14 (Join-Path $tools 'link_l6_reload.py') $lh $lj); $l6r
  $r.L = "$($l6r | Select-Object -Last 1)" -match '^L6R=True'
}
$r.C = $crash -eq 0
$r.V = ("$rigOut" -match 'at sea host: yes') -and ("$rigOut" -match 'at sea guest: yes')
$sg = @($rigOut | Where-Object { $_ -match '^press \d+ guest' }).Count
$j = @(& py -3.14 (Join-Path $tools 'regroup_sea_judge.py') $lh $lj $sg); $j
$jl = "$($j | Select-Object -Last 1)"
foreach ($n in 'SR1', 'SR2', 'SR3', 'SR4') { $r[$n] = [regex]::Match($jl, "\b$n=(\w+)").Groups[1].Value -eq 'True' }
"S-regroup-sea L: " + (($r.GetEnumerator() | ForEach-Object { "$($_.Key)=$($_.Value)" }) -join ' ') + " (crash contexts $crash; presses sent $sg)"
$falses = @($r.Values | Where-Object { $_ -is [bool] -and -not $_ }).Count
$verdict = if (-not $r.C) { 'FAIL' } elseif (-not $r.V) { 'INVALID (not at sea)' } elseif ($sg -lt 3) { 'INVALID (the rig sent too few presses)' } elseif ($falses) { 'FAIL' } else { 'PASS' }
"S-regroup-sea " + $verdict
