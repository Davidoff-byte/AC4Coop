# S-identity choreography (beside S-link with Coop.Guards=1, Coop.GuardKeyBind=1, Coop.Avatar=1): both players stand
# together where guards are, so the host's scan around the guest covers the guest's own fighters, then hold.
#  - Dry Tortuga save (sea world): off the helm, both onto the fort dock 4 m apart (as reload_rig.ps1).
#  - Havana boot save (|x| < 1500): both 3-5 m from the host's fighter nearest Havana's soldier spot (33, -75)
#    (combat_rig.ps1's anchor), on ground found by the pilot.
# After a 30 s settle it marks the guest's "[Stats] identity guest" line every 15 s for $Hold s, then ends the run.
param([Parameter(Mandatory)][string]$Repo, [int]$Hold = 60)
$pilot = Join-Path $Repo 'tools\pilot.py'
$gd = $(if ($env:AC4_GAME_DIR) { $env:AC4_GAME_DIR } else { "D:\SteamLibrary\steamapps\common\Assassin's Creed IV Black Flag" })
$stopFile = Join-Path $env:TEMP 'ac4_rig.stop'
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
if ($ps.Count -ne 2) { "identity_rig: no two copies in the world"; Set-Content $stopFile "identity_rig: no two copies"; return }
Start-Sleep 15
function P { param([Parameter(ValueFromRemainingArguments)]$a) & py -3.14 $pilot --pid $a[0] @($a | Select-Object -Skip 1) 2>&1 }
$hostId = $ps[0].Id; $guestId = $ps[1].Id
"identity_rig: host $hostId guest $guestId at $(Get-Date -Format HH:mm:ss)"
$sm = [regex]::Match("$(P $hostId status)", 'pos=\(([-\d.]+), ([-\d.]+), ([-\d.]+)\)')
$havana = $sm.Success -and [math]::Abs([double]$sm.Groups[1].Value) -lt 1500 -and [double]$sm.Groups[1].Value -ne 0
"boot: host at ($($sm.Groups[1].Value), $($sm.Groups[2].Value), $($sm.Groups[3].Value)) -> $(if ($havana) { 'Havana' } else { 'sea world' })"
function Rows($id, $r) {
  @(P $id scan --r $r | Select-Object -Skip 1 | ForEach-Object {
    $m = [regex]::Match($_, 'ent=([0-9A-F]{8}) kind=(\d) role=(\d+)\(([^)]*)\).*pos=\(([-\d.]+),([-\d.]+),([-\d.]+)\)')
    if ($m.Success) { [pscustomobject]@{ Ent = $m.Groups[1].Value; Kind = [int]$m.Groups[2].Value; Role = [int]$m.Groups[3].Value;
                                         X = [double]$m.Groups[5].Value; Y = [double]$m.Groups[6].Value; Z = [double]$m.Groups[7].Value } }
  })
}
function GroundNear($id, $t, $r) {
  foreach ($rr in @($r, ($r + 1), [math]::Max(1.5, $r - 1))) {
    foreach ($d in @(@(1, 0), @(-1, 0), @(0, 1), @(0, -1), @(0.7, 0.7), @(-0.7, -0.7), @(0.7, -0.7), @(-0.7, 0.7))) {
      $x = $t.X + $d[0] * $rr; $y = $t.Y + $d[1] * $rr
      $m = [regex]::Match("$(P $id ground $x $y ($t.Z + 3) | Select-Object -Last 1)", 'ground z=([-\d.]+)')
      if ($m.Success -and [math]::Abs([double]$m.Groups[1].Value - $t.Z) -lt 1.5) { return @($x, $y, ([double]$m.Groups[1].Value + 0.3)) }
    }
  }
  $null
}
if (-not $havana) {
  foreach ($id in @($hostId, $guestId)) { P $id tap B --sec 0.15 | Out-Null }; Start-Sleep 6
  foreach ($id in @($hostId, $guestId)) { P $id tap B --sec 0.15 | Out-Null }; Start-Sleep 4
  foreach ($id in @($hostId, $guestId)) { P $id tap B --sec 1.5 | Out-Null }; Start-Sleep 4
  "place: host $(P $hostId teleport -4035.4 4087.2 3.0 | Select-Object -Last 1)"
  "place: guest $(P $guestId teleport -4031.4 4087.2 3.0 --yaw 180 | Select-Object -Last 1)"
} else {
  $fighterRoles = @(1, 3, 5, 6, 15, 16, 17, 25, 28)   # v1 IsFighterRole without the crew role 23
  $sold = @(Rows $hostId 400 | Where-Object { $_.Kind -in 2, 3 -and $_.Role -in $fighterRoles } |
            Sort-Object { ($_.X - 33) * ($_.X - 33) + ($_.Y + 75) * ($_.Y + 75) })
  "havana: $($sold.Count) host fighters within 400 m"
  $t = $sold | Select-Object -First 1
  if (-not $t) { "identity_rig: ABORT (no fighter near Havana's soldier spot)"; Set-Content $stopFile "identity_rig abort: no fighter"; return }
  $hp = GroundNear $hostId $t 4; $gp = GroundNear $guestId $t 6
  if (-not $hp -or -not $gp) { "identity_rig: ABORT (no ground near $($t.Ent))"; Set-Content $stopFile "identity_rig abort: no ground"; return }
  "place: host $(P $hostId teleport $hp[0] $hp[1] $hp[2] | Select-Object -Last 1) near $($t.Ent) at ($($t.X), $($t.Y), $($t.Z))"
  "place: guest $(P $guestId teleport $gp[0] $gp[1] $gp[2] | Select-Object -Last 1)"
}
function Mark($tag) {
  foreach ($r in @(@('host', $hostId, '\[Stats\] guardkeys host'), @('guest', $guestId, '\[Stats\] identity guest'))) {
    $l = Get-Content (Join-Path $gd "phase1_log_$($r[1]).txt") | Select-String $r[2] | Select-Object -Last 1
    "mark $tag $($r[0]): $(if ($l) { $l.Line.Substring($l.Line.IndexOf('[Stats]')) } else { '(none)' })"
  }
}
Start-Sleep 30
"hold from $(Get-Date -Format HH:mm:ss)"
"hold-start"
for ($t = 0; $t -le $Hold; $t += 15) { Mark "t$t"; if ($t -lt $Hold) { Start-Sleep 15 } }
"identity_rig: done, $(Get-Date -Format HH:mm:ss)"
Start-Sleep 5
Set-Content $stopFile "identity_rig done"
