# S-deadguards (dead guards standing, docs/v2/evidence/dead-guards-2026-12-13.md addendum). Pre-registered 2026-12-13,
# before the first run. Runs S-link from the Havana boot save beside deadguard_rig.ps1 (the guest fights its own soldiers
# at notoriety max and kills 8 of them 3 s apart, its puppet near the bodies on the host, as live s6), with the ownership
# keys of S-kills-own plus ReplicaDie=2, ReplicaDieOwnAction=1, FighterType=1 (the s6 ini) and -Hold 0|1 for
# ReplicaDieHold. Judged on BOTH logs (amended before rig v3: a replica death lands on the non-owner copy) by tools\deadguard_judge.py:
#   V      >= 5 deaths, >= 3 with the s6 idling pre-state (Ground path [3]=4, [4]=26); else INVALID (the rig did not
#          reproduce the s6 conditions; the arm says nothing)
#   -Hold 0 (control)  REPRO: >= 1 timeout on the idle, or >= 1 corpse with >= 50 replays
#   -Hold 1 (fix)      FIXED: every corpse held, 0 timeout / own, >= 1 corpse with engine requests refused
#   L      S-link PASS
# The fix is credited only with a valid REPRO control and a valid FIXED arm on the same build.
#   tools\scenarios\S-deadguards.ps1 -Asi bin\v2\DevTools\AC4Coop.asi -Ini v2\AC4Coop.ini -SaveFrom <Havana save> -Hold 0
#   tools\scenarios\S-deadguards.ps1 -Asi bin\v2\DevTools\AC4Coop.asi -Ini v2\AC4Coop.ini -SaveFrom <Havana save> -Hold 1
# -Ctx 1 (ReplicaDieContext, added 2026-12-13 before its first run): CTXFIXED: every corpse held, 0 timeout / own, every
#   corpse entered the Dead context (ctx 1). Run with -Hold 0 for the context alone. The T-pose check is visual (guest).
#   tools\scenarios\S-deadguards.ps1 -Asi bin\v2\DevTools\AC4Coop.asi -Ini v2\AC4Coop.ini -SaveFrom <Havana save> -Hold 0 -Ctx 1
param(
  [Parameter(Mandatory)][string]$Asi,
  [Parameter(Mandatory)][string]$Ini,
  [Parameter(Mandatory)][string]$SaveFrom,
  [Parameter(Mandatory)][ValidateSet(0, 1)][int]$Hold,
  [ValidateSet(0, 1)][int]$Ctx = 0,
  [int]$Minutes = 9,
  [string[]]$Extra = @(),
  [string]$Out = '',
  [string]$GameDir = $(if ($env:AC4_GAME_DIR) { $env:AC4_GAME_DIR } else { "D:\SteamLibrary\steamapps\common\Assassin's Creed IV Black Flag" })
)
$ErrorActionPreference = 'Stop'
if (-not $Out) { $Out = Join-Path $env:TEMP "sdeadguards_hold$Hold`_ctx$Ctx" }   # rig v3: one rig log per arm (v2 overwrote hold 0's)
$here = Split-Path $MyInvocation.MyCommand.Path; $tools = Split-Path $here; $repo = Split-Path $tools
. (Join-Path $here 'old_defaults.ps1')
$rigLog = "$Out`_rig.log"
$rig = Start-Process powershell -ArgumentList @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', "`"$(Join-Path $here 'deadguard_rig.ps1')`"", '-Repo', "`"$repo`"") -RedirectStandardOutput $rigLog -WindowStyle Hidden -PassThru
$set = Add-OldDefaults ([string[]](@('Coop.Avatar=2', 'Coop.Guards=2', 'Coop.GuardKeyBind=1', 'Coop.ReplicaSpawn=1', 'Coop.OwnCombat=1',
  'Coop.OwnConflict=1', 'Coop.ReplicaAliasKeep=1', 'Coop.ReplicaHold=0', 'Coop.OwnRebody=0', 'Coop.ReplicaDie=2',
  'Coop.ReplicaDieOwnAction=1', 'Coop.FighterType=1', "Coop.ReplicaDieHold=$Hold", "Coop.ReplicaDieContext=$Ctx", 'Pilot.KeepFocus=1') + $Extra))
$link = & (Join-Path $here 'S-link.ps1') -Asi $Asi -Ini $Ini -Minutes $Minutes -GameDir $GameDir -SaveFrom $SaveFrom -Set $set
if (-not $rig.WaitForExit(60000)) { $rig | Stop-Process -Force }
$link | Select-Object -Last 6
$rigOut = @(Get-Content $rigLog -ErrorAction SilentlyContinue); $rigOut
$m = $link | Select-String '^host (\d+) join (\d+)' | Select-Object -First 1
if (-not $m) { 'S-deadguards FAIL (no S-link roles)'; return }
$lh = Join-Path $GameDir "phase1_log_$($m.Matches[0].Groups[1].Value).txt"; $lj = Join-Path $GameDir "phase1_log_$($m.Matches[0].Groups[2].Value).txt"
$k = [regex]::Match("$($rigOut | Where-Object { $_ -like 'phase K at*' })", 'guestLogLine (\d+) hostLogLine (\d+)')
if (-not $k.Success) { 'S-deadguards INVALID (the rig did not reach the kill phase)'; return }
# amended 2026-12-13 (before rig v3's first run): both copies are judged; a kill's replica death lands on whichever copy
# did not own the soldier (dg2-hold0/1: 4 + 4)
$j = "$(& py -3.14 (Join-Path $tools 'deadguard_judge.py') $lh $k.Groups[2].Value $lj $k.Groups[1].Value | Select-Object -Last 1)"
$j
$L = [bool]($link | Select-String '^S-link PASS')
function F($n) { [regex]::Match($j, "\b$n=(\w+)").Groups[1].Value -eq 'True' }
$armOk = ([regex]::Match($j, '\barm=(\w+)').Groups[1].Value -eq $(if ($Hold) { 'on' } else { 'off' })) -and
         ([regex]::Match($j, '\bctx=(\w+)').Groups[1].Value -eq $(if ($Ctx) { 'on' } else { 'off' }))
$verdict = if (-not $L) { 'FAIL (S-link)' } elseif (-not (F 'V') -or -not $armOk) { 'INVALID (s6 conditions not reproduced, or the arm differs from -Hold)' }
           elseif ($Ctx -eq 1) { if ((F 'CTXFIXED') -and ($Hold -eq 0 -or (F 'FIXED'))) { 'PASS (context; check the guest capture for T-poses)' } else { 'FAIL (context)' } }
           elseif ($Hold -eq 0) { if (F 'REPRO') { 'REPRO (control reproduces s6)' } else { 'NO-REPRO (control held every corpse)' } }
           else { if (F 'FIXED') { 'PASS (fix)' } else { 'FAIL (fix)' } }
"S-deadguards L=$L hold=$Hold ctx=$Ctx $verdict"
