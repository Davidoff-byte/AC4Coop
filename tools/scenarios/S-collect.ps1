# S-collect (2026-12-07): a chest opened on the host is opened on the guest and both inventories change; the same for one
# collectible. Pre-registered in docs/v2/evidence/collect-2026-12-07.md before run 1 (arm 0 = the probe run and the negative
# control N0, arm 1 = the feature: K0, C1-C6, C, L, V reported).
#   tools\scenarios\S-collect.ps1 -Asi ... -Ini v2\AC4Coop.ini -SaveFrom <Havana save> [-Arm 1]
#   tools\scenarios\S-collect.ps1 -Rejudge <saved output of a run> -Out <that run's -Out> [-Arm 1]   (judge again, no launch)
param(
  [string]$Asi,
  [string]$Ini,
  [string]$SaveFrom,
  [string]$Rejudge,
  [int]$Arm = 1,
  [int]$Minutes = 9,
  [string]$Collectible = 'spawned',
  [string]$Out = $(Join-Path $env:TEMP 'scollect'),
  [string]$GameDir = $(if ($env:AC4_GAME_DIR) { $env:AC4_GAME_DIR } else { "D:\SteamLibrary\steamapps\common\Assassin's Creed IV Black Flag" })
)
$ErrorActionPreference = 'Stop'
$runStart = Get-Date
$here = Split-Path $MyInvocation.MyCommand.Path; $tools = Split-Path $here; $repo = Split-Path $tools
$rigLog = "$Out`_rig.log"
if ($Rejudge) {
  $link = @(Get-Content $Rejudge); $rigOut = @(Get-Content $rigLog)
  $runStart = (Get-Item $rigLog).CreationTime.AddMinutes(-15)
  "S-collect rejudge of $Rejudge (rig log $rigLog)"
} else {
if (-not ($Asi -and $Ini -and $SaveFrom)) { 'S-collect: -Asi, -Ini and -SaveFrom are required (or -Rejudge)'; return }
$rig = Start-Process powershell -ArgumentList @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', "`"$(Join-Path $here 'collect_rig.ps1')`"", '-Repo', "`"$repo`"", '-Collectible', $Collectible) -RedirectStandardOutput $rigLog -WindowStyle Hidden -PassThru
$set = @('Pilot.KeepFocus=1', 'Log.CollectProbe=1', "Coop.SharedCollect=$Arm")
try { $link = & (Join-Path $here 'S-link.ps1') -Asi $Asi -Ini $Ini -Minutes $Minutes -GameDir $GameDir -SaveFrom $SaveFrom -Set $set }
catch { if (-not $rig.HasExited) { $rig | Stop-Process -Force }; "S-collect INVALID (S-link threw: $_)"; return }
if (-not $rig.WaitForExit(60000)) { $rig | Stop-Process -Force }
$link | Select-Object -Last 6
$rigOut = @(Get-Content $rigLog -ErrorAction SilentlyContinue); $rigOut
}
$m = $link | Select-String '^host (\d+) join (\d+)' | Select-Object -First 1
if (-not $m) { 'S-collect FAIL (no S-link roles)'; return }
$hid = $m.Matches[0].Groups[1].Value; $gid = $m.Matches[0].Groups[2].Value
$lh = @(Get-Content (Join-Path $GameDir "phase1_log_$hid.txt")); $lj = @(Get-Content (Join-Path $GameDir "phase1_log_$gid.txt"))
$crash = @(Get-ChildItem $GameDir -Filter 'AC4Coop_crashctx_*.txt' -ErrorAction SilentlyContinue | Where-Object { $_.Name -like "AC4Coop_crashctx_$hid`_*" -or $_.Name -like "AC4Coop_crashctx_$gid`_*" } | Where-Object LastWriteTime -ge $runStart).Count
$r = [ordered]@{ L = [bool]($link | Select-String '^S-link PASS') }
$ll = "$($link | Select-String '^S-link L: ' | Select-Object -Last 1)"
if (-not $r.L -and $ll -match 'L6=False' -and $ll -notmatch 'L[1-5]=False') {
  $l6r = @(& py -3.14 (Join-Path $tools 'link_l6_reload.py') (Join-Path $GameDir "phase1_log_$hid.txt") (Join-Path $GameDir "phase1_log_$gid.txt")); $l6r
  $r.L = "$($l6r | Select-Object -Last 1)" -match '^L6R=True'
}
$r.C = $crash -eq 0
function HostUs($line) { $x = [regex]::Match($line, 'host (\d+) us'); if ($x.Success) { [int64]$x.Groups[1].Value } else { -1 } }
function FireLines($lines, $id, $pat) { @($lines | Where-Object { $_ -match "\[Collect\] fire \w+ .* id $id .*\(($pat)\)" }) }
function MineAdds($lines, $t0, $t1) { @($lines | Where-Object { $_ -match '\[Collect\] add type (\d+) count (\d+) mine 1' -and [int]$Matches[2] -gt 0 } | Where-Object { $u = HostUs $_; $u -ge $t0 -and $u -le $t1 }) }
$chest = [regex]::Match("$($rigOut | Where-Object { $_ -match '^chest \S+ .* opened yes' } | Select-Object -First 1)", '^chest ([0-9A-F]{16})').Groups[1].Value
$coll = [regex]::Match("$($rigOut | Where-Object { $_ -match '^collectible \S+ \S+ .* taken yes' } | Select-Object -First 1)", '^collectible \S+ ([0-9A-F]{16})').Groups[1].Value
$k0 = [bool]$chest
"opened chest '$chest'; taken collectible '$coll'"
foreach ($id in @($chest, $coll) | Where-Object { $_ }) {
  ($lh | Where-Object { $_ -match "\[Collect\] (fire|sent|apply).* id $id" }) | Select-Object -First 30 | ForEach-Object { "  host: $_" }
  ($lj | Where-Object { $_ -match "\[Collect\] (fire|sent|apply).* id $id" }) | Select-Object -First 30 | ForEach-Object { "  guest: $_" }
}
function Judge($id, $kind, [switch]$Coll) {
  $o = [ordered]@{}
  $hOpen = FireLines $lh $id 'ItemCollected|Collected' | Select-Object -First 1
  $tH = HostUs "$hOpen"
  $sent = @($lh | Where-Object { $_ -match "\[Collect\] sent $kind id $id .*seq (\d+)" })
  # both lines are stamped at drain time and Send runs before the fire line is written (run 3: sent 3 us earlier)
  $o.C1 = [bool]($sent | Where-Object { $u = HostUs $_; $u -ge $tH - 100000 -and $u -le $tH + 2000000 })
  $seq = if ($sent) { [regex]::Match("$($sent[0])", 'seq (\d+)').Groups[1].Value } else { 'none' }
  $app = @($lj | Where-Object { $_ -match "\[Collect\] apply from peer 0 seq $seq $kind id ${id}: found 1 .*ok 1" })
  $o.C2 = $app.Count -ge 1
  $tA = HostUs "$($app | Select-Object -First 1)"
  # the guest's take is matched by the owner the apply line names (ids are position keys: a 0.25 m grid cell could differ)
  $own = [regex]::Match("$($app | Select-Object -First 1)", 'found 1 owner ([0-9A-F]{8})').Groups[1].Value
  $gPat = $(if ($Coll) { 'Collected|ItemCollected' } else { 'ItemCollected' })
  $gOpen = @($lj | Where-Object { $own -and $_ -match "\[Collect\] fire \w+ owner $own .*\(($gPat)\)" } | Where-Object { (HostUs $_) -ge $tA }) | Select-Object -First 1
  $o.C3 = $o.C2 -and [bool]$gOpen
  $tG = HostUs "$gOpen"
  # amended 2026-12-07 after run 3: the adds run inside the ItemCollected delivery (0.1-0.2 ms after its entry), so +-3 s
  $ha = MineAdds $lh ($tH - 3000000) ($tH + 3000000); $ga = MineAdds $lj ($tG - 3000000) ($tG + 3000000)
  if ($Coll) {
    $hs = (@($ha | ForEach-Object { [regex]::Match($_, 'type (\d+) count (\d+)').Value }) | Sort-Object) -join ','
    $gs = (@($ga | ForEach-Object { [regex]::Match($_, 'type (\d+) count (\d+)').Value }) | Sort-Object) -join ','
    $o.Note = "  $kind adds host [$hs] guest [$gs]"
    $o.C5 = $o.C3 -and ($hs -eq $gs)
  } else {
    $o.Note = "  chest adds host $($ha.Count) guest $($ga.Count): host [$((@($ha | ForEach-Object { [regex]::Match($_, 'type (\d+) count (\d+)').Value })) -join ',')] guest [$((@($ga | ForEach-Object { [regex]::Match($_, 'type (\d+) count (\d+)').Value })) -join ',')]"
    $o.C4 = $o.C3 -and $ha.Count -ge 1 -and $ga.Count -ge 1
  }
  $o.C6 = -not ($lh | Where-Object { $_ -match "\[Collect\] apply .* id $id" }) -and $app.Count -le 1
  $o
}
if ($Arm -eq 0) {
  $n0 = -not (FireLines $lj $chest 'ItemCollected|Collected') -and -not ($lj | Where-Object { $_ -match '\[Collect\] apply' })
  "S-collect arm 0 L: VALID=$k0 N0=$n0 L=$($r.L) C=$($r.C) (crash contexts $crash)"
  if (-not $r.C) { 'S-collect arm 0 FAIL (crash context)' } elseif (-not $k0) { 'S-collect arm 0 INVALID (no chest opened)' } elseif ($n0) { 'S-collect arm 0 PASS (N0 holds)' } else { 'S-collect arm 0 FAIL (N0: the guest opened it with sharing off)' }
  return
}
if ($k0) { $j = Judge $chest 'chest'; $j.Note; foreach ($k in $j.Keys) { if ($k -ne 'Note') { $r[$k] = $j[$k] } } }
$validK = [bool]$coll
if ($validK) { $j = Judge $coll $Collectible -Coll; $j.Note; $r.C5 = $j.C5; $r.C6K = $j.C6 }
"S-collect L: K0=$k0 VALID-K=$validK " + (($r.GetEnumerator() | ForEach-Object { "$($_.Key)=$($_.Value)" }) -join ' ') + " (crash contexts $crash)"
$core = @('L', 'C', 'C1', 'C2', 'C3', 'C4', 'C6') | ForEach-Object { $r[$_] }
if (-not $r.C) { 'S-collect FAIL (crash context)' }
elseif (-not $k0) { 'S-collect INVALID (no chest opened)' }
elseif (@($core | Where-Object { -not $_ }).Count) { 'S-collect FAIL' }
else { "S-collect PASS$(if ($validK) { " (C5 $($r.C5))" } else { ' (C5 not judged: no collectible taken)' })" }
