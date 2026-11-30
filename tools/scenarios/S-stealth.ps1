# S-stealth (docs/v2/design/coop-model.md 3D, R-own-3b): a guard near the guest detects the guest natively. Runs S-link with
# the shipped ownership stack (Avatar=2, Guards=2, GuardKeyBind=1, ReplicaSpawn=1, the five 3C keys at 1), Coop.OwnNear=<Arm>
# and Log.Detect=1 from the Havana boot save beside stealth_rig.ps1, then judges the provoker's phase S with
# tools\stealth_judge.py. Pre-registered 2026-11-30, before the first run (owner: "you choose" between the spec's host-side
# trigger and the nearer-player hand-over; the soldiers at (33, -75) are not hostile on sight to a calm player, v1
# conflict-gate 2026-11-17, so the provoker makes its own player wanted with the engine's own level-4 notoriety call).
# t_in = the provoker's arrival 6 m from the target soldier (its "[Pilot] teleport ... host T us" line). A native reaction =
# a guard the provoker owns on its own copy whose detection starts on its player ("[Own] detect K start: role owner,
# target our player") or whose fight focuses it ("[Own] engage K by its focus on us, role owner").
#  arm 1 (OwnNear=1):
#   V   context valid: the guest's notoriety level >= 1 after the call, the host >= 15 m from the target through S, and the
#       guest's teleport line in its window; else INVALID
#   D1  hand-over before the reaction: the guard of the guest's first native reaction was given to the guest by a near
#       claim ("[Own] transfer K -> peer 1 (near claim)" in the host's window) before it
#   D2  native detection on the guest: that first native reaction comes <= 5 s after t_in
#   D3  one simulator: tools\own_overlap.py finds 0 keys owned on both copies at once
#  arm 0 (OwnNear=0, the negative control, same choreography):
#   N1  no native reaction on the guest's copy within 20 s of t_in and no near claim on either copy (the guards stay
#       host-owned: replicas on the guest, and on the host they look only at the host's player)
#  -Baseline (the host alone, a context check with no verdict on the feature; arm 1 flags): the host is wanted and walks in,
#   the guest stays 40 m off. B1: the host's own first native reaction <= 5 s after its t_in. If B1 fails, D2's 5 s bar
#   (the spec's) is recorded as wrong for this context and revised, pre-registered, before the next arm 1 run.
#  L   S-link PASS, with S-combat-own's reload exception for L6 (tools\link_l6_reload.py): a wanted player the guards
#      kill reloads its checkpoint
#  Revised 2026-11-30 after baseline run B-1 (DevTools 19D5ECFF; B-1 stands as judged: B1 FAIL), before the first arm 1
#   run: the host was wanted (level 0 -> 4) and stood 7.4 m from the target 25 s; no detection start fired (0 in the whole
#   log, hook installed) and no focus engage was logged, but the target guard 0x16, owned by the host, hit the host's
#   player 4.17 s after t_in (and once in phase A, 2.8 s after the host arrived 4 m from it, before any notoriety: this
#   spot's guards attack a player who comes near, wanted or not; why is UNVERIFIED). So the attack is the native reaction
#   here. From arm 1 run 1 the native reaction also counts a hit on the provoker's player by a guard it owns ("[Own] our
#   player hit (n) by X = K (owner)"); every check above is otherwise unchanged (D1 the same guard, D2 <= 5 s, N1 20 s).
#  Choreography v2 (2026-11-30, after arm 1 run 1, before baseline B-2 and arm 1 run 2; B-1 and run 1 stand as judged:
#   B1 FAIL, run 1 FAIL on D1/D2): in B-1 and run 1 the host arrived 4 m from the group in phase A and was hit ~2.5-3 s
#   later; the group then fought the host for the rest of the run (run 1: 0x1A hit it again in S at 16-19 m), so B-1's
#   "reaction" was that fight, not the context, and a running fight blocks detection starts (v1 fight-target-drop
#   2026-11-14). In run 1 the guest jumped from 40 m to 6 m and 0x16 came to it 1.15 s later, with its AI off during the
#   arrival; walking in, the near rule fires at <= 30 m, seconds before a player is 6 m away. So: phase A puts the host
#   15 m from the group (never nearer before S); in S the provoker goes to 14 m from the target first (t_step), waits
#   4 s, then to 6 m (t_in). Reactions count from t_step (a detection may start at 14 m); D2 = the first one <= t_in + 5 s;
#   N1 = none from t_step to t_in + 20 s. D1, D3, V, L and the baseline's B1 unchanged.
#  Context fix (2026-11-30, after baseline B-2, before B-3; B-2 stands as judged: B1 FAIL, one hit at +19.1 s, 0 detection
#   starts): "notoriety max" set the naval level. IDA: type 1 is naval (its validator sub_1271A30 checks the player's
#   ship; the boarding choice sub_130CA30 reads it); type 0 is land, levels 0..3 (sub_191CC80). From B-3 the command
#   sets the land level to 3 (type 0, points 0, as the engine's own non-naval path sub_1276F20 does); V reads that level.
#  Context v3 (2026-11-30, after B-4: B1 FAIL with land level 3, 0 reactions in 25 s at 6.9 m; B-3 INVALID; all stand as
#   judged), before its first run. Static (two read-only IDA passes): no soldier-AI reader of the land level was found and
#   CanReact sub_1076110 / the CRLDetect start sub_131EF30 call no notoriety code; v1's X2 round 3 (2026-11-10) found
#   Havana rooftop guards detect a player on their roof on sight. So tools\scenarios\stealth_roof_rig.ps1 replaces
#   stealth_rig.ps1: both players on the street near the roof at (-137.06, -56.75); target T = the rooftop fighter
#   (z >= 15 m) nearest it; the host on the street 22-35 m (planar) from T, the guest 33-50 m; the provoker steps onto T's
#   roof 12-14 m from T (t_step), 4 s, then ~8 m (t_in). No notoriety. Changes to the checks:
#   V    = the host >= 15 m (planar) from T through S and the provoker's two roof teleports in its window
#   a native reaction also counts v1's measured awareness markers ("[Own] aware K role owner: 7C a -> 8|12" with a != b,
#        or "7E x -> 10"; BhvGenericNPC +0x7C / +0x7E, guardwatch X2 round 3: rooftop detection = 7C 4 -> 12, 7E 10)
#   D2 / N1 count reactions only by guards the provoker did not already own before t_step (one it owned by distance
#        reacting natively is R-own-3 working, not 3D; such reactions are printed as measures)
#   D1, D3, L and the baseline's B1 (the host's own reaction <= 5 s after its t_in) unchanged.
#  -Blind (2026-11-30, before its first run; coop-model.md 3E / R-own-2): Coop.ReplicaBlind=1, so a body this copy drives
#   for another machine's guard gets no player at the three sight sites. Adds RB: 0 detection starts by replica bodies
#   ("[Own] detect K start: role replica") on the provoker's copy in S (without it: 1-12 in each of the 6 v3 runs).
#   Arm 1 keeps D1/D2/D3, arm 0 keeps N1, both keep V and L.
#   tools\scenarios\S-stealth.ps1 -Asi bin\v2\DevTools\AC4Coop.asi -Ini v2\AC4Coop.ini -SaveFrom <Havana save> -Arm 1 [-Baseline]
param(
  [Parameter(Mandatory)][string]$Asi,
  [Parameter(Mandatory)][string]$Ini,
  [Parameter(Mandatory)][string]$SaveFrom,
  [Parameter(Mandatory)][ValidateSet(0, 1)][int]$Arm,
  [switch]$Baseline,
  [switch]$Blind,      # Coop.ReplicaBlind=1 (added 2026-11-30 before its first run)
  [int]$Minutes = 7,
  [string]$Out = $(Join-Path $env:TEMP 'sstealth'),
  [string]$GameDir = $(if ($env:AC4_GAME_DIR) { $env:AC4_GAME_DIR } else { "D:\SteamLibrary\steamapps\common\Assassin's Creed IV Black Flag" })
)
$ErrorActionPreference = 'Stop'
$here = Split-Path $MyInvocation.MyCommand.Path; $tools = Split-Path $here; $repo = Split-Path $tools
$rigLog = "$Out`_rig.log"
$rigArgs = @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', "`"$(Join-Path $here 'stealth_roof_rig.ps1')`"", '-Repo', "`"$repo`"")
if ($Baseline) { $rigArgs += '-Baseline' }
$rig = Start-Process powershell -ArgumentList $rigArgs -RedirectStandardOutput $rigLog -WindowStyle Hidden -PassThru
$set = @('Coop.Avatar=2', 'Coop.Guards=2', 'Coop.GuardKeyBind=1', 'Coop.ReplicaSpawn=1', 'Coop.OwnCombat=1', 'Coop.OwnConflict=1',
         'Coop.ReplicaAliasKeep=1', 'Coop.ReplicaHold=1', 'Coop.OwnRebody=1', "Coop.OwnNear=$Arm", "Coop.ReplicaBlind=$([int]$Blind.IsPresent)", 'Log.Detect=1', 'Pilot.KeepFocus=1')
