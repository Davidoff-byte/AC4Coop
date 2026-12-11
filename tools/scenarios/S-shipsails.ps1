# S-shipsails: do the host's AI ships show the same sail state on the guest? ([Coop] ShipSails; parity.md V1)
# Pre-registered 2026-12-10, before its first run. docs/v2/re/ship-visuals.md R1: a bound hull's own AI navigation writes
# its sail state every frame (sub_1A64880), so the guest showed its local AI's sails, not the host's.
# Run: S-link (-Minutes 18; was 10 before run 1: the route can take 8 min, S-crewdeck amendment 4) from the Havana boot save, every default, plus Coop.ShipSails=<Arm>, beside
# sea_aboard_rig.ps1 -SoakSec 300 -EWaitSec 30 -Follow (at sea near AI ships). DevTools ASI.
# Read: the guest's last "[Stats] shipsails applied= eq= ne= noComp=" line. eq / ne count drive ticks where a bound hull's
# ShipPhysicComponent +0x314 (as left by the engine's last apply) equals / differs from the host's last sent value.
#   N   eq + ne >= 1000 (else INVALID)
#   V1  arm 1: eq / (eq + ne) >= 0.99 and applied > 0
#   CTL arm 2 (send and measure, apply nothing): ne / (eq + ne) >= 0.05, i.e. the guest's own AI disagrees with the host
#   C   0 crash contexts during the run
# Arm 1 PASS iff N, V1, C. Arm 2 CONTROL OK iff N, CTL (else the bug did not reproduce: arm 1 shows no fix).
# Limit: +0x314 is the engine's field after our input; the cloth drawing it is not checked (UNVERIFIED, ship-visuals.md).
param(
  [Parameter(Mandatory)][string]$Asi,
  [Parameter(Mandatory)][string]$Ini,
  [Parameter(Mandatory)][string]$SaveFrom,
  [Parameter(Mandatory)][ValidateSet(1, 2)][int]$Arm,
  [int]$Minutes = 18,
  [string]$Out = $(Join-Path $env:TEMP 'sshipsails'),
  [string]$GameDir = $(if ($env:AC4_GAME_DIR) { $env:AC4_GAME_DIR } else { "D:\SteamLibrary\steamapps\common\Assassin's Creed IV Black Flag" })
)
$ErrorActionPreference = 'Stop'
$runStart = Get-Date
$here = Split-Path $MyInvocation.MyCommand.Path; $tools = Split-Path $here; $repo = Split-Path $tools
$rigLog = "$Out`_rig.log"
$rig = Start-Process powershell -ArgumentList @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', "`"$(Join-Path $here 'sea_aboard_rig.ps1')`"", '-Repo', "`"$repo`"", '-SoakSec', '300', '-EWaitSec', '30', '-Follow') -RedirectStandardOutput $rigLog -WindowStyle Hidden -PassThru
$set = @("Coop.ShipSails=$Arm", 'Log.AiFire=1', 'Pilot.KeepFocus=1')   # AiFire: read-only probe riding along (ship-visuals.md R2)
try { $link = & (Join-Path $here 'S-link.ps1') -Asi $Asi -Ini $Ini -Minutes $Minutes -GameDir $GameDir -SaveFrom $SaveFrom -Set $set } catch { if ($rig -and -not $rig.HasExited) { $rig | Stop-Process -Force }; throw }
if (-not $rig.WaitForExit(60000)) { $rig | Stop-Process -Force }
$link | Select-Object -Last 6
$m = $link | Select-String '^host (\d+) join (\d+)' | Select-Object -First 1
if (-not $m) { 'S-shipsails FAIL (no S-link roles)'; return }
$hid = $m.Matches[0].Groups[1].Value; $gid = $m.Matches[0].Groups[2].Value
$lh = Join-Path $GameDir "phase1_log_$hid.txt"; $lj = Join-Path $GameDir "phase1_log_$gid.txt"
$crash = @(Get-ChildItem $GameDir -Filter 'AC4Coop_crashctx_*.txt' -ErrorAction SilentlyContinue | Where-Object { $_.Name -like "AC4Coop_crashctx_$hid`_*" -or $_.Name -like "AC4Coop_crashctx_$gid`_*" } | Where-Object LastWriteTime -ge $runStart)
$keep = Join-Path $repo "local\shipsails-arm$Arm-$(Get-Date -Format yyyyMMdd-HHmmss)"
New-Item -ItemType Directory -Force $keep | Out-Null
Copy-Item $lh, $lj $keep -ErrorAction SilentlyContinue; $crash | Copy-Item -Destination $keep -ErrorAction SilentlyContinue
$cfg = @($lh, $lj | ForEach-Object { Select-String -Path $_ -Pattern '\[Config\] . \[Coop\] ShipSails=(\d+)' | Select-Object -First 1 | ForEach-Object { $_.Matches[0].Groups[1].Value } })
"ShipSails read: $($cfg -join ', ') (want $Arm)"
$st = Select-String -Path $lj -Pattern '\[Stats\] shipsails applied=(\d+) eq=(\d+) ne=(\d+) noComp=(\d+)' | Select-Object -Last 1
if (-not $st) { "S-shipsails arm $Arm INVALID (no shipsails stats on the guest)"; return }
$g = $st.Matches[0].Groups; $ap = [int64]$g[1].Value; $eq = [int64]$g[2].Value; $ne = [int64]$g[3].Value; $nc = [int64]$g[4].Value
$n = $eq + $ne; $fe = if ($n) { $eq / $n } else { 0 }
"guest: applied=$ap eq=$eq ne=$ne noComp=$nc -> eq fraction $([math]::Round($fe, 4)); crash contexts $($crash.Count); logs in $keep"
if (@($cfg | Where-Object { $_ -eq "$Arm" }).Count -ne 2) { "S-shipsails arm $Arm INVALID (ShipSails not read as $Arm on both copies)"; return }
if ($n -lt 1000) { "S-shipsails arm $Arm INVALID (N=$n < 1000)"; return }
if ($Arm -eq 1) { "S-shipsails arm 1 " + $(if ($fe -ge 0.99 -and $ap -gt 0 -and $crash.Count -eq 0) { 'PASS' } else { 'FAIL' }) }
else { "S-shipsails arm 2 " + $(if ((1 - $fe) -ge 0.05) { 'CONTROL OK' } else { 'CONTROL BAD (the guest already agreed with the host)' }) }
