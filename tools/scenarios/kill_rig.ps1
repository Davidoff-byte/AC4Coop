# S-kills choreography (beside S-link, Coop.Guards=1): both players off the helm and onto the Dry Tortuga fort dock 4 m
# apart (as foot_rig.ps1), then 4 host kills and 3 guest kills on fighters (the guard lane's roles) within 55 m, via pilot lifehit
# (DevTools: SetLife(life - 9999) as combat calls it). Prints every target and result line for the scenario.
param([Parameter(Mandatory)][string]$Repo, [int]$HostKills = 4, [int]$GuestKills = 3)
$pilot = Join-Path $Repo 'tools\pilot.py'
$gd = $(if ($env:AC4_GAME_DIR) { $env:AC4_GAME_DIR } else { "D:\SteamLibrary\steamapps\common\Assassin's Creed IV Black Flag" })
$deadline = (Get-Date).AddMinutes(8)
$ps = @()
while ((Get-Date) -lt $deadline) {
  $ps = @(Get-Process AC4BFSP -ErrorAction SilentlyContinue | Sort-Object StartTime)
  if ($ps.Count -eq 2) {
    $inw = @($ps | Where-Object { $l = Join-Path $gd "phase1_log_$($_.Id).txt"; (Test-Path $l) -and (Select-String -Path $l -SimpleMatch '[Tick] in world' -Quiet) })
    if ($inw.Count -eq 2) { break }
  }
  Start-Sleep 3
}
if ($ps.Count -ne 2) { "kill_rig: no two copies in the world"; return }
Start-Sleep 15
function P { param([Parameter(ValueFromRemainingArguments)]$a) & py -3.14 $pilot --pid $a[0] @($a | Select-Object -Skip 1) 2>&1 }
$hostId = $ps[0].Id; $guestId = $ps[1].Id
"kill_rig: host $hostId guest $guestId at $(Get-Date -Format HH:mm:ss)"
foreach ($id in @($hostId, $guestId)) { P $id tap B --sec 0.15 | Out-Null }; Start-Sleep 6
foreach ($id in @($hostId, $guestId)) { P $id tap B --sec 0.15 | Out-Null }; Start-Sleep 4
foreach ($id in @($hostId, $guestId)) { P $id tap B --sec 1.5 | Out-Null }; Start-Sleep 4
P $hostId teleport -4035.4 4087.2 3.0 | Select-Object -Last 1
P $guestId teleport -4031.4 4087.2 3.0 --yaw 180 | Select-Object -Last 1
Start-Sleep 25   # the guards around the dock get scanned, announced and bound
function Pirates($id) {   # fighters (v1 IsFighterRole) within 55 m, nearest first
  $rows = @(P $id scan --r 55)
  $fighter = 'ent=([0-9A-F]{8}) kind=[23] role=(1|3|5|6|15|16|17|23|25|28)\('   # v1 IsFighterRole, the guard lane's filter
  [Console]::Out.WriteLine("scan $id : $($rows[0]) (fighters: $(@($rows | Select-String $fighter).Count))")
  foreach ($row in ($rows | Select-Object -Skip 1 -First 6)) { [Console]::Out.WriteLine("  $row") }
  @($rows | Select-String $fighter | ForEach-Object {
    $p = [regex]::Match($_.Line, 'pos=\(([-\d.]+),([-\d.]+),([-\d.]+)\)')
    [pscustomobject]@{ Ent = $_.Matches[0].Groups[1].Value; X = [double]$p.Groups[1].Value; Y = [double]$p.Groups[2].Value; Z = [double]$p.Groups[3].Value }
  })
}
$hostRows = @(Pirates $hostId | Select-Object -First $HostKills)
$hostTargets = @($hostRows | ForEach-Object { $_.Ent })
"host targets: $($hostTargets -join ' ')"
foreach ($e in $hostTargets) { "host lifehit $e : $(P $hostId lifehit $e 9999 | Select-Object -Last 1)"; Start-Sleep 8 }
Start-Sleep 10
# The guest's copies of the host's targets are dead there (run 3: the guest hit those, and the host ignored hits on its dead
# bodies); skip every body within 1.5 m of a host target's position at the host's scan.
$guestTargets = @(Pirates $guestId | Where-Object { $g = $_; -not @($hostRows | Where-Object {
  [math]::Sqrt(($_.X - $g.X) * ($_.X - $g.X) + ($_.Y - $g.Y) * ($_.Y - $g.Y) + ($_.Z - $g.Z) * ($_.Z - $g.Z)) -lt 1.5 }).Count } |
  ForEach-Object { $_.Ent } | Select-Object -First ($GuestKills + 6))
"guest targets: $($guestTargets -join ' ')"
$done = 0
foreach ($e in $guestTargets) {
  if ($done -ge $GuestKills) { break }
  $r = P $guestId lifehit $e 9999 | Select-Object -Last 1
  "guest lifehit $e : $r"
  if ($r -match 'life before (\d+) after (\d+)' -and $Matches[1] -eq $Matches[2] -and [int]$Matches[1] -gt 0) { $done++ }   # blocked = a bound copy
  Start-Sleep 8
}
"kill_rig: done, guest hits on bound copies $done, $(Get-Date -Format HH:mm:ss)"
