# S-hire ([Coop] HiredSync: the hired dancers and brutes follow the hirer on both copies). Runs S-link with the shipped
# defaults plus Coop.HiredSync=<Arm> from the Havana boot save beside hire_rig.ps1 (the guest hires a courtesan group,
# walks ~45 m, teleports away, hires a mercenary group). Pre-registered 2026-12-09, before the first run of this script
# (the scratch rig's runs 66-67 of 2026-12-06 had no written oracle):
#   V    "D near guest" >= 3: the guest's hire worked on its own copy; else INVALID
#   H1   "D near host" >= 3: on the host, >= 3 courtesans within 5 m of where the guest stands (counted by pilot scan,
#        not by our [Hire] lines)
#   H2   >= 3 "D pair" lines and >= 3 "B pair" lines, every one with dist p95 <= 1.0 m (runs 66-67: 0.31-0.46 m)
#   H3   "L host deaths since phase L" = 0 (a left-behind hire is no death on the host: run 64's bug)
#   C    0 crash contexts from either copy
#   L    S-link PASS (with the L6 reload exception, tools\link_l6_reload.py)
#  Arm 0 (HiredSync=0) is the negative control and must read H1 False (the host's courtesans stay at their spot); V
#  applies to it, H2 and H3 do not. HiredSync is credited only if arm 1 PASSes and arm 0 reads H1 False with V True.
#   tools\scenarios\S-hire.ps1 -Asi bin\v2\DevTools\AC4Coop.asi -Ini v2\AC4Coop.ini -SaveFrom <Havana save> -Arm 1
param(
  [Parameter(Mandatory)][string]$Asi,
  [Parameter(Mandatory)][string]$Ini,
  [Parameter(Mandatory)][string]$SaveFrom,
  [Parameter(Mandatory)][ValidateSet(0, 1)][int]$Arm,
  [int]$Minutes = 8,
  [string[]]$Extra = @(),
  [string]$Out = $(Join-Path $env:TEMP 'shire'),
  [string]$GameDir = $(if ($env:AC4_GAME_DIR) { $env:AC4_GAME_DIR } else { "D:\SteamLibrary\steamapps\common\Assassin's Creed IV Black Flag" })
)
$ErrorActionPreference = 'Stop'
$here = Split-Path $MyInvocation.MyCommand.Path; $tools = Split-Path $here; $repo = Split-Path $tools
$rigLog = "$Out`_rig.log"
$rig = Start-Process powershell -ArgumentList @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', "`"$(Join-Path $here 'hire_rig.ps1')`"", '-Repo', "`"$repo`"") -RedirectStandardOutput $rigLog -WindowStyle Hidden -PassThru
$link = & (Join-Path $here 'S-link.ps1') -Asi $Asi -Ini $Ini -Minutes $Minutes -GameDir $GameDir -SaveFrom $SaveFrom -Set ([string[]](@('Pilot.KeepFocus=1', "Coop.HiredSync=$Arm") + $Extra))
if (-not $rig.WaitForExit(60000)) { $rig | Stop-Process -Force }
$link | Select-Object -Last 6
$rigOut = @(Get-Content $rigLog -ErrorAction SilentlyContinue); $rigOut
$m = $link | Select-String '^host (\d+) join (\d+)' | Select-Object -First 1
if (-not $m) { 'S-hire FAIL (no S-link roles)'; return }
$hp = $m.Matches[0].Groups[1].Value; $gp = $m.Matches[0].Groups[2].Value
$lh = Join-Path $GameDir "phase1_log_$hp.txt"; $lj = Join-Path $GameDir "phase1_log_$gp.txt"
$dc = [regex]::Match("$($rigOut | Where-Object { $_ -like 'D near guest*' })", 'D near guest (\d+) near host (\d+) spot host (\d+)')
if (-not $dc.Success) { 'S-hire INVALID (the rig did not reach the dancer count)'; return }
$r = [ordered]@{ L = [bool]($link | Select-String '^S-link PASS') }
$ll = "$($link | Select-String '^S-link L: ' | Select-Object -Last 1)"
if (-not $r.L -and $ll -match 'L6=False' -and $ll -notmatch 'L[1-5]=False') {
  $l6r = @(& py -3.14 (Join-Path $tools 'link_l6_reload.py') $lh $lj); $l6r
  $r.L = "$($l6r | Select-Object -Last 1)" -match '^L6R=True'
}
$crash = @(Get-ChildItem $GameDir -Filter "AC4Coop_crashctx_*" -ErrorAction SilentlyContinue | Where-Object { $_.Name -match "_($hp|$gp)_" })
$r.C = $crash.Count -eq 0
$r.V = [int]$dc.Groups[1].Value -ge 3
$r.H1 = [int]$dc.Groups[2].Value -ge 3
function P95s($tag) { @($rigOut | Where-Object { $_ -like "$tag pair *" } | ForEach-Object { $q = [regex]::Match($_, 'p95=([\d.]+)'); if ($q.Success) { [double]$q.Groups[1].Value } }) }
$dp = P95s 'D'; $bp = P95s 'B'
$r.H2 = $dp.Count -ge 3 -and $bp.Count -ge 3 -and @($dp + $bp | Where-Object { $_ -gt 1.0 }).Count -eq 0
$hd = [regex]::Match("$($rigOut | Where-Object { $_ -like 'L host deaths*' })", 'since phase L: (-?\d+)')
$r.H3 = $hd.Success -and [int]$hd.Groups[1].Value -eq 0
"S-hire arm $Arm counts: D near guest $($dc.Groups[1].Value) near host $($dc.Groups[2].Value) spot host $($dc.Groups[3].Value); D pairs p95 $($dp -join ' '); B pairs p95 $($bp -join ' ')"
"S-hire arm $Arm L: " + (($r.GetEnumerator() | ForEach-Object { "$($_.Key)=$($_.Value)" }) -join ' ')
if ($Arm -eq 0) {
  "S-hire arm 0 " + $(if (-not $r.L -or -not $r.C) { 'FAIL (link or crash)' } elseif (-not $r.V) { 'INVALID (the guest hire did not work)' } elseif ($r.H1) { 'CONTROL SAW FOLLOWERS (the check cannot tell the flag)' } else { 'CONTROL OK (H1 False)' })
} else {
  $verdict = if (-not $r.L -or -not $r.C) { 'FAIL' } elseif (-not $r.V) { 'INVALID (the guest hire did not work)' } elseif ($r.Values -contains $false) { 'FAIL' } else { 'PASS' }
  "S-hire arm 1 " + $verdict
}
