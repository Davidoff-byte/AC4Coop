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
#  arm 0 (OwnCombat=0, negative control):
#   N1  no engage lines and 0 hits on the guest's player by a guard it owns in phase S
#  L   S-link PASS (link, clock, no crash)
#   tools\scenarios\S-combat-own.ps1 -Asi bin\v2\DevTools\AC4Coop.asi -Ini v2\AC4Coop.ini -SaveFrom <Havana save> -Arm 1
param(
  [Parameter(Mandatory)][string]$Asi,
  [Parameter(Mandatory)][string]$Ini,
  [Parameter(Mandatory)][string]$SaveFrom,
  [Parameter(Mandatory)][ValidateSet(0, 1)][int]$Arm,
  [int]$Minutes = 9,
  [string]$Out = $(Join-Path $env:TEMP 'scombatown'),
  [string]$GameDir = $(if ($env:AC4_GAME_DIR) { $env:AC4_GAME_DIR } else { "D:\SteamLibrary\steamapps\common\Assassin's Creed IV Black Flag" })
)
$ErrorActionPreference = 'Stop'
$here = Split-Path $MyInvocation.MyCommand.Path; $tools = Split-Path $here; $repo = Split-Path $tools
$rigLog = "$Out`_rig.log"
$rig = Start-Process powershell -ArgumentList @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', "`"$(Join-Path $here 'combat_own_rig.ps1')`"", '-Repo', "`"$repo`"") -RedirectStandardOutput $rigLog -WindowStyle Hidden -PassThru
$link = & (Join-Path $here 'S-link.ps1') -Asi $Asi -Ini $Ini -Minutes $Minutes -GameDir $GameDir -SaveFrom $SaveFrom -Set @('Coop.Avatar=2', 'Coop.Guards=2', 'Coop.GuardKeyBind=1', 'Coop.ReplicaSpawn=1', "Coop.OwnCombat=$Arm", 'Pilot.KeepFocus=1')   # KeepFocus: the unfocused copy still takes pad input (run 1: the guest's taps did nothing)
if (-not $rig.WaitForExit(60000)) { $rig | Stop-Process -Force }
$link | Select-Object -Last 6
$rigOut = @(Get-Content $rigLog -ErrorAction SilentlyContinue); $rigOut
$m = $link | Select-String '^host (\d+) join (\d+)' | Select-Object -First 1
if (-not $m) { 'S-combat-own FAIL (no S-link roles)'; return }
$lh = Join-Path $GameDir "phase1_log_$($m.Matches[0].Groups[1].Value).txt"; $lj = Join-Path $GameDir "phase1_log_$($m.Matches[0].Groups[2].Value).txt"
$s = [regex]::Match("$($rigOut | Where-Object { $_ -like 'phase S at*' })", 'guestLogLine (\d+) hostLogLine (\d+)')
$h = [regex]::Match("$($rigOut | Where-Object { $_ -like 'phase H at*' })", 'guestLogLine (\d+) hostLogLine (\d+)')
if (-not $s.Success -or -not $h.Success) { 'S-combat-own INVALID (the rig did not reach phases S and H)'; return }
$j = @(& py -3.14 (Join-Path $tools 'combat_own_judge.py') $lh $lj $s.Groups[1].Value $h.Groups[1].Value $s.Groups[2].Value $h.Groups[2].Value $Arm)
$j
$ov = @(& py -3.14 (Join-Path $tools 'own_overlap.py') $lh $lj); $ovRc = $LASTEXITCODE
$ov | Select-Object -First 3
$jl = "$($j | Select-Object -Last 1)"
function Flag($n) { [regex]::Match($jl, "\b$n=(\w+)").Groups[1].Value -eq 'True' }
$r = [ordered]@{ L = [bool]($link | Select-String '^S-link PASS') }
if ($Arm -eq 1) { foreach ($n in 'V', 'C1', 'C2', 'C3', 'C4') { $r[$n] = Flag $n }; $r.C5 = $ovRc -eq 0 } else { $r.N1 = Flag 'N1' }
"S-combat-own arm $Arm L: " + (($r.GetEnumerator() | ForEach-Object { "$($_.Key)=$($_.Value)" }) -join ' ')
$verdict = if (-not $r.L) { 'FAIL' } elseif ($Arm -eq 1 -and -not $r.V) { 'INVALID (the provocation reached no guard)' } elseif ($r.Values -contains $false) { 'FAIL' } else { 'PASS' }
"S-combat-own arm $Arm " + $verdict
