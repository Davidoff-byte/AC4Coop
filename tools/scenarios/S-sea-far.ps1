# S-sea-far (probe, 2026-11-30): who removes the partner's ghost far away, and does the guest's weather follow the host's?
# Not a PASS/FAIL scenario: it reports. S-link with the S-sea-aboard config plus Coop.PeerShipRangeM=6000 (our own range
# gate out of the way) and Coop.WorldWeather=1, beside sea_aboard_rig.ps1 -Far: both copies to sea, then the host raises
# full sail and sails straight off for SoakSec (default 300 s); the guest stays. DevTools build (the world-remove probe).
# Reports (from the logs): the probe lines "[PeerShip] ghost world-removed (0x005A8AC0) from <return addresses> dist N",
# the ghost builds / losses with the distance, the wheel lines (own wheel's local rotation vs steering), and the weather
# lines (requests, and the guest's current preset vs the host's).
param(
  [Parameter(Mandatory)][string]$Asi,
  [Parameter(Mandatory)][string]$Ini,
  [Parameter(Mandatory)][string]$SaveFrom,
  [int]$SoakSec = 300,
  [switch]$KeepFar,               # run 2: Coop.PeerShipKeepFar=1
  [int]$Minutes = 16,
  [string]$Out = $(Join-Path $env:TEMP 'sseafar'),
  [string]$GameDir = $(if ($env:AC4_GAME_DIR) { $env:AC4_GAME_DIR } else { "D:\SteamLibrary\steamapps\common\Assassin's Creed IV Black Flag" })
)
$ErrorActionPreference = 'Stop'
$runStart = Get-Date   # crash contexts count only when written during this run (pids are reused; S-boot B5 does the same)
$here = Split-Path $MyInvocation.MyCommand.Path; $tools = Split-Path $here; $repo = Split-Path $tools
$rigLog = "$Out`_rig.log"
$rig = Start-Process powershell -ArgumentList @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', "`"$(Join-Path $here 'sea_aboard_rig.ps1')`"", '-Repo', "`"$repo`"", '-SoakSec', "$SoakSec", '-Far') -RedirectStandardOutput $rigLog -WindowStyle Hidden -PassThru
$set = @('Coop.PeerShip=1', 'Coop.PeerShipDeck=1', 'Coop.PeerShipWater=1', 'Coop.PeerShipSails=1', 'Coop.ShipReplaySettleMs=15000',
         'Coop.PeerShipRangeM=6000', 'Coop.WorldWeather=1', 'Pilot.KeepFocus=1')
if ($KeepFar) { $set += 'Coop.PeerShipKeepFar=1' }
$link = & (Join-Path $here 'S-link.ps1') -Asi $Asi -Ini $Ini -Minutes $Minutes -GameDir $GameDir -SaveFrom $SaveFrom -Set $set
if (-not $rig.WaitForExit(60000)) { $rig | Stop-Process -Force }
$link | Select-Object -Last 6
Get-Content $rigLog -ErrorAction SilentlyContinue
$m = $link | Select-String '^host (\d+) join (\d+)' | Select-Object -First 1
if (-not $m) { 'S-sea-far: no S-link roles'; return }
$hid = $m.Matches[0].Groups[1].Value; $gid = $m.Matches[0].Groups[2].Value
foreach ($id in $hid, $gid) {
  $l = Join-Path $GameDir "phase1_log_$id.txt"
  "== $(if ($id -eq $hid) { 'host' } else { 'guest' }) $id"
  Select-String -Path $l -Pattern '\[PeerShip\] (ghost of peer|ghost world-removed|world-remove probe|keep far)|\[Weather\]' | Select-Object -First 40 | ForEach-Object { $_.Line }
  "ghost track, last lines:"; Select-String -Path $l -SimpleMatch '[PeerShip] track ghost' | Select-Object -Last 3 | ForEach-Object { $_.Line }
  Select-String -Path $l -Pattern '\[Stats\] weather' | Select-Object -Last 2 | ForEach-Object { $_.Line }
  "wheel lines: $(@(Select-String -Path $l -SimpleMatch '[PeerShip] wheel self').Count)"
  Select-String -Path $l -SimpleMatch '[PeerShip] wheel self' | Select-Object -First 3 | ForEach-Object { $_.Line }
}
$crash = @(Get-ChildItem $GameDir -Filter 'AC4Coop_crashctx_*.txt' -ErrorAction SilentlyContinue | Where-Object { $_.Name -like "AC4Coop_crashctx_$hid`_*" -or $_.Name -like "AC4Coop_crashctx_$gid`_*" } | Where-Object LastWriteTime -ge $runStart).Count
"S-sea-far done (crash contexts $crash)"
