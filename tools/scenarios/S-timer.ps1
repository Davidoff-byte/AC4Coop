# S-timer ([Net] EosTimerOptOut: Windows 11 drops a minimized game's 1 ms timer, and its EOS bridge's with it; the bridge's
# 1 ms pump wait becomes ~15.6 ms and biases the joiner's clock). Pre-registered 2026-12-10 before the first run
# (docs/v2/evidence/timer-2026-12-10.md). Runs S-link from the Havana boot save with the shipped defaults plus
# Net.EosTimerOptOut=<Arm> and Net.ClockLowRtt=0. A watcher waits until both copies log "[Net] peer N joined", waits
# -LeadSec, then minimizes BOTH game windows (tools\cover_window.ps1 -Mode minimize, SW_MINIMIZE) for -CoverSec.
# Judge tools\timer_judge.py on W = [latest cover up + 15 s, earliest cover down]:
#   T1 both cover-ups iconic=True, both cover-downs iconic=False
#   T2 each bridge >= 15 [stats] lines in W, and "timer opt-out: ok" (arm 1) / no such line (arm 0)
#   T3 sum(loopOver10)/sum(loops) in W: arm 0 (control) >= 0.5 on a bridge, else INVALID; arm 1 <= 0.05 on both
#   T4 the joiner's |offset| p95 in W <= 2000 us over >= 15 lines (arm 1 must pass; arm 0 expected to fail)
#   T5 S-link L1, L2, L3, L5, 0 crash contexts (L6 recorded only)
# Credit iff arm 0 is valid (T1, T2, T3) and arm 1 passes T1-T5.
#   tools\scenarios\S-timer.ps1 -Asi bin\v2\DevTools\AC4Coop.asi -Ini v2\AC4Coop.ini -SaveFrom <Havana save> -Arm 1
param(
  [Parameter(Mandatory)][string]$Asi,
  [Parameter(Mandatory)][string]$Ini,
  [Parameter(Mandatory)][string]$SaveFrom,
  [Parameter(Mandatory)][ValidateSet(0, 1)][int]$Arm,
  [int]$Minutes = 8,
  [int]$LeadSec = 60,
  [int]$CoverSec = 120,
  [string[]]$Extra = @(),
  [string]$GameDir = $(if ($env:AC4_GAME_DIR) { $env:AC4_GAME_DIR } else { "D:\SteamLibrary\steamapps\common\Assassin's Creed IV Black Flag" })
)
$ErrorActionPreference = 'Stop'
$here = Split-Path $MyInvocation.MyCommand.Path; $tools = Split-Path $here
$stamp = Get-Date -Format yyyyMMdd-HHmmss
$outDir = Join-Path (Split-Path $tools) "local\timer-$stamp-arm$Arm"; New-Item -ItemType Directory -Force $outDir | Out-Null
$cover = Join-Path $tools 'cover_window.ps1'
# The watcher runs beside S-link (which blocks for -Minutes): new AC4BFSP copies, both joined, then the covers.
$watch = Start-Job -ArgumentList $GameDir, (Get-Date), $LeadSec, $CoverSec, $cover, $outDir -ScriptBlock {
  param($GameDir, $since, $LeadSec, $CoverSec, $cover, $outDir)
  $deadline = (Get-Date).AddMinutes(12)
  while ((Get-Date) -lt $deadline) {
    $ps = @(Get-Process AC4BFSP -ErrorAction SilentlyContinue | Where-Object { $_.StartTime -gt $since })
    if ($ps.Count -eq 2) {
      $joined = @($ps | Where-Object {
        $f = Join-Path $GameDir "phase1_log_$($_.Id).txt"
        (Test-Path $f) -and (Select-String -Path $f -Pattern '\[Net\] peer \d+ joined' -Quiet) })
      if ($joined.Count -eq 2) {
        "both joined $(Get-Date -Format HH:mm:ss.fff); covers in $LeadSec s"
        Start-Sleep -Seconds $LeadSec
        $cs = foreach ($p in $ps) {
          Start-Process powershell -ArgumentList @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', "`"$cover`"", '-ProcessId', $p.Id,
            '-Seconds', $CoverSec, '-Mode', 'minimize', '-Log', "`"$(Join-Path $outDir "cover_$($p.Id).txt")`"") -WindowStyle Hidden -PassThru
        }
        $cs | ForEach-Object { $_.WaitForExit() }
        "covers done $(Get-Date -Format HH:mm:ss.fff)"
        return
      }
    }
    Start-Sleep -Seconds 2
  }
  'watcher: no two joined copies within 12 min'
}
$link = & (Join-Path $here 'S-link.ps1') -Asi $Asi -Ini $Ini -Minutes $Minutes -GameDir $GameDir -SaveFrom $SaveFrom -Set ([string[]](@("Net.EosTimerOptOut=$Arm", 'Net.ClockLowRtt=0') + $Extra))
$link | Select-Object -Last 6
Wait-Job $watch -Timeout 60 | Out-Null; Receive-Job $watch; Remove-Job $watch -Force
$m = $link | Select-String '^host (\d+) join (\d+)' | Select-Object -First 1
if (-not $m) { 'S-timer FAIL (no S-link roles)'; return }
$hp = $m.Matches[0].Groups[1].Value; $gp = $m.Matches[0].Groups[2].Value
foreach ($f in "phase1_log_$hp.txt", "phase1_log_$gp.txt", "eos\bridge_$hp.log", "eos\bridge_$gp.log") {
  $src = Join-Path $GameDir $f; if (Test-Path $src) { Copy-Item $src $outDir }
}
$covers = @(Get-ChildItem $outDir -Filter 'cover_*.txt' | ForEach-Object { '--cover'; $_.FullName })
$j = @(& py -3.14 (Join-Path $tools 'timer_judge.py') --arm $Arm --host-log (Join-Path $outDir "phase1_log_$hp.txt") --join-log (Join-Path $outDir "phase1_log_$gp.txt") `
        --host-bridge (Join-Path $outDir "bridge_$hp.log") --join-bridge (Join-Path $outDir "bridge_$gp.log") @covers)
$j
$jl = "$($j | Select-Object -Last 1)"
function Flag($n) { [regex]::Match($jl, "\b$n=(\w+)").Groups[1].Value -eq 'True' }
$ll = "$($link | Select-String '^S-link L: ' | Select-Object -Last 1)"
$crash = @(Get-ChildItem $GameDir -Filter "AC4Coop_crashctx_*" -ErrorAction SilentlyContinue | Where-Object { $_.Name -match "_($hp|$gp)_" })
$t5 = ($ll -notmatch 'L[1235]=False') -and ($ll -match 'L1=True') -and $crash.Count -eq 0
"S-timer arm $Arm T: T1=$(Flag 'T1') T2=$(Flag 'T2') T3=$(Flag 'T3') T4=$(Flag 'T4') T5=$t5 (link: $ll; crash contexts $($crash.Count)); logs in $outDir"
if ($Arm -eq 0) {
  "S-timer arm 0 " + $(if ((Flag 'T1') -and (Flag 'T2') -and (Flag 'T3')) { "CONTROL OK (throttled; T4=$(Flag 'T4'))" } else { 'CONTROL INVALID' })
} else {
  "S-timer arm 1 " + $(if ((Flag 'T1') -and (Flag 'T2') -and (Flag 'T3') -and (Flag 'T4') -and $t5) { 'PASS' } else { 'FAIL' })
}
