# S-pvp-fire ([Coop] PvpShips with real cannon fire: a real broadside's hits on the partner's ghost damage the partner's own
# ship). Pre-registered 2026-12-06, before its first run. S-sea-pvp run 1 PASS used the mod's test hits only; real fire was
# untested. S-link from the Havana boot save with Coop.PvpShips=1, Coop.PeerShipFire=1, Coop.ShipReplaySettleMs=15000 and
# Dev.ShipFireTestSec=10 (each copy orders its own Jackdaw's real broadside every 10 s, sides 0-3 in turn; the engine's own
# order sub_11D4A50), beside pvp_fire_rig.ps1: both to sea, W 60 s, S 240 s with the host's Jackdaw kept 45 m beside the
# guest's (the guest's ship on the host's left, then right, every 24 s). Judged with tools\pvpfire_judge.py over S:
#   V    both copies at sea;  RF1 the host sent >= 3 real hits ("[Pvp] hit sent", not the test kind)
#   RF2  >= 90 % of them applied on the guest within 2 s;  RF3 the guest's own hull dropped within 3 s after >= 50 % (>= 3)
#   C    0 crash contexts;  L  S-link PASS with the L6 reload exception
# Amendment 1 (post-hoc, after run 1; docs/v2/evidence/pvp-fire-2026-12-06.md): RF2 one-to-one per hit; RF3 "lower at the
# end of S" -> "no rise of the guest hull within 20 s after an applied hit" (native regen seen 27 s after).
# Verdict: PASS iff V, RF1-RF3, C, L; INVALID if V fails; FAIL otherwise (RF1 alone failing: the broadsides did not hit the
# ghost: the placement, not the sync). Reported: the guest's real hits on the host's ghost; frames %TEMP%\spvpfire_frames.
#   tools\scenarios\S-pvp-fire.ps1 -Asi ... -Ini v2\AC4Coop.ini -SaveFrom <Havana save>
param(
  [Parameter(Mandatory)][string]$Asi,
  [Parameter(Mandatory)][string]$Ini,
  [Parameter(Mandatory)][string]$SaveFrom,
  [int]$Minutes = 14,
  [string]$Out = $(Join-Path $env:TEMP 'spvpfire'),
  [string]$GameDir = $(if ($env:AC4_GAME_DIR) { $env:AC4_GAME_DIR } else { "D:\SteamLibrary\steamapps\common\Assassin's Creed IV Black Flag" })
)
$ErrorActionPreference = 'Stop'
$runStart = Get-Date
$here = Split-Path $MyInvocation.MyCommand.Path; $tools = Split-Path $here; $repo = Split-Path $tools
$rigLog = "$Out`_rig.log"
$rig = Start-Process powershell -ArgumentList @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', "`"$(Join-Path $here 'pvp_fire_rig.ps1')`"", '-Repo', "`"$repo`"") -RedirectStandardOutput $rigLog -WindowStyle Hidden -PassThru
$set = @('Coop.PeerShip=1', 'Coop.ShipReplaySettleMs=15000', 'Coop.PvpShips=1', 'Coop.PeerShipFire=1', 'Dev.ShipFireTestSec=10', 'Pilot.KeepFocus=1')
try { $link = & (Join-Path $here 'S-link.ps1') -Asi $Asi -Ini $Ini -Minutes $Minutes -GameDir $GameDir -SaveFrom $SaveFrom -Set $set }
catch { if (-not $rig.HasExited) { $rig | Stop-Process -Force }; "S-pvp-fire INVALID (S-link threw: $_)"; return }   # never leave the rig waiting
if (-not $rig.WaitForExit(60000)) { $rig | Stop-Process -Force }
$link | Select-Object -Last 6
$rigOut = @(Get-Content $rigLog -ErrorAction SilentlyContinue); $rigOut
$m = $link | Select-String '^host (\d+) join (\d+)' | Select-Object -First 1
if (-not $m) { 'S-pvp-fire FAIL (no S-link roles)'; return }
$hid = $m.Matches[0].Groups[1].Value; $gid = $m.Matches[0].Groups[2].Value
$lh = Join-Path $GameDir "phase1_log_$hid.txt"; $lj = Join-Path $GameDir "phase1_log_$gid.txt"
Select-String -Path $lh, $lj -Pattern '\[Pvp\] on' | ForEach-Object { "$(Split-Path $_.Path -Leaf): $($_.Line)" }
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
  "S-pvp-fire L: " + (($r.GetEnumerator() | ForEach-Object { "$($_.Key)=$($_.Value)" }) -join ' ') + " (crash contexts $crash)"
  if (-not $r.C) { 'S-pvp-fire FAIL (crash context)' } else { 'S-pvp-fire INVALID (the rig did not reach phases S and F)' }
  return
}
$j = @(& py -3.14 (Join-Path $tools 'pvpfire_judge.py') $lh $lj $s.Groups[2].Value $f.Groups[2].Value $s.Groups[1].Value $f.Groups[1].Value)
$j
$jl = "$($j | Select-Object -Last 1)"
foreach ($n in 'RF1', 'RF2', 'RF3') { $r[$n] = [regex]::Match($jl, "\b$n=(\w+)").Groups[1].Value -eq 'True' }
"S-pvp-fire L: " + (($r.GetEnumerator() | ForEach-Object { "$($_.Key)=$($_.Value)" }) -join ' ') + " (crash contexts $crash)"
$falses = @($r.Values | Where-Object { $_ -is [bool] -and -not $_ }).Count
$verdict = if (-not $r.C) { 'FAIL' } elseif (-not $r.V) { 'INVALID (not at sea)' } elseif ($falses) { 'FAIL' } else { 'PASS' }
"S-pvp-fire " + $verdict