$link = & (Join-Path $here 'S-link.ps1') -Asi $Asi -Ini $Ini -Minutes $Minutes -GameDir $GameDir -SaveFrom $SaveFrom -Set $set
if (-not $rig.WaitForExit(60000)) { $rig | Stop-Process -Force }
$link | Select-Object -Last 6
$rigOut = @(Get-Content $rigLog -ErrorAction SilentlyContinue); $rigOut
$m = $link | Select-String '^host (\d+) join (\d+)' | Select-Object -First 1
if (-not $m) { 'S-stealth FAIL (no S-link roles)'; return }
$lh = Join-Path $GameDir "phase1_log_$($m.Matches[0].Groups[1].Value).txt"; $lj = Join-Path $GameDir "phase1_log_$($m.Matches[0].Groups[2].Value).txt"
$s = [regex]::Match("$($rigOut | Where-Object { $_ -like 'phase S at*' })", 'guestLogLine (\d+) hostLogLine (\d+)')
$e = [regex]::Match("$($rigOut | Where-Object { $_ -like 'phase E at*' })", 'guestLogLine (\d+) hostLogLine (\d+)')
if (-not $s.Success -or -not $e.Success) { 'S-stealth INVALID (the rig did not reach phases S and E)'; return }
$prov = if ($Baseline) { 'host' } else { 'guest' }
$j = @(& py -3.14 (Join-Path $tools 'stealth_judge.py') $lh $lj $s.Groups[2].Value $e.Groups[2].Value $s.Groups[1].Value $e.Groups[1].Value $Arm $prov $rigLog)
$j
$ov = @(& py -3.14 (Join-Path $tools 'own_overlap.py') $lh $lj); $ovRc = $LASTEXITCODE
$ov | Select-Object -First 3
$jl = "$($j | Select-Object -Last 1)"
function Flag($n) { [regex]::Match($jl, "\b$n=(\w+)").Groups[1].Value -eq 'True' }
$r = [ordered]@{ L = [bool]($link | Select-String '^S-link PASS') }
$ll = "$($link | Select-String '^S-link L: ' | Select-Object -Last 1)"
if (-not $r.L -and $ll -match 'L6=False' -and $ll -notmatch 'L[1-5]=False') {
  $l6r = @(& py -3.14 (Join-Path $tools 'link_l6_reload.py') $lh $lj); $l6r
  $r.L = "$($l6r | Select-Object -Last 1)" -match '^L6R=True'
}
if ($Baseline) { "S-stealth baseline: $jl L=$($r.L) D3=$($ovRc -eq 0)"; return }
$r.V = Flag 'V'
if ($Blind) { $r.RB = [regex]::Match($jl, '\bRD=(\d+)').Groups[1].Value -eq '0' }
if ($Arm -eq 1) { foreach ($n in 'D1', 'D2') { $r[$n] = Flag $n }; $r.D3 = $ovRc -eq 0 } else { $r.N1 = Flag 'N1' }
"S-stealth arm $Arm L: " + (($r.GetEnumerator() | ForEach-Object { "$($_.Key)=$($_.Value)" }) -join ' ')
$verdict = if (-not $r.L) { 'FAIL' } elseif (-not $r.V) { 'INVALID (context: the guest not wanted, the host too near, or no arrival)' } elseif ($r.Values -contains $false) { 'FAIL' } else { 'PASS' }
"S-stealth arm $Arm " + $verdict
