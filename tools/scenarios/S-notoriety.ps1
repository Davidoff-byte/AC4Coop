# S-notoriety ([Coop] SharedNotoriety: one land wanted level for the pair). Pre-registered 2026-12-01, before its first
# run. S-link from the Havana boot save beside tools\scenarios\notoriety_rig.ps1, Coop.SharedNotoriety=<Arm>,
# Pilot.KeepFocus=1, 6 min, no other inputs. The rig makes the host wanted (DevTools pilot `notoriety max`: land level 3
# through the engine's setter), then clears it, then the guest does the same; every follower read is the pilot's own
# engine read. Judged with tools\notoriety_judge.py (its docstring has the checks) and:
#   arm 1: F1-F4 each change followed within 2 s; H the hold samples equal (3/3) and both clear at the end (0/0); E no
#          storm; V both copies on and their validator accepted land, the leader commands status 0
#   arm 0 (control): N1 no follow in 6 s for F1 and F3 (so a follow in arm 1 is the key's); V0 the module off
#   both:  C 0 crash contexts; L S-link PASS with the L6 reload exception (as S-world)
# Out of scope: naval (the rig is on foot, where the naval validator refuses: built, not run), guard reactions.
# Amendment 1 (2026-12-06, before the first naval run; land checks unchanged): -Kind naval runs the same steps and checks
# on the naval level (pilot nmax / nclear, level 4; notoriety_rig.ps1 / notoriety_judge.py kind naval). The naval
# validator needs a ship context, so -Kind naval runs from the owner's own save (no -SaveFrom: both copies boot at their
# wheels at sea); V then needs "[Notoriety] resume naval" on both copies.
#   Naval run 1 (2026-12-06, play74 asi d704ae13, the owner's save): arm 1 PASS (F1-F4 followed in 0.19-0.23 s, H 4/4
#   then 0/0, E naval 2/2 each, V resume naval on both); arm 0 PASS (N1: no follow of a raise in 6 s either way).
#   tools\scenarios\S-notoriety.ps1 -Asi bin\v2\notoriety\AC4Coop.asi -Ini v2\AC4Coop.ini -SaveFrom <Havana save> -Arm 1
param(
  [Parameter(Mandatory)][string]$Asi,
  [Parameter(Mandatory)][string]$Ini,
  [string]$SaveFrom = '',
  [Parameter(Mandatory)][ValidateSet(0, 1)][int]$Arm,
  [ValidateSet('land', 'naval')][string]$Kind = 'land',
  [int]$Minutes = 6,
  [string]$Out = $(Join-Path $env:TEMP 'snotoriety'),
  [string]$GameDir = $(if ($env:AC4_GAME_DIR) { $env:AC4_GAME_DIR } else { "D:\SteamLibrary\steamapps\common\Assassin's Creed IV Black Flag" })
)
$ErrorActionPreference = 'Stop'
$runStart = Get-Date
$here = Split-Path $MyInvocation.MyCommand.Path; $tools = Split-Path $here; $repo = Split-Path $tools
if (Get-Process AC4BFSP -ErrorAction SilentlyContinue) { 'S-notoriety INVALID (AC4BFSP already running: not ours)'; return }
if (Test-Path 'D:\AC4-RE\rig.lock') { "S-notoriety INVALID (rig locked: $(Get-Content 'D:\AC4-RE\rig.lock'))"; return }
$rigLog = "$Out`_rig.log"
# amended 2026-12-01 before the first run (rig safety, no check changed): the rig drives only copies whose log carries this
# ASI's hash, and is stopped when S-link cannot start (the shared rig taken by another session: ee45acf)
$asiHash = (Get-FileHash $Asi -Algorithm SHA256).Hash.ToLower()
$rigArgs = @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', "`"$(Join-Path $here 'notoriety_rig.ps1')`"", '-Repo', "`"$repo`"",
             '-After', "`"$($runStart.ToString('o'))`"", '-AsiHash', $asiHash, '-Kind', $Kind)
$rig = Start-Process powershell -ArgumentList $rigArgs -RedirectStandardOutput $rigLog -WindowStyle Hidden -PassThru
$set = @("Coop.SharedNotoriety=$Arm", 'Pilot.KeepFocus=1')
try { $link = & (Join-Path $here 'S-link.ps1') -Asi $Asi -Ini $Ini -Minutes $Minutes -GameDir $GameDir -SaveFrom $SaveFrom -Set $set }
catch { if ($rig -and -not $rig.HasExited) { $rig | Stop-Process -Force }; throw }
if (-not $rig.WaitForExit(60000)) { $rig | Stop-Process -Force }
$link | Select-Object -Last 6
$rigOut = @(Get-Content $rigLog -ErrorAction SilentlyContinue); $rigOut
$m = $link | Select-String '^host (\d+) join (\d+)' | Select-Object -First 1
if (-not $m) { 'S-notoriety FAIL (no S-link roles)'; return }
$hid = $m.Matches[0].Groups[1].Value; $gid = $m.Matches[0].Groups[2].Value
$rr = [regex]::Match("$($rigOut | Where-Object { $_ -like 'notoriety_rig: host*' })", 'host (\d+) guest (\d+)')
if (-not $rr.Success) { 'S-notoriety INVALID (the rig did not start its steps)'; return }
if ($rr.Groups[1].Value -ne $hid -or $rr.Groups[2].Value -ne $gid) { "S-notoriety INVALID (rig roles $($rr.Groups[1].Value)/$($rr.Groups[2].Value) != S-link $hid/$gid)"; return }
$lh = Join-Path $GameDir "phase1_log_$hid.txt"; $lj = Join-Path $GameDir "phase1_log_$gid.txt"
$crash = @(Get-ChildItem $GameDir -Filter 'AC4Coop_crashctx_*.txt' -ErrorAction SilentlyContinue | Where-Object { $_.Name -like "AC4Coop_crashctx_$hid`_*" -or $_.Name -like "AC4Coop_crashctx_$gid`_*" } | Where-Object LastWriteTime -ge $runStart).Count
$r = [ordered]@{ L = [bool]($link | Select-String '^S-link PASS') }
$ll = "$($link | Select-String '^S-link L: ' | Select-Object -Last 1)"
if (-not $r.L -and $ll -match 'L6=False' -and $ll -notmatch 'L[1-5]=False') {
  $l6r = @(& py -3.14 (Join-Path $tools 'link_l6_reload.py') $lh $lj); $l6r
  $r.L = "$($l6r | Select-Object -Last 1)" -match '^L6R=True'
}
$r.C = $crash -eq 0
$j = @(& py -3.14 (Join-Path $tools 'notoriety_judge.py') $rigLog $lh $lj $Arm $Kind)
$j
$jl = "$($j | Select-Object -Last 1)"
$names = if ($Arm -eq 1) { 'F1', 'F2', 'F3', 'F4', 'H', 'E', 'V' } else { 'N1', 'V0' }
foreach ($n in $names) { $r[$n] = [regex]::Match($jl, "\b$n=(\w+)").Groups[1].Value -eq 'True' }
"S-notoriety $Kind arm $Arm L: " + (($r.GetEnumerator() | ForEach-Object { "$($_.Key)=$($_.Value)" }) -join ' ') + " (crash contexts $crash)"
$vName = if ($Arm -eq 1) { 'V' } else { 'V0' }
$verdict = if (-not $r[$vName]) { 'INVALID (context)' } elseif ($r.Values -contains $false) { 'FAIL' } else { 'PASS' }
"S-notoriety $Kind arm $Arm $verdict"
