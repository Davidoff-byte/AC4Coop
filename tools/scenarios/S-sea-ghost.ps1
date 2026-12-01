# S-sea-ghost (phase 4b, docs/v2/design/phase4-sea.md): each player's Jackdaw on the other copy. Runs S-link with the
# shipped config plus Coop.PeerShip=1 from the Havana boot save beside sea_ghost_rig.ps1 (both copies to sea, 60 s, then
# 240 s measured while the host sails and turns), and judges phase S with tools\peership_judge.py.
# Pre-registered 2026-11-30, before its first run. The plan's bar ("ghost jitter <= 1 %") follows phase 4a's revision:
# no jerkier than the engine's own ship, with the same metric over the same window.
#   V   both copies at sea (the rig's "at sea host|guest: yes")
#   P1  build: each copy has its ghost (an engine-built Jackdaw for the other's stream) on >= 90 % of its S stats lines
#   P2  jitter: on the guest, its ghost of the host's sailing Jackdaw has <= max(1 %, the host's own Jackdaw) of frames
#       over 15 m/s^2 in S. Both use the 4a corrected pairing: the ghost read is paired with its write's tick; the host's
#       own ship read is paired with the previous tick
#   P3  pops: 0 guest ghost steps over 1 m between frames in S
#   P4  identity: the guest's ghost at host time t within 1.0 m (mean, >= 100 pairs) of the host's Jackdaw at
#       t - PeerShipDelayMs ("[PeerShip] track" lines, the host's linearly interpolated)
#   C   0 crash contexts on either copy
#   L   S-link PASS, with the L6 reload exception (tools\link_l6_reload.py)
#   Not in this slice: the deck puppet (slip), keel in the water, sails / helm state, the 10 min alive bar.
#   tools\scenarios\S-sea-ghost.ps1 -Asi bin\v2\DevTools\AC4Coop.asi -Ini v2\AC4Coop.ini -SaveFrom <Havana save>
param(
  [Parameter(Mandatory)][string]$Asi,
  [Parameter(Mandatory)][string]$Ini,
  [Parameter(Mandatory)][string]$SaveFrom,
  [int]$Minutes = 12,
  [string]$Out = $(Join-Path $env:TEMP 'sseaghost'),
  [string]$GameDir = $(if ($env:AC4_GAME_DIR) { $env:AC4_GAME_DIR } else { "D:\SteamLibrary\steamapps\common\Assassin's Creed IV Black Flag" })
)
$ErrorActionPreference = 'Stop'
$runStart = Get-Date   # crash contexts count only when written during this run (pids are reused; S-boot B5 does the same)
$here = Split-Path $MyInvocation.MyCommand.Path; $tools = Split-Path $here; $repo = Split-Path $tools
$rigLog = "$Out`_rig.log"
$rig = Start-Process powershell -ArgumentList @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', "`"$(Join-Path $here 'sea_ghost_rig.ps1')`"", '-Repo', "`"$repo`"") -RedirectStandardOutput $rigLog -WindowStyle Hidden -PassThru
$set = @('Coop.PeerShip=1', 'Pilot.KeepFocus=1')
$link = & (Join-Path $here 'S-link.ps1') -Asi $Asi -Ini $Ini -Minutes $Minutes -GameDir $GameDir -SaveFrom $SaveFrom -Set $set
if (-not $rig.WaitForExit(60000)) { $rig | Stop-Process -Force }
$link | Select-Object -Last 6
$rigOut = @(Get-Content $rigLog -ErrorAction SilentlyContinue); $rigOut
$m = $link | Select-String '^host (\d+) join (\d+)' | Select-Object -First 1
if (-not $m) { 'S-sea-ghost FAIL (no S-link roles)'; return }
$hid = $m.Matches[0].Groups[1].Value; $gid = $m.Matches[0].Groups[2].Value
$lh = Join-Path $GameDir "phase1_log_$hid.txt"; $lj = Join-Path $GameDir "phase1_log_$gid.txt"
Select-String -Path $lh, $lj -Pattern '\[PeerShip\] (ghost|on)' | ForEach-Object { "$(Split-Path $_.Path -Leaf): $($_.Line)" }
$crash = @(Get-ChildItem $GameDir -Filter 'AC4Coop_crashctx_*.txt' -ErrorAction SilentlyContinue | Where-Object { $_.Name -like "AC4Coop_crashctx_$hid`_*" -or $_.Name -like "AC4Coop_crashctx_$gid`_*" } | Where-Object LastWriteTime -ge $runStart).Count
$s = [regex]::Match("$($rigOut | Where-Object { $_ -like 'phase S at*' })", 'guestLogLine (\d+) hostLogLine (\d+)')
$e = [regex]::Match("$($rigOut | Where-Object { $_ -like 'phase E at*' })", 'guestLogLine (\d+) hostLogLine (\d+)')
$r = [ordered]@{ L = [bool]($link | Select-String '^S-link PASS') }
$ll = "$($link | Select-String '^S-link L: ' | Select-Object -Last 1)"
if (-not $r.L -and $ll -match 'L6=False' -and $ll -notmatch 'L[1-5]=False') {
  $l6r = @(& py -3.14 (Join-Path $tools 'link_l6_reload.py') $lh $lj); $l6r
  $r.L = "$($l6r | Select-Object -Last 1)" -match '^L6R=True'
}
$r.C = $crash -eq 0
$r.V = ("$rigOut" -match 'at sea host: yes') -and ("$rigOut" -match 'at sea guest: yes')
if (-not $s.Success -or -not $e.Success) {
  "S-sea-ghost L: " + (($r.GetEnumerator() | ForEach-Object { "$($_.Key)=$($_.Value)" }) -join ' ') + " (crash contexts $crash)"
  if (-not $r.C) { 'S-sea-ghost FAIL (crash context)' } else { 'S-sea-ghost INVALID (the rig did not reach phases S and E)' }
  return
}
$j = @(& py -3.14 (Join-Path $tools 'peership_judge.py') $lh $lj $s.Groups[2].Value $e.Groups[2].Value $s.Groups[1].Value $e.Groups[1].Value 250)
$j
$jl = "$($j | Select-Object -Last 1)"
foreach ($n in 'P1', 'P2', 'P3', 'P4') { $r[$n] = [regex]::Match($jl, "\b$n=(\w+)").Groups[1].Value -eq 'True' }
"S-sea-ghost L: " + (($r.GetEnumerator() | ForEach-Object { "$($_.Key)=$($_.Value)" }) -join ' ') + " (crash contexts $crash)"
$verdict = if (-not $r.C) { 'FAIL' } elseif (-not $r.V) { 'INVALID (not at sea)' } elseif ($r.Values -contains $false) { 'FAIL' } else { 'PASS' }
"S-sea-ghost " + $verdict
