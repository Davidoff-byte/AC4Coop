# S-shipfire ([Coop] PeerShipFire: the partner's broadsides fired by its ghost on this screen). Pre-registered 2026-12-01,
# before its first run. S-link with Coop.PeerShip=1, Coop.ShipReplaySettleMs=15000, Coop.PeerShipFire=1 and
# Dev.ShipFireTestSec=15 (each copy orders its own Jackdaw's broadside every 15 s, sides 0-3 in turn), from the Havana boot
# save, beside sea_aboard_rig.ps1 -Pvp (both copies to sea, 60 s, S 300 s with no inputs, then the rig's travels).
# Judged with tools\shipfire_judge.py over S:
#   V   both copies at sea
#   F1  capture: >= 90 % of each copy's test orders (>= 8) seen by its own fire signal detour within 1 s, same side
#   F2  relay: >= 90 % of each copy's sent broadsides (>= 8) ordered on the other copy's ghost within 2 s, same side
#   F3  the ghost fired: each copy's ghost fire signals over S reach >= 90 % of its ghost orders (>= 8)
#   C   0 crash contexts;  L  S-link PASS with the L6 reload exception
#   Reported, not judged: ghost hits dropped, whether cannonballs and smoke show (the owner's eye: no frames in S), the
#   side numbering of a real pad broadside (the rig fires nothing by pad).
#   Run 1 (a4638b9 build 72D5D960): FAIL on L and F3. PASS: V, C, F1 20/20 and 20/20, F2 20/20 and 20/20. F3: the guest's
#   ghost fired 20 of 20; the host's 17 of 20 orders in S (its signal count per order line), none from 507 s on, as the
#   ships drifted apart with no inputs (the host's ghost was unspawned 581 s, ~1 km). L: L6, the host's map held open 56 s
#   by sea_route's assumed-target check in ft2 (fixed in dfb92ed: the exit-hint check closes it at once).
#   Amendment 1 (before run 2; bars unchanged): the rig adds -Follow (each ship steers toward the other beyond 200 m) with
#   one 'more sail' each at S start, so the ships stay together; sea_route as of dfb92ed; S-link 20 min (run 1's 15 min
#   ended during ft3: 'both alive False' was S-link closing the copies, no crash).
#   Run 2 (5f6c781 build F9102076, amendment 1): FAIL, not informative: the host's game sat in a menu from S+47 s for 6 min
#   (only its net thread logged; sea_route's B closed it in F), so the host fired 3 tests and the guest ordered 3. The guest
#   side held: F1 20/20. -Follow kept the ships 31-359 m apart.
#   Amendment 2 (before run 3; bars unchanged): the rig taps B on a copy whose player frames stall 20 s in S.
#   Run 3: PASS (docs/v2/STATUS.md). Run 4 (2026-12-06, ccaa7cb build 262e2caf, amendment 2): FAIL on F2 (guest -> host
#   9/20) and F3 (host's ghost 8/9), not a sync fault: at S+186 s the host's own test broadside hit AI brig 00800007
#   (900 -> 860), which fired back and sank the host's Jackdaw in 12 s (hull 3145 -> -1 at 573 s, death reload 583 s);
#   every miss is after the sink (no host stream, no ghost). F1 8/8 and 20/20, F2 host -> guest 8/8, L, C, V held.
#   Ships hit by test fire answer it: a test run near AI traffic measures the AI, not the relay.
#   tools\scenarios\S-shipfire.ps1 -Asi ... -Ini v2\AC4Coop.ini -SaveFrom <Havana save>
param(
  [Parameter(Mandatory)][string]$Asi,
  [Parameter(Mandatory)][string]$Ini,
  [Parameter(Mandatory)][string]$SaveFrom,
  [int]$Minutes = 20,
  [string]$Out = $(Join-Path $env:TEMP 'sshipfire'),
  [string]$GameDir = $(if ($env:AC4_GAME_DIR) { $env:AC4_GAME_DIR } else { "D:\SteamLibrary\steamapps\common\Assassin's Creed IV Black Flag" })
)
$ErrorActionPreference = 'Stop'
$runStart = Get-Date   # crash contexts count only when written during this run (pids are reused; S-boot B5 does the same)
$here = Split-Path $MyInvocation.MyCommand.Path; $tools = Split-Path $here; $repo = Split-Path $tools
$rigLog = "$Out`_rig.log"
$rig = Start-Process powershell -ArgumentList @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', "`"$(Join-Path $here 'sea_aboard_rig.ps1')`"", '-Repo', "`"$repo`"", '-SoakSec', '300', '-Pvp', '-Follow') -RedirectStandardOutput $rigLog -WindowStyle Hidden -PassThru
$set = @('Coop.PeerShip=1', 'Coop.ShipReplaySettleMs=15000', 'Coop.PeerShipFire=1', 'Dev.ShipFireTestSec=15', 'Pilot.KeepFocus=1')
$link = & (Join-Path $here 'S-link.ps1') -Asi $Asi -Ini $Ini -Minutes $Minutes -GameDir $GameDir -SaveFrom $SaveFrom -Set $set
if (-not $rig.WaitForExit(60000)) { $rig | Stop-Process -Force }
$link | Select-Object -Last 6
$rigOut = @(Get-Content $rigLog -ErrorAction SilentlyContinue); $rigOut
$m = $link | Select-String '^host (\d+) join (\d+)' | Select-Object -First 1
if (-not $m) { 'S-shipfire FAIL (no S-link roles)'; return }
$hid = $m.Matches[0].Groups[1].Value; $gid = $m.Matches[0].Groups[2].Value
$lh = Join-Path $GameDir "phase1_log_$hid.txt"; $lj = Join-Path $GameDir "phase1_log_$gid.txt"
Select-String -Path $lh, $lj -Pattern '\[ShipFire\] (on|fire signal)|\[Pvp\] on' | ForEach-Object { "$(Split-Path $_.Path -Leaf): $($_.Line)" }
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
  "S-shipfire L: " + (($r.GetEnumerator() | ForEach-Object { "$($_.Key)=$($_.Value)" }) -join ' ') + " (crash contexts $crash)"
  if (-not $r.C) { 'S-shipfire FAIL (crash context)' } else { 'S-shipfire INVALID (the rig did not reach phases S and F)' }
  return
}
$j = @(& py -3.14 (Join-Path $tools 'shipfire_judge.py') $lh $lj $s.Groups[2].Value $f.Groups[2].Value $s.Groups[1].Value $f.Groups[1].Value)
$j
$jl = "$($j | Select-Object -Last 1)"
foreach ($n in 'F1', 'F2', 'F3') { $r[$n] = [regex]::Match($jl, "\b$n=(\w+)").Groups[1].Value -eq 'True' }
"S-shipfire L: " + (($r.GetEnumerator() | ForEach-Object { "$($_.Key)=$($_.Value)" }) -join ' ') + " (crash contexts $crash)"
$falses = @($r.Values | Where-Object { $_ -is [bool] -and -not $_ }).Count
$verdict = if (-not $r.C) { 'FAIL' } elseif (-not $r.V) { 'INVALID (not at sea)' } elseif ($falses) { 'FAIL' } else { 'PASS' }
"S-shipfire " + $verdict
