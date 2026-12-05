# S-board-ghost ([Coop] WalkPartnerShip: the guest stands on the host's ghost Jackdaw while the host sails, carried with
# it, then leaves it). Pre-registered 2026-12-01, before its first run (docs/v2/design/walk-partner-ship.md section 4).
# S-link from the Havana boot save with Coop.PeerShip=1, Coop.ShipReplaySettleMs=15000, Coop.PeerShipDeck=1,
# Coop.PeerShipWater=1, Coop.PeerShipSails=1 (the S-sea-aboard set: the host's body on the ghost's deck makes the deck
# path write the ghost, the case the one-writer rule covers), Coop.WalkPartnerShip=1, beside board_ghost_rig.ps1: both to
# sea, 60 s, the guest leaves its wheel, the host sails at one sail step, the guest is put on the host's ghost (DevTools
# pilot `teleport --board`), 70 s, then put into the sea 14 m off the ghost's side (`teleport --ghost`), 20 s.
# Judged with tools\board_ghost_judge.py on the guest's log:
#   V    both copies at sea;  P  both pilot commands answered status 0
#   S0   settle: 3-5 s after boarding the guest is on the hull (the mean of those lines in the ghost's frame: |x| <= 6,
#        |y| <= 22, 1 <= z <= 9); that mean is the deck spot
#   W1   hold: every probe line 5-65 s after boarding (>= 100) is within 2.0 m of the deck spot in the ghost's frame
#        (no slide, no fall-through)
#   W2   the ghost moved >= 100 m during W1 (else INVALID: nothing was carried)
#   LV   left, not dragged: 3-15 s after the leave command the guest is >= 10 m (planar, the ghost's frame) from where it
#        was put (the mean of the lines 0-1 s after it), or beyond 60 m of every ghost with riding=-1
#   C    0 crash contexts written in the run;  L  S-link PASS with the L6 reload exception
#   Reported: which path carried (writes native / kick), ride and onShip fractions, exclusions, the deviation profile.
#   tools\scenarios\S-board-ghost.ps1 -Asi ... -Ini v2\AC4Coop.ini -SaveFrom <Havana save>
param(
  [Parameter(Mandatory)][string]$Asi,
  [Parameter(Mandatory)][string]$Ini,
  [Parameter(Mandatory)][string]$SaveFrom,
  [int]$Minutes = 14,
  [string]$GameDir = $(if ($env:AC4_GAME_DIR) { $env:AC4_GAME_DIR } else { "D:\SteamLibrary\steamapps\common\Assassin's Creed IV Black Flag" })
)
$ErrorActionPreference = 'Stop'
$runStart = Get-Date   # crash contexts count only when written during this run (pids are reused; S-boot B5 does the same)
$here = Split-Path $MyInvocation.MyCommand.Path; $tools = Split-Path $here; $repo = Split-Path $tools
$rigLog = Join-Path $env:TEMP 'sboardghost_rig.log'
$rig = Start-Process powershell -ArgumentList @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', "`"$(Join-Path $here 'board_ghost_rig.ps1')`"", '-Repo', "`"$repo`"") -RedirectStandardOutput $rigLog -WindowStyle Hidden -PassThru
# the rig waits for any two copies in the world: if S-link cannot start (the shared rig taken by another session's run),
# stop it at once, or it would drive that run's copies (shared-rig-race-2026-12-01; the ee45acf pattern; before run 1)
try { $link = & (Join-Path $here 'S-link.ps1') -Asi $Asi -Ini $Ini -Minutes $Minutes -GameDir $GameDir -SaveFrom $SaveFrom -Set @('Coop.PeerShip=1', 'Coop.ShipReplaySettleMs=15000', 'Coop.PeerShipDeck=1', 'Coop.PeerShipWater=1', 'Coop.PeerShipSails=1', 'Coop.WalkPartnerShip=1', 'Pilot.KeepFocus=1') } catch { if ($rig -and -not $rig.HasExited) { $rig | Stop-Process -Force }; throw }
if (-not $rig.WaitForExit(60000)) { $rig | Stop-Process -Force }
$link | Select-Object -Last 6
$rigOut = @(Get-Content $rigLog -ErrorAction SilentlyContinue); $rigOut
$m = $link | Select-String '^host (\d+) join (\d+)' | Select-Object -First 1
if (-not $m) { 'S-board-ghost FAIL (no S-link roles)'; return }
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
$r.P = @($rigOut | Where-Object { $_ -match 'pilot: teleport (board|ghost) status=0' }).Count -eq 2
$j = @(& py -3.14 (Join-Path $tools 'board_ghost_judge.py') $lh $lj); $j
$jl = "$($j | Select-Object -Last 1)"
foreach ($n in 'S0', 'W1', 'W2', 'LV') { $r[$n] = [regex]::Match($jl, "\b$n=(\w+)").Groups[1].Value -eq 'True' }
"S-board-ghost L: " + (($r.GetEnumerator() | ForEach-Object { "$($_.Key)=$($_.Value)" }) -join ' ') + " (crash contexts $crash)"
$falses = @($r.Values | Where-Object { $_ -is [bool] -and -not $_ }).Count
$verdict = if (-not $r.C) { 'FAIL' } elseif (-not $r.V) { 'INVALID (not at sea)' } elseif (-not $r.P) { 'INVALID (a pilot command was not answered 0)' } elseif (-not $r.W2 -and $r.S0) { 'INVALID (the ghost did not move 100 m)' } elseif ($falses) { 'FAIL' } else { 'PASS' }
"S-board-ghost " + $verdict
