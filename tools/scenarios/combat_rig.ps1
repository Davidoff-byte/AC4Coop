# S-combat choreography (beside S-link, Coop.Guards=1 and the arm's Coop.Combat): both players off the helm and onto the Dry
# Tortuga fort dock 4 m apart (as kill_rig.ps1), then
#   phase S (the guest provokes): the guest hits up to 3 live fighters (bound copies) for 5 life each, 5 s apart, then waits
#            25 s. Each hit is blocked on the guest and applied by the host (sync/guards), which calls combat::GuestHit.
#   phase C (context control, the host provokes): the host hits the nearest fighter not used in S for 5 life and posts one
#            fight trigger (stim 257) from Edward to it, then waits 25 s.
# After each phase it copies the host's last "[Stats] combat" line as "mark S: ..." / "mark C: ...".
param([Parameter(Mandatory)][string]$Repo, [int]$GuestHits = 3, [int]$Dmg = 5)
$pilot = Join-Path $Repo 'tools\pilot.py'
$gd = "D:\SteamLibrary\steamapps\common\Assassin's Creed IV Black Flag"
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
if ($ps.Count -ne 2) { "combat_rig: no two copies in the world"; return }
Start-Sleep 15
function P { param([Parameter(ValueFromRemainingArguments)]$a) & py -3.14 $pilot --pid $a[0] @($a | Select-Object -Skip 1) 2>&1 }
$hostId = $ps[0].Id; $guestId = $ps[1].Id
"combat_rig: host $hostId guest $guestId at $(Get-Date -Format HH:mm:ss)"
foreach ($id in @($hostId, $guestId)) { P $id tap B --sec 0.15 | Out-Null }; Start-Sleep 6
foreach ($id in @($hostId, $guestId)) { P $id tap B --sec 0.15 | Out-Null }; Start-Sleep 4
foreach ($id in @($hostId, $guestId)) { P $id tap B --sec 1.5 | Out-Null }; Start-Sleep 4
P $hostId teleport -4035.4 4087.2 3.0 | Select-Object -Last 1
P $guestId teleport -4031.4 4087.2 3.0 --yaw 180 | Select-Object -Last 1
Start-Sleep 25   # the guards around the dock get scanned, announced and bound
function Fighters($id) {   # v1 IsFighterRole within 55 m, nearest first, with positions
  $rows = @(P $id scan --r 55)
  $fighter = 'ent=([0-9A-F]{8}) kind=[23] role=(1|3|5|6|15|16|17|23|25|28)\('
  [Console]::Out.WriteLine("scan $id : $($rows[0]) (fighters: $(@($rows | Select-String $fighter).Count))")
  @($rows | Select-String $fighter | ForEach-Object {
    $p = [regex]::Match($_.Line, 'pos=\(([-\d.]+),([-\d.]+),([-\d.]+)\)')
    [pscustomobject]@{ Ent = $_.Matches[0].Groups[1].Value; X = [double]$p.Groups[1].Value; Y = [double]$p.Groups[2].Value; Z = [double]$p.Groups[3].Value }
  })
}
function Mark($tag) {
  $l = Get-Content (Join-Path $gd "phase1_log_$hostId.txt") | Select-String '\[Stats\] combat ' | Select-Object -Last 1
  "mark ${tag}: $(if ($l) { $l.Line.Substring($l.Line.IndexOf('[Stats]')) } else { '(no [Stats] combat line)' })"
}
# census: every character the host has loaded within 400 m, counted by kind/role (finding a hostile spot for later runs)
$all = @(P $hostId scan --r 400)
"census host: $($all[0])"
$all | Select-Object -Skip 1 | ForEach-Object { $m = [regex]::Match($_, 'kind=(\d) role=(\d+\([^)]*\))'); if ($m.Success) { "kind=$($m.Groups[1].Value) role=$($m.Groups[2].Value)" } } |
  Group-Object | Sort-Object Count -Descending | ForEach-Object { "  census $($_.Count) x $($_.Name)" }
function Near($a, $b) { [math]::Sqrt(($a.X - $b.X) * ($a.X - $b.X) + ($a.Y - $b.Y) * ($a.Y - $b.Y) + ($a.Z - $b.Z) * ($a.Z - $b.Z)) -lt 1.5 }

# phase S
$used = @()
foreach ($t in (Fighters $guestId)) {
  if ($used.Count -ge $GuestHits) { break }
  $r = P $guestId lifehit $t.Ent $Dmg | Select-Object -Last 1
  "guest lifehit $($t.Ent) : $r"
  if ($r -match 'life before (\d+) after (\d+)' -and $Matches[1] -eq $Matches[2] -and [int]$Matches[1] -gt 0) { $used += $t }   # blocked = a bound copy
  Start-Sleep 5
}
"phase S: guest hits on bound copies $($used.Count), $(Get-Date -Format HH:mm:ss)"
Start-Sleep 25
Mark 'S'

# phase C
$c = Fighters $hostId | Where-Object { $h = $_; -not @($used | Where-Object { Near $_ $h }).Count } | Select-Object -First 1
if ($c) {
  "host lifehit $($c.Ent) : $(P $hostId lifehit $c.Ent $Dmg | Select-Object -Last 1)"
  "host stim $($c.Ent) : $(P $hostId stim $c.Ent | Select-Object -Last 1)"
} else { "phase C: no host target" }
Start-Sleep 25
Mark 'C'
"combat_rig: done, $(Get-Date -Format HH:mm:ss)"
