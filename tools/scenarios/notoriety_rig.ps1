# S-notoriety choreography (beside S-link with Coop.SharedNotoriety=<arm>, Havana boot save). Written 2026-12-01, before
# the first run. Every read is the DevTools pilot's own engine read (`pilot notoriety get`: engine/notoriety Get, the
# land level at NotorietyLogic+216), not the sync module's log, so the module under test does not grade itself.
#   R0  both copies read (the context: a manager on both); a copy not at land 0 is cleared (pilot clear), 5 s
#   S1  host `notoriety max` (land level 3); poll the guest until it reads 3, or 6 s       -> line "F1 ..."
#   S2  hold 10 s: 4 samples of both, 2.5 s apart                                          -> lines "H1 ..."
#   S3  host `notoriety clear`; poll the guest until it reads 0, or 6 s                    -> "F2 ..."
#   S4  guest `notoriety max`; poll the host until it reads 3, or 6 s                      -> "F3 ..."
#   S5  guest `notoriety clear`; poll the host until it reads 0, or 6 s                    -> "F4 ..."
#   S6  5 s, then one sample of both                                                       -> "H2 ..."
# A follow time is wall time from the leader's pilot command returning to the first follower read at the target.
# -Kind naval (2026-12-06, the owner's save at sea): the same steps on the naval level (pilot nmax / nclear: level 4,
# sub_169DEE0's own naval max; the read is the pilot's naval level), with 4 for 3 in every target and sample.
param([Parameter(Mandatory)][string]$Repo, [Parameter(Mandatory)][datetime]$After, [Parameter(Mandatory)][string]$AsiHash,
      [ValidateSet('land', 'naval')][string]$Kind = 'land')
$naval = $Kind -eq 'naval'
$maxL = if ($naval) { 4 } else { 3 }
$mMax = if ($naval) { 'nmax' } else { 'max' }
$mClr = if ($naval) { 'nclear' } else { 'clear' }
$pilot = Join-Path $Repo 'tools\pilot.py'
$gd = if ($env:AC4_GAME_DIR) { $env:AC4_GAME_DIR } else { "D:\SteamLibrary\steamapps\common\Assassin's Creed IV Black Flag" }
$stopFile = Join-Path $env:TEMP 'ac4_rig.stop'
$deadline = (Get-Date).AddMinutes(8)
$ps = @()
while ((Get-Date) -lt $deadline) {
  # only copies started by this run with this run's ASI (its "[Build] asi=<sha256>" line, as S-boot's B1): another session's
  # copies never match, even when S-link refused to start ours
  $ps = @(Get-Process AC4BFSP -ErrorAction SilentlyContinue | Where-Object { $_.StartTime -ge $After } | Sort-Object StartTime)
  if ($ps.Count -eq 2) {
    $inw = @($ps | Where-Object { $l = Join-Path $gd "phase1_log_$($_.Id).txt"; (Test-Path $l) -and (Select-String -Path $l -SimpleMatch "[Build] asi=$AsiHash" -Quiet) -and (Select-String -Path $l -SimpleMatch '[Tick] in world' -Quiet) })
    if ($inw.Count -eq 2) { break }
  }
  Start-Sleep 3
}
if ($ps.Count -ne 2) { "notoriety_rig: no two copies in the world"; Set-Content $stopFile "notoriety_rig: no two copies"; return }
Start-Sleep 15
function P { param([Parameter(ValueFromRemainingArguments)]$a) & py -3.14 $pilot --pid $a[0] @($a | Select-Object -Skip 1) 2>&1 }
$hostId = $ps[0].Id; $guestId = $ps[1].Id
"notoriety_rig: host $hostId guest $guestId at $(Get-Date -Format HH:mm:ss)"
# "notoriety get: status 0 level 3 -> 3 enabled 1 naval 0 -> 0 points 0"
function Land($id) {
  $o = "$(P $id notoriety get | Select-Object -Last 1)"
  $m = [regex]::Match($o, 'status (-?\d+) level (-?\d+) -> (-?\d+) enabled (\d+) naval (-?\d+) -> (-?\d+) points (-?\d+)')
  if ($m.Success -and $m.Groups[1].Value -eq '0') { [int]$m.Groups[$(if ($naval) { 6 } else { 3 })].Value } else { -9 }
}
function Cmd($id, $who, $mode, $tag) {
  $o = "$(P $id notoriety $mode | Select-Object -Last 1)"
  "$tag $who $mode : $o"
}
function Follow($tag, $leaderId, $leader, $mode, $followerId, $follower, $want) {
  Cmd $leaderId $leader $mode "C$tag"
  $t0 = Get-Date; $n = 0; $last = -9
  while (((Get-Date) - $t0).TotalSeconds -lt 6) {
    $last = Land $followerId; $n++
    if ($last -eq $want) { return "$tag $follower follow $want after $([math]::Round(((Get-Date) - $t0).TotalSeconds, 2)) s (polls $n)" }
  }
  "$tag $follower follow none in 6 s (want $want, last $last, polls $n)"
}
$h0 = Land $hostId; $g0 = Land $guestId
"R0 host $h0 guest $g0"
if ($h0 -lt 0 -or $g0 -lt 0) { "notoriety_rig: ABORT (no notoriety manager read: host $h0 guest $g0)"; Set-Content $stopFile "notoriety_rig abort: no manager"; return }
if ($h0 -ne 0) { Cmd $hostId 'host' $mClr 'R0c' }
if ($g0 -ne 0) { Cmd $guestId 'guest' $mClr 'R0c' }
Start-Sleep 5
"R0 after host $(Land $hostId) guest $(Land $guestId)"
"kind $Kind"
Follow 'F1' $hostId 'host' $mMax $guestId 'guest' $maxL
for ($i = 1; $i -le 4; $i++) { Start-Sleep -Milliseconds 2500; "H1 sample $i host $(Land $hostId) guest $(Land $guestId)" }
Follow 'F2' $hostId 'host' $mClr $guestId 'guest' 0
Start-Sleep 3
Follow 'F3' $guestId 'guest' $mMax $hostId 'host' $maxL
Start-Sleep 3
Follow 'F4' $guestId 'guest' $mClr $hostId 'host' 0
Start-Sleep 5
"H2 sample 1 host $(Land $hostId) guest $(Land $guestId)"
"notoriety_rig done at $(Get-Date -Format HH:mm:ss)"
Set-Content $stopFile "notoriety_rig done"
