# S-fortcapture-owner ([Coop] FortCapture on the owner's own save). Pre-registered 2026-12-06, before its first run.
# Why: S-fortcapture runs 1-3 (Havana save) could not stage a land capture (a teleport onto that fort's ground reloaded
# the world; run 3 the host never turned the fort friendly). The owner's save (S-link with no -SaveFrom) is mid-capture
# of the naval fort at about (-4040, 4050): the defences are already down and the HUD reads "kill the fort's officers 0/1".
# S-link with Coop.PeerShip=1, Coop.ShipReplaySettleMs=15000, Coop.Forts=1, Coop.FortCapture=1 (no dev tower hits),
# beside fortcapture_owner_rig.ps1: the host leaves its wheel, is teleported onto the fort's yard and kills every
# non-crew character within 60-180 m (pilot lifehit; the officer is not identified, so all of them); the guest stays at
# its wheel ~360 m away; then 150 s observed.
# Judged with tools\fortcapture_judge.py, checks and bars unchanged from S-fortcapture:
#   K0  precondition: the fort's naval end logged on both copies before K (census destroyed 1, FortIsDestroyed 1)
#   K1  the host's fort turned friendly in K..F;  K2  the guest's fort friendly within 30 s of the host's
#   K3  the guest logged the outcome of the host's capture message;  C0  the guest's fort hostile from K until then
#   C   0 crash contexts;  L  S-link PASS with the L6 reload exception
# Verdict: PASS iff K0-K3, C0, C, L; INVALID if K0 or K1 fails (the rig did not stage a capture on the host).
#   Run 1 (play73 asi 9d5f3631): INVALID (K0 and K1 False): the census saw no FortTowerManager on either copy all run
#   (defences down: none in the world); the kills took the officer (HUD: "reach the war room"), the rig went no further.
#   Recon (same build, by hand): war room door B, the Commander's death plays the capture; then a new manager is in the
#   world friendly 1, destroyed 0, but the mod sent nothing (its rule needed the fort seen hostile first) and the guest
#   has no manager to apply to. Fixed in sync/forts (first sight friendly ashore within 250 m is a capture; a received
#   capture with no manager is kept and applied when that fort shows hostile).
#   Amendment 1 (before run 2): the rig adds phase R (war room door, B, the Commander); the judge runs in owner mode:
#   K0 = forts=0 on both copies before K, K1 unchanged, KS = capture sent ok within 10 s of K1, K3 unchanged, K2 / C0 n/a.
#   Verdict: PASS iff K0, K1, KS, K3, C, L; INVALID if K0 or K1 fails. Negative control (recon logs, old build): K0 K1
#   True, KS False, K3 False.
#   Run 2 (play74 asi d704ae13): FAIL on KS only: K0 13/13 and 10/10, K1 (the host's census friendly after the Commander),
#   K3 (the guest: "no fort here (kept ...)" after 60 s), capture sent ok 1, L, C 0; the send was logged 2 us BEFORE the
#   census line of the same pass and KS's window was one-sided. Amendment 2 (before run 3): KS within 10 s either side.
#   Re-read under amendment 2, run 2 would pass; that is post hoc, so run 3 decides.
#   tools\scenarios\S-fortcapture-owner.ps1 -Asi ... -Ini v2\AC4Coop.ini
# Run 3 (play75 asi f00b221e): INVALID (K1 False, KS False; K0 True, L True, 0 crash contexts): the host's Jackdaw had
# drifted from (-4362, 4000) to (-4040, 4124) before phase K, so every yard character was inside the 150 m crew exclusion:
# K killed 0, the officer lived, and the war room's 11 kills captured nothing. Amendment 3 (after run 3, before run 4;
# rig infrastructure, no check changed): a drifted Jackdaw is put back at its save spot before the start spots are read.
# Run 4 (play75 asi f00b221e): INVALID (K1, KS, K3 False; K0 True; L False (L5/L6: the host's tick stopped); 0 crash
# contexts). The capture itself happened on the host: 46 yard kills (officer included), 1 Commander kill in the war room,
# then the capture's world map with "saving..." and the fort icon green (frames sfortowner_after/host). The rig's one B
# tap came ~2 s before the map opened; the host stayed on the map to the end, and the mod's tick does not run there
# (last tick 272.8 s), so no census saw the fort and nothing was sent. Amendment 4 (after run 4, before run 5; rig
# infrastructure, no check changed): wait for the tick to stop, then tap B until it runs again.
# Run 5 (play75): INVALID (K1, KS, K3 False; K0, L True; 0 crash contexts). 45 yard kills took the officer (HUD "reach
# the war room"), but the one B tap at the door opened nothing: 0 characters within 20 m, no Commander, no capture.
# Amendment 5 (after run 5, before run 6; rig infrastructure, no check changed): the door tap repeats until the room
# scan finds someone (at most 5).
# Run 6 (play75 asi f00b221e): FAIL on L only. K0, K1, KS, K3 True, 0 crash contexts: 48 yard kills, the door opened on
# tap 1 (8 characters), the Commander (Templar) killed; the host's census saw the new fort friendly and sent "capture
# sent type 2 factions 0 ok 1" 2 us before K1; the guest kept it ("no fort here (kept: applied when it shows hostile
# here)"). L: one guest stall (B@262.563, recs 0 over 5 s) while the capture's world map paused the host's game
# (15:25:14, closed by B tap 1); no reload follows, so the L6 reload exception does not cover it. Not re-run: the capture
# always opens that map. Open: a copy paused by a map or menu stops its stream (the partner's puppet freezes); whether L6
# should excuse a pause is the owner's call, not changed here.
param(
  [Parameter(Mandatory)][string]$Asi,
  [Parameter(Mandatory)][string]$Ini,
  [int]$Minutes = 14,
  [string]$Out = $(Join-Path $env:TEMP 'sfortowner'),
  [string]$GameDir = $(if ($env:AC4_GAME_DIR) { $env:AC4_GAME_DIR } else { "D:\SteamLibrary\steamapps\common\Assassin's Creed IV Black Flag" })
)
$ErrorActionPreference = 'Stop'
$runStart = Get-Date
$here = Split-Path $MyInvocation.MyCommand.Path; $tools = Split-Path $here; $repo = Split-Path $tools
$rigLog = "$Out`_rig.log"
$rig = Start-Process powershell -ArgumentList @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', "`"$(Join-Path $here 'fortcapture_owner_rig.ps1')`"", '-Repo', "`"$repo`"", '-LockTag', "`"$Asi`"") -RedirectStandardOutput $rigLog -WindowStyle Hidden -PassThru
$set = @('Coop.PeerShip=1', 'Coop.ShipReplaySettleMs=15000', 'Coop.Forts=1', 'Coop.FortCapture=1', 'Pilot.KeepFocus=1')
try { $link = & (Join-Path $here 'S-link.ps1') -Asi $Asi -Ini $Ini -Minutes $Minutes -GameDir $GameDir -Set $set }
catch { if (-not $rig.HasExited) { $rig | Stop-Process -Force }; "$('S-fortcapture-owner') INVALID (S-link threw: $_)"; return }   # never leave the rig waiting
if (-not $rig.WaitForExit(60000)) { $rig | Stop-Process -Force }
$link | Select-Object -Last 6
$rigOut = @(Get-Content $rigLog -ErrorAction SilentlyContinue); $rigOut
$m = $link | Select-String '^host (\d+) join (\d+)' | Select-Object -First 1
if (-not $m) { 'S-fortcapture-owner FAIL (no S-link roles)'; return }
$hid = $m.Matches[0].Groups[1].Value; $gid = $m.Matches[0].Groups[2].Value
$lh = Join-Path $GameDir "phase1_log_$hid.txt"; $lj = Join-Path $GameDir "phase1_log_$gid.txt"
Select-String -Path $lh, $lj -Pattern '\[Fort\] (on|capture on)' | ForEach-Object { "$(Split-Path $_.Path -Leaf): $($_.Line)" }
$crash = @(Get-ChildItem $GameDir -Filter 'AC4Coop_crashctx_*.txt' -ErrorAction SilentlyContinue | Where-Object { $_.Name -like "AC4Coop_crashctx_$hid`_*" -or $_.Name -like "AC4Coop_crashctx_$gid`_*" } | Where-Object LastWriteTime -ge $runStart).Count
function PhaseLines($name) { [regex]::Match("$($rigOut | Where-Object { $_ -like "phase $name at*" })", 'guestLogLine (\d+) hostLogLine (\d+)') }
$k = PhaseLines 'K'; $f = PhaseLines 'F'
$r = [ordered]@{ L = [bool]($link | Select-String '^S-link PASS') }
$ll = "$($link | Select-String '^S-link L: ' | Select-Object -Last 1)"
if (-not $r.L -and $ll -match 'L6=False' -and $ll -notmatch 'L[1-5]=False') {
  $l6r = @(& py -3.14 (Join-Path $tools 'link_l6_reload.py') $lh $lj); $l6r
  $r.L = "$($l6r | Select-Object -Last 1)" -match '^L6R=True'
}
$r.C = $crash -eq 0
if (-not $k.Success -or -not $f.Success) {
  "S-fortcapture-owner L: " + (($r.GetEnumerator() | ForEach-Object { "$($_.Key)=$($_.Value)" }) -join ' ') + " (crash contexts $crash)"
  if (-not $r.C) { 'S-fortcapture-owner FAIL (crash context)' } else { 'S-fortcapture-owner INVALID (the rig did not reach phases K and F)' }
  return
}
$j = @(& py -3.14 (Join-Path $tools 'fortcapture_judge.py') $lh $lj $k.Groups[2].Value $f.Groups[2].Value $k.Groups[1].Value $f.Groups[1].Value 'owner')
$j
$jl = "$($j | Select-Object -Last 1)"
foreach ($n in 'K0', 'K1', 'KS', 'K3') { $r[$n] = [regex]::Match($jl, "\b$n=(\w+)").Groups[1].Value -eq 'True' }
"S-fortcapture-owner L: " + (($r.GetEnumerator() | ForEach-Object { "$($_.Key)=$($_.Value)" }) -join ' ') + " (crash contexts $crash)"
$falses = @($r.Values | Where-Object { $_ -is [bool] -and -not $_ }).Count
$verdict = if (-not $r.C) { 'FAIL' } elseif (-not $r.K0 -or -not $r.K1) { 'INVALID (the towers did not fall or the host did not capture)' } elseif ($falses) { 'FAIL' } else { 'PASS' }
"S-fortcapture-owner " + $verdict
