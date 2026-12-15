# aim_rig (2026-12-06, S-aim): the guest holds a pad input that should raise a layer-1 overlay (pistol aim, draw) while
# its right stick sweeps the aim, then lets go and stands idle. -Inputs lists the inputs (pilot pad --buttons / --lt
# form: 'Y', 'LT', 'LB', 'RB', 'LT+Y' ...); each runs -Reps times: 2.5 s held, the right stick right then left at half time (no release between),
# then -IdleSec neutral. Prints "aim <input> rep <k> guestLogLine <n> hostLogLine <n>" before each hold and
# "phase E ..." at the end, for the judge.
param([Parameter(Mandatory)][string]$Repo, [string[]]$Inputs = @('Y'), [int]$Reps = 6, [double]$IdleSec = 6, [string]$Owner = '')
$Inputs = @($Inputs | ForEach-Object { $_ -split ',' } | Where-Object { $_ })   # -File passes 'Y,LT' as one string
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
if ($ps.Count -ne 2) { "aim_rig: no two copies in the world"; Set-Content $stopFile "aim_rig: no two copies"; return }
if ($Owner -and "$(Get-Content 'D:\AC4-RE\rig.lock' -ErrorAction SilentlyContinue)" -notlike "*$Owner*") { "aim_rig: ABORT (rig.lock is not this run's)"; return }
Start-Sleep 20
function P { param([Parameter(ValueFromRemainingArguments)]$a) & py -3.14 $pilot --pid $a[0] @($a | Select-Object -Skip 1) 2>&1 }
$hostId = $ps[0].Id; $guestId = $ps[1].Id
$lh = Join-Path $gd "phase1_log_$hostId.txt"; $lj = Join-Path $gd "phase1_log_$guestId.txt"
function Lines { "guestLogLine $(@(Get-Content $lj).Count) hostLogLine $(@(Get-Content $lh).Count)" }
"aim_rig: host $hostId guest $guestId"
foreach ($in in $Inputs) {
  $parts = $in -split '\+'
  $btn = ($parts | Where-Object { $_ -notin 'LT', 'RT' }) -join '+'
  $padArgs = @(); if ($btn) { $padArgs += @('--buttons', $btn) }
  if ($parts -contains 'LT') { $padArgs += @('--lt', '255') }
  if ($parts -contains 'RT') { $padArgs += @('--rt', '255') }
  for ($k = 1; $k -le $Reps; ++$k) {
    if (Test-Path $stopFile) { "aim_rig: stop file"; return }
    "aim $in rep $k $(Lines)"
    P $guestId pad @padArgs --rx 0.6 --rx2 -0.6 --sec 2.5 | Out-Null
    "idle $in rep $k $(Lines)"
    Start-Sleep -Milliseconds ([int]($IdleSec * 1000))
  }
}
"phase E at $(Lines)"
