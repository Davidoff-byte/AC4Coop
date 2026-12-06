# S-combat-own (docs/v2/design/coop-model.md 3C, R-own-4/5/6): combat by ownership. Runs S-link with Coop.Avatar=2,
# Coop.Guards=2, Coop.GuardKeyBind=1, Coop.ReplicaSpawn=1 and Coop.OwnCombat=<Arm> from the Havana boot save beside
# combat_own_rig.ps1 (phase S: the guest provokes a host-owned soldier on the pad; phase H: the host does), then judges
# phase S of both logs with tools\combat_own_judge.py. Pre-registered 2026-11-29, before the first run:
#  arm 1:
#   V   context valid: >= 1 "[Own] engage" line on the guest in phase S (the provocation reached a guard); else INVALID
#   C1  hand-over: the first engaged guard is owned by the guest within 2 s of that engage line (host time)
#   C2  native fight: >= 3 hits on the guest's player by that guard within 25 s of the hand-over (FightDamageEvent phase 1,
#       the attacker = that guard's body, which the guest owns)
#   C3  latch: that guard's real role changes on the guest in phase S <= 2
#   C4  watcher: on the host that guard becomes a replica after the engage line (its body driven from the guest's stream)
#   C5  one simulator: tools\own_overlap.py finds 0 keys owned on both copies at once
#   From run 20 (2026-11-29, before the run), the replica side that coop-model.md 3C wrote into this oracle before the first
#   run ("on the host the replica stays within 3 m of the guest's body and plays attack aliases within 0.5 s of the
#   guest-side attacks") and that runs 1-19 had no data for. Both read the "[Own] track" lines (20 Hz, both copies) of
#   the first engaged guard from its hand-over to +25 s, cut at the first sample either copy reads dead:
#   C6  on the host, its replica is within 3 m of the guest's body of it at every paired sample (the guest's position
#       interpolated at the host sample's host time, samples <= 0.2 s apart), with >= 100 pairs (5 s)
#   C7  every guest-side attack is played on the host within 0.5 s: an attack = the alias the guest's body of it plays at
#       each C2 hit, from that alias's first sample; played = the host replica's body reads that alias, -0.1 .. +0.5 s;
#       >= 1 attack (so C7 needs C2's hits)
#  arm 0 (OwnCombat=0, negative control):
#   N1  no engage lines and 0 hits on the guest's player by a guard it owns in phase S
#  L   S-link PASS (link, clock, no crash). From run 18 (2026-11-29, before the run), the reload exception that
#      coop-model.md 3C wrote into this oracle before the first run and that L lacked (run 12 failed on it): when only L6
#      fails, L passes if tools\link_l6_reload.py excuses every stall (each inside a copy's left-world -> in-world window,
#      -15 s / +10 s, host time; checked on run 12: excused; with its reload lines removed: not excused; run 13: no stalls)
#  Revised C2/C6/C7 (pre-registered 2026-11-29, decided by the owner after the native baseline N5-N8, before their
#   first run; runs 1-23 and S1-S3 stand as judged): native guards met C2's ">= 3 hits by the first guard" in 1 of 4
#   runs (first-guard hits 0, 2, 2, 4; hits by any guard 7, 2, 7, 4), so C2 measured the AI's turn-taking, not the
#   hand-over. From run 24 / S4 the verdict uses:
#   C2R >= 2 hits on the provoker's player within 25 s of the first guard's hand-over by guards the provoker owns (2 =
#       the fewest hits by any guard in N5-N8; arm 0 gives 0)
#   C6R C6 for every owned guard that hit in that window, each from when the provoker owned it; >= 100 pairs in total
#   C7R C7 for every hit by those guards (the alias each hitter's body plays at its hit), all within 0.5 s, >= 1 attack
#   C2, C6, C7 are still printed as measures. The judge's self-test: first guard 1 hit + another 3 hits passes C2R/C6R/
#   C7R (old C2 fails); 1 hit in all fails C2R only; late attacks fail C7R only; a replica 4 m off fails C6R only.
#  -Swap (pre-registered 2026-11-29, before its first run; coop-model.md 3C "the same with host and guest swapped"): the
#   guest owns the group first and the host provokes (combat_own_rig.ps1 header). Every check above with the roles
#   exchanged: V/C1/C2/C3 on the host's log (its engage line, its ownership, hits on the host's player, its role
#   changes), C4 and C6/C7 on the guest's (the guard becomes a replica there; the guest's replica within 3 m of the
#   host's body; host-side attacks played on the guest within 0.5 s); C5 and L unchanged; arm 0 N1 on the host's log.
#   The judge reads the provoker's log where it reads the guest's.
#  Amendment (2026-12-05, before integration run 3; the oracle is unchanged): integration runs 1-2 (merged builds d515881,
#   7dd3205, -HitFx 1) were INVALID the same way: the guard the guest lifehit had walked ~6 m in the 4 s between the target
#   pick and the hit, so the guest stood 7.8 m from its body and R-own-4's 8 m engage bar was not met (0 engage lines). The
#   rig now teleports the provoker 2 m from the body it is about to lifehit, right before the hit (combat_own_rig.ps1).
#   tools\scenarios\S-combat-own.ps1 -Asi bin\v2\DevTools\AC4Coop.asi -Ini v2\AC4Coop.ini -SaveFrom <Havana save> -Arm 1
param(
  [Parameter(Mandatory)][string]$Asi,
  [Parameter(Mandatory)][string]$Ini,
  [Parameter(Mandatory)][string]$SaveFrom,
  [Parameter(Mandatory)][ValidateSet(0, 1)][int]$Arm,
  [switch]$Conflict,   # Coop.OwnConflict=1 (added 2026-11-29 before run 9; run 10 changed its meaning to the reaction seed; oracle unchanged)
  [switch]$AliasKeep,  # Coop.ReplicaAliasKeep=1 (added 2026-11-29 before run 21; oracle unchanged)
  [switch]$Hold,       # Coop.ReplicaHold=1 (added 2026-11-29 before swap run S2; oracle unchanged)
  [switch]$Rebody,     # Coop.OwnRebody=1 (added 2026-11-29 before run 25; oracle unchanged)
  [switch]$Swap,       # the host provokes a guest-owned group (added 2026-11-29 before its first run)
  [int]$PuppetDelayMs = 0,  # 3E delay A/B alternative (added 2026-11-30 after P1, before its first run): >0 sets Coop.PuppetDelayMs
  [int]$GuardDelayMs = 0,   # 3E delay A/B (added 2026-11-30 before its first run): >0 sets Coop.GuardDelayMs; oracle unchanged
  [switch]$Native,     # the native step-back baseline: the host provokes its own soldier, no hand-over (a measurement, no verdict)
  # 3E FX check (added 2026-12-01, pre-registered in docs/v2/evidence/combat3e-2026-12-01.md before its first run): -1 off;
  # 0 the control (Log.HitFx=1, Coop.HitFx=0: tools\hitfx_judge.py measures the gap); 1 the relay (Coop.HitFx=1: F1-F3).
  # S-combat-own's own verdict is unchanged; "FX check PASS" needs it and the judge's PASS.
  [ValidateSet(-1, 0, 1)][int]$HitFx = -1,
  [switch]$PadAttack,  # added 2026-12-06 before S-gear-fight run 2 (amendment 1): the provoker taps pad X in S's window (combat_own_rig.ps1); S-combat-own's verdict is then reported only
  [string[]]$Extra = @(),   # added 2026-12-06 (infrastructure, oracle unchanged): more ini keys, e.g. Coop.PuppetGear=2 for S-gear-fight
  [int]$Minutes = 9,
  [string]$Out = $(Join-Path $env:TEMP 'scombatown'),
  [string]$GameDir = $(if ($env:AC4_GAME_DIR) { $env:AC4_GAME_DIR } else { "D:\SteamLibrary\steamapps\common\Assassin's Creed IV Black Flag" })
)
$ErrorActionPreference = 'Stop'
$here = Split-Path $MyInvocation.MyCommand.Path; $tools = Split-Path $here; $repo = Split-Path $tools
. (Join-Path $here 'old_defaults.ps1')   # keys a run does not set keep their pre-2026-11-29 default
# Shared rig (2026-12-01, combat3e): start nothing while another run holds it; the rig acts only on copies whose rig.lock
# names this run's ASI
if (@(Get-Process AC4BFSP -ErrorAction SilentlyContinue).Count -or (Test-Path 'D:\AC4-RE\rig.lock')) { 'S-combat-own NOT RUN (the rig is busy)'; return }
$rigLog = "$Out`_rig.log"
$rigArgs = @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', "`"$(Join-Path $here 'combat_own_rig.ps1')`"", '-Repo', "`"$repo`"", '-Owner', "`"$Asi`"")
if ($Swap) { $rigArgs += '-Swap' }
if ($Native) { $rigArgs += '-Native' }
if ($PadAttack) { $rigArgs += '-PadAttack' }
$rig = Start-Process powershell -ArgumentList $rigArgs -RedirectStandardOutput $rigLog -WindowStyle Hidden -PassThru
# if S-link cannot start (the shared rig taken by another session's run), stop the rig at once (rewrite/v2 ee45acf)
try { $link = & (Join-Path $here 'S-link.ps1') -Asi $Asi -Ini $Ini -Minutes $Minutes -GameDir $GameDir -SaveFrom $SaveFrom -Set (Add-OldDefaults (@('Coop.Avatar=2', 'Coop.Guards=2', 'Coop.GuardKeyBind=1', 'Coop.ReplicaSpawn=1', "Coop.OwnCombat=$Arm", "Coop.OwnConflict=$([int]$Conflict.IsPresent)", "Coop.ReplicaAliasKeep=$([int]$AliasKeep.IsPresent)", "Coop.ReplicaHold=$([int]$Hold.IsPresent)", "Coop.OwnRebody=$([int]$Rebody.IsPresent)", $(if ($GuardDelayMs -gt 0) { "Coop.GuardDelayMs=$GuardDelayMs" } else { 'Coop.Players=2' }), $(if ($PuppetDelayMs -gt 0) { "Coop.PuppetDelayMs=$PuppetDelayMs" } else { 'Coop.Players=2' }), $(if ($HitFx -ge 0) { "Coop.HitFx=$HitFx" } else { 'Coop.Players=2' }), $(if ($HitFx -ge 0) { 'Log.HitFx=1' } else { 'Coop.Players=2' }),'Pilot.KeepFocus=1') + $Extra)) } catch { if ($rig -and -not $rig.HasExited) { $rig | Stop-Process -Force }; throw }   # KeepFocus: the unfocused copy still takes pad input (run 1: the guest's taps did nothing)
if (-not $rig.WaitForExit(60000)) { $rig | Stop-Process -Force }
$link | Select-Object -Last 6
$rigOut = @(Get-Content $rigLog -ErrorAction SilentlyContinue); $rigOut
$m = $link | Select-String '^host (\d+) join (\d+)' | Select-Object -First 1
if (-not $m) { 'S-combat-own FAIL (no S-link roles)'; return }
$lh = Join-Path $GameDir "phase1_log_$($m.Matches[0].Groups[1].Value).txt"; $lj = Join-Path $GameDir "phase1_log_$($m.Matches[0].Groups[2].Value).txt"
$s = [regex]::Match("$($rigOut | Where-Object { $_ -like 'phase S at*' })", 'guestLogLine (\d+) hostLogLine (\d+)')
$h = [regex]::Match("$($rigOut | Where-Object { $_ -like 'phase H at*' })", 'guestLogLine (\d+) hostLogLine (\d+)')
if (-not $s.Success -or -not $h.Success) { 'S-combat-own INVALID (the rig did not reach phases S and H)'; return }
if ($Native) {   # a measurement, no verdict: the host's own guard in the 25 s window (tools\native_fight_judge.py)
  $nb = @(& py -3.14 (Join-Path $tools 'native_fight_judge.py') $lh $s.Groups[2].Value $h.Groups[2].Value); $nb
  "S-combat-own native baseline: $($nb | Select-Object -Last 1)"
  return
}
if ($Swap) {   # the provoker is the host: its log in the guest's place
  $j = @(& py -3.14 (Join-Path $tools 'combat_own_judge.py') $lj $lh $s.Groups[2].Value $h.Groups[2].Value $s.Groups[1].Value $h.Groups[1].Value $Arm)
} else {
  $j = @(& py -3.14 (Join-Path $tools 'combat_own_judge.py') $lh $lj $s.Groups[1].Value $h.Groups[1].Value $s.Groups[2].Value $h.Groups[2].Value $Arm)
}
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
if ($Arm -eq 1) {
  foreach ($n in 'V', 'C1', 'C2R', 'C3', 'C4', 'C6R', 'C7R') { $r[$n] = Flag $n }; $r.C5 = $ovRc -eq 0   # the revised checks (header)
  "  measures (not in the verdict from run 24): C2=$(Flag 'C2') C6=$(Flag 'C6') C7=$(Flag 'C7')"
} else { $r.N1 = Flag 'N1' }
"S-combat-own$(if ($Swap) { ' swap' }) arm $Arm L: " + (($r.GetEnumerator() | ForEach-Object { "$($_.Key)=$($_.Value)" }) -join ' ')
$verdict = if (-not $r.L) { 'FAIL' } elseif ($Arm -eq 1 -and -not $r.V) { 'INVALID (the provocation reached no guard)' } elseif ($r.Values -contains $false) { 'FAIL' } else { 'PASS' }
"S-combat-own$(if ($Swap) { ' swap' }) arm $Arm " + $verdict
if ($HitFx -ge 0) {   # the FX check: the watcher is the copy that did not provoke
  if ($Swap) { $fx = @(& py -3.14 (Join-Path $tools 'hitfx_judge.py') $lj $lh $s.Groups[1].Value $h.Groups[1].Value $s.Groups[2].Value $h.Groups[2].Value $HitFx) }
  else { $fx = @(& py -3.14 (Join-Path $tools 'hitfx_judge.py') $lh $lj $s.Groups[2].Value $h.Groups[2].Value $s.Groups[1].Value $h.Groups[1].Value $HitFx) }
  $fx
  $fl = "$($fx | Select-Object -Last 1)"
  "FX check hitfx=${HitFx}: " +$(if ($fl -match 'INVALID') { 'INVALID (fewer than 3 native hits)' } elseif ($HitFx -eq 0) { "control $fl" } elseif ($fl -match 'PASS=True' -and $verdict -eq 'PASS') { 'PASS' } else { 'FAIL' })
}
