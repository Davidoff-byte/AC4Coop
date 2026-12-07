# S-pause (2026-12-07, polish pass): a partner who opens its map stands in its idle pose on the other screen instead of a
# frozen stride ([Coop] PuppetPauseIdle). Two copies, Havana, the shipped ini + -Set Coop.PuppetPauseIdle=<Arm>; the host
# stands, runs and opens its map while running, -Cycles times (pause_rig.ps1). Judged by tools\pause_judge.py:
#   P0 VALID iff the host's own pose lines show >= 2 silences of >= 2 s (else INVALID: the map did not pause its tick)
#   arm 1: P1 every silence gets the guest's idle-pose line within 1.0 s of its start (<= 600 ms silent) and a back line
#          within 2 s of its end; arm 0 (control): C0 no idle-pose line
#   L S-link PASS, or failing only on L6 (the map silence itself is a stall by design)
# Frames from the guest during each pause are the owner's look, not judged.
#   tools\scenarios\S-pause.ps1 -Asi bin\v2\DevTools\AC4Coop.asi -Ini v2\AC4Coop.ini -Arm 1
param(
  [Parameter(Mandatory)][string]$Asi,
  [Parameter(Mandatory)][string]$Ini,
  [int]$Arm = 1,
  [int]$Minutes = 6,
  [string[]]$Extra = @(),   # 2026-12-08: extra -Set keys for a probe run (setup only; the checks are unchanged)
  [string]$Out = $(Join-Path $env:TEMP 'spause'),
  [string]$GameDir = $(if ($env:AC4_GAME_DIR) { $env:AC4_GAME_DIR } else { "D:\SteamLibrary\steamapps\common\Assassin's Creed IV Black Flag" })
)
$ErrorActionPreference = 'Stop'
$runStart = Get-Date
$here = Split-Path $MyInvocation.MyCommand.Path; $tools = Split-Path $here; $repo = Split-Path $tools
$rigLog = "$Out`_rig.log"
$rig = Start-Process powershell -ArgumentList @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', "`"$(Join-Path $here 'pause_rig.ps1')`"", '-Repo', "`"$repo`"", '-Out', "`"$Out`"") -RedirectStandardOutput $rigLog -WindowStyle Hidden -PassThru
$link = & (Join-Path $here 'S-link.ps1') -Asi $Asi -Ini $Ini -Minutes $Minutes -GameDir $GameDir -Set (@("Coop.PuppetPauseIdle=$Arm", 'Pilot.KeepFocus=1') + $Extra)
if (-not $rig.WaitForExit(90000)) { $rig | Stop-Process -Force }
$link | Select-Object -Last 6
Get-Content $rigLog -ErrorAction SilentlyContinue
$m = $link | Select-String '^host (\d+) join (\d+)' | Select-Object -First 1
if (-not $m) { 'S-pause FAIL (no S-link roles)'; return }
$h = $m.Matches[0].Groups[1].Value; $j = $m.Matches[0].Groups[2].Value
$lh = Join-Path $GameDir "phase1_log_$h.txt"; $lj = Join-Path $GameDir "phase1_log_$j.txt"
$jd = @(& py -3.14 (Join-Path $tools 'pause_judge.py') $lh $lj --arm $Arm); $jd
$jl = "$($jd | Select-Object -Last 1)"
$ll = "$($link | Select-String '^S-link L: ' | Select-Object -Last 1)"
$L = [bool]($link | Select-String '^S-link PASS') -or ($ll -match 'L6=False' -and $ll -notmatch 'L[1-5]=False')
$p0 = $jl -match 'P0=True'
$ok = if ($Arm -eq 1) { $jl -match 'P1=True' } else { $jl -match 'C0=True' }
"S-pause L: arm $Arm P0=$p0 judged=$ok L=$L"
if (-not $p0) { 'S-pause INVALID (no host map silence)' } elseif ($ok -and $L) { 'S-pause PASS' } else { 'S-pause FAIL' }
