# S-boot (docs/v2/ARCHITECTURE.md s9): two copies on this PC boot into the world with an ASI and stay alive.
#   tools\scenarios\S-boot.ps1 -Asi bin\v2\DevTools\AC4Coop.asi [-Ini v2\AC4Coop.ini] [-Minutes 10] [-SaveFrom <dir with *.save>]
# -Ini installs that ini for the run (restored after) with [Pilot] Enabled=1, so the pilot can drive the boot;
# -Set 'Net.Mode=join','Net.PeerPort=47801' overrides keys in it. -Copies 1 starts one copy (solo tests with tools\v2peer.py);
# -Copies 3 a third (N players, docs/v2/design/n-players.md; tools\scenarios\S-three.ps1), placed top-left; -Copies 4 a
# fourth (2026-12-06, S-three -Players 4), bottom-right.
# PASS iff, on every copy:
#   B1 the log names the build ("[Build] asi=<sha256 of -Asi>")
#   B2 "[Init] done: N hook site(s), 0 refused" and the manifest has every expected site (-Sites)
#   B3 "[Tick] in world" within 4 min of start, via tools\pilot.py boot
#   B4 median "[Stats] tick hz" >= 20 over the soak
#   B5 both processes alive after -Minutes, no AC4Coop_crashctx_<pid>_*.txt, no dump
# Saves, ini and ASI are backed up first and restored in every case. Started from the exe, never Steam. Rig lock held.
# The display is kept awake for the run (tools\keep_awake.ps1): asleep, the copies run at ~30 fps instead of ~60.
param(
  [Parameter(Mandatory)][string]$Asi,
  [int]$Minutes = 10,
  [string]$SaveFrom = '',
  [string]$GuestSaveFrom = '',   # S-save: these *.save replace the disk save after the host's boot scan, before copy 2 starts
  [int]$GuestAfterSec = 15,
  [string]$Ini = '',   # PowerShell names ignore case: never name another variable $ini (2026-11-28: it overwrote this one)
  [string[]]$Set = @(),
  [ValidateRange(1, 4)][int]$Copies = 2,
  [string[]]$Sites = @('tick/HumanUpdate', 'boot/CreateMutexW', 'boot/WindowStyle', 'boot/NoPause', 'boot/BinkOpen', 'boot/TitleStartUpdate', 'boot/TitleSlotHover'),
  [string]$GameDir = $(if ($env:AC4_GAME_DIR) { $env:AC4_GAME_DIR } else { "D:\SteamLibrary\steamapps\common\Assassin's Creed IV Black Flag" })
)
$ErrorActionPreference = 'Stop'
$tools = Split-Path (Split-Path $MyInvocation.MyCommand.Path)
$lock = 'D:\AC4-RE\rig.lock'
$stopFile = Join-Path $env:TEMP 'ac4_rig.stop'
Remove-Item $stopFile -Force -ErrorAction SilentlyContinue   # a stale one from an earlier run would end this one at once
$exe = Join-Path $GameDir 'AC4BFSP.exe'; $gameIni = Join-Path $GameDir 'AC4Coop.ini'; $gameAsi = Join-Path $GameDir 'AC4Coop.asi'
$saves = Join-Path $GameDir 'save3dmgames'
if (Get-Process AC4BFSP -ErrorAction SilentlyContinue) { throw 'AC4BFSP already running' }
if (Test-Path $lock) { throw "rig locked: $(Get-Content $lock)" }
$asiHash = (Get-FileHash $Asi -Algorithm SHA256).Hash.ToLower()
$bk = "D:\AC4-RE\deploy-backups\$(Get-Date -Format yyyyMMdd-HHmmss)-S-boot"
New-Item -ItemType Directory -Force $bk | Out-Null
# Taken atomically (create-new fails if it exists): several sessions wait for the rig, and a Test-Path then a write lets two
# waiters released together both start (2026-12-01: 9 sessions queued on one rig)
try { $fs = [IO.File]::Open($lock, [IO.FileMode]::CreateNew, [IO.FileAccess]::Write); $sw = New-Object IO.StreamWriter($fs); $sw.Write("S-boot $Asi $(Get-Date -Format s)"); $sw.Close() }
catch { throw "rig locked (taken by another run just now): $(Get-Content $lock -ErrorAction SilentlyContinue)" }
if (Get-Process AC4BFSP -ErrorAction SilentlyContinue) { Remove-Item $lock -ErrorAction SilentlyContinue; throw 'AC4BFSP already running' }
$results = [ordered]@{}; $ids = @()
$awake = Start-Process powershell -ArgumentList @('-NoProfile', '-File', (Join-Path $tools 'keep_awake.ps1'), '-Minutes', ($Minutes + 20)) -WindowStyle Hidden -PassThru
try {
  Copy-Item $gameIni, $gameAsi $bk -Force
  if (Test-Path $saves) { Copy-Item $saves (Join-Path $bk 'save3dmgames') -Recurse -Force }
  if ($SaveFrom) { Copy-Item (Join-Path $SaveFrom '*.save') $saves -Force }
  Copy-Item $Asi $gameAsi -Force
  if ($Ini) {
    # [Pilot] Enabled=1 in the installed copy; no BOM (GetPrivateProfileStringA would not see the first section).
    $over = @{}; foreach ($kv in (@('Pilot.Enabled=1', 'Boot.AutoContinue=1') + $Set)) { $k, $v = $kv -split '=', 2; $over[$k.ToLower()] = $v }
    $sec = ''; $lines = foreach ($l in (Get-Content $Ini)) {
      if ($l -match '^\s*\[(.+)\]') { $sec = $Matches[1] }
      $name = if ($l -match '^\s*([^;=\s]+)\s*=') { $Matches[1] } else { '' }
      $key = "$sec.$name".ToLower()
      if ($name -and $over.ContainsKey($key)) { "$name=$($over[$key])"; $over.Remove($key) } else { $l }
    }
    if ($over.Count) { throw "S-boot -Set keys not in the ini: $($over.Keys -join ', ')" }
    [IO.File]::WriteAllLines($gameIni, [string[]]$lines, (New-Object Text.UTF8Encoding $false))
    "ini $Ini -> game ([Pilot] Enabled=1$(if ($Set) { '; ' + ($Set -join ', ') }))"
  }
  "asi $($asiHash.Substring(0,16)) -> game; backup $bk"
  $runStart = (Get-Date).AddSeconds(-2)
  $a = Start-Process -FilePath $exe -WorkingDirectory $GameDir -PassThru
  $ids = @($a.Id)
  if ($Copies -ge 2 -and $GuestSaveFrom) {   # the game reads every slot ~3 s after start (SV1); copy 2 then reads these
    Start-Sleep $GuestAfterSec; Copy-Item (Join-Path $GuestSaveFrom '*.save') $saves -Force; "guest saves from $GuestSaveFrom after $GuestAfterSec s"
  }
  if ($Copies -ge 2) { Start-Sleep 6; $b = Start-Process -FilePath $exe -WorkingDirectory $GameDir -PassThru; $ids += $b.Id }
  if ($Copies -ge 3) { Start-Sleep 6; $c = Start-Process -FilePath $exe -WorkingDirectory $GameDir -PassThru; $ids += $c.Id }
  if ($Copies -ge 4) { Start-Sleep 6; $d = Start-Process -FilePath $exe -WorkingDirectory $GameDir -PassThru; $ids += $d.Id }
  "copies: $($ids -join ', ')"
  $t0 = Get-Date
  # First try on every copy at once (they were booted one after the other: the guest waited out the host's boot), then
  # the old one-by-one retries for any copy not in the world yet.
  $first = @{}
  foreach ($id in $ids) {
    $out = Join-Path $env:TEMP "s_boot_$id.txt"
    $first[$id] = Start-Process py -ArgumentList @('-3.14', "`"$(Join-Path $tools 'pilot.py')`"", '--pid', $id, 'boot', '--pulses', '4', '--wait', '6', '--fps', 0) -RedirectStandardOutput $out -NoNewWindow -PassThru
  }
  foreach ($id in $ids) { if (-not $first[$id].WaitForExit(120000)) { $first[$id] | Stop-Process -Force } }
  foreach ($id in $ids) {
    $last = (Get-Content (Join-Path $env:TEMP "s_boot_$id.txt") -ErrorAction SilentlyContinue | Select-Object -Last 1) -join ''
    "boot $id try 1 (parallel) : $last"
    $ok = $last -match '^in world'
    for ($t = 2; $t -le 4 -and -not $ok; $t++) {
      $out = Join-Path $env:TEMP "s_boot_$id.txt"
      $bp = Start-Process py -ArgumentList @('-3.14', "`"$(Join-Path $tools 'pilot.py')`"", '--pid', $id, 'boot', '--pulses', '4', '--wait', '6', '--fps', 0) -RedirectStandardOutput $out -NoNewWindow -PassThru
      if (-not $bp.WaitForExit(120000)) { $bp | Stop-Process -Force }
      $last = (Get-Content $out -ErrorAction SilentlyContinue | Select-Object -Last 1) -join ''
      "boot $id try $t : $last"; $ok = $last -match '^in world'
    }
  }
  if ($Copies -eq 2) { & (Join-Path $tools 'arrange_windows.ps1') $a.Id $b.Id -Resize | Out-Null }
  if ($Copies -eq 3) { & (Join-Path $tools 'arrange_windows.ps1') $a.Id $b.Id -TopLeft $c.Id -Resize | Out-Null }
  if ($Copies -eq 4) { & (Join-Path $tools 'arrange_windows.ps1') $a.Id $b.Id -TopLeft $c.Id -BottomRight $d.Id -Resize | Out-Null }
  $deadline = $t0.AddMinutes($Minutes)
  # A scenario rig ends the run early by writing %TEMP%\ac4_rig.stop (done, or a failed precondition): runs no longer
  # idle out the full -Minutes after the rig has finished (2026-11-29: ~5 of every 12 minutes).
  while ((Get-Date) -lt $deadline) {
    Start-Sleep 5
    if (Test-Path $stopFile) { "stop file at $([int]((Get-Date) - $t0).TotalSeconds) s: $(Get-Content $stopFile -ErrorAction SilentlyContinue)"; break }
    $alive = @($ids | Where-Object { Get-Process -Id $_ -ErrorAction SilentlyContinue })
    if ($alive.Count -lt $Copies) { "copy exited at $([int]((Get-Date) - $t0).TotalSeconds) s"; break }
  }
  foreach ($id in $ids) {
    $log = Join-Path $GameDir "phase1_log_$id.txt"
    $txt = if (Test-Path $log) { Get-Content $log } else { @() }
    $b1 = [bool]($txt | Select-String -SimpleMatch "[Build] asi=$asiHash")
    $init = $txt | Select-String '\[Init\] done: (\d+) hook site\(s\), (\d+) refused' | Select-Object -Last 1
    $missing = @($Sites | Where-Object { $o, $n = $_ -split '/'; -not ($txt | Select-String -Pattern ('\[Hooks\]\s+' + [regex]::Escape($o) + '\s+' + [regex]::Escape($n) + '\s')) })
    $b2 = $init -and $init.Matches[0].Groups[2].Value -eq '0' -and $missing.Count -eq 0
    $b3 = [bool]($txt | Select-String '\[Tick\] in world')
    $hz = @($txt | Select-String '\[Stats\] tick hz=([\d.]+)' | ForEach-Object { [double]$_.Matches[0].Groups[1].Value } | Sort-Object)
    $med = if ($hz.Count) { $hz[[int]($hz.Count / 2)] } else { 0 }
    $b4 = $med -ge 20
    # Only files written during this run: pids are reused, and an old crashctx of an earlier process with the same pid
    # failed a clean run (S-foot 2026-11-28 23:2x: AC4Coop_crashctx_24228_1.txt was from 00:58 that morning).
    $crash = @(Get-ChildItem (Join-Path $GameDir "AC4Coop_crashctx_${id}_*.txt") -ErrorAction SilentlyContinue | Where-Object LastWriteTime -ge $runStart).Count
    $dumpFile = Get-Item "$env:LOCALAPPDATA\CrashDumps\AC4BFSP.exe.$id.dmp" -ErrorAction SilentlyContinue
    $dump = [bool]($dumpFile -and $dumpFile.LastWriteTime -ge $runStart)
    $b5 = [bool](Get-Process -Id $id -ErrorAction SilentlyContinue) -and $crash -eq 0 -and -not $dump
    $results["$id"] = "B1=$b1 B2=$b2 (init: $($init.Line -replace '.*\[Init\] ', ''); missing: $($missing -join ',')) B3=$b3 B4=$b4 (median hz $med, n $($hz.Count)) B5=$b5 (crash $crash dump $dump)"
  }
} finally {
  Get-Process AC4BFSP -ErrorAction SilentlyContinue | ForEach-Object { [void]$_.CloseMainWindow() }; Start-Sleep 8
  Get-Process AC4BFSP -ErrorAction SilentlyContinue | Stop-Process -Force; Start-Sleep 2
  Copy-Item (Join-Path $bk 'AC4Coop.ini') $gameIni -Force
  # A crashed copy can hold the ASI for a while after Stop-Process (S-stealth arm 0 run 1, 2026-11-30: the restore threw
  # and left the DevTools ASI and the rig lock in place): retry for up to 30 s.
  for ($try = 1; ; ++$try) {
    try { Copy-Item (Join-Path $bk 'AC4Coop.asi') $gameAsi -Force -ErrorAction Stop; break }
    catch { if ($try -ge 15) { "restore: the ASI is still in use after 30 s: $($_.Exception.Message)"; break }; Start-Sleep 2 }
  }
  if (Test-Path (Join-Path $bk 'save3dmgames')) { Copy-Item (Join-Path $bk 'save3dmgames\*') $saves -Recurse -Force }
  Remove-Item $lock -ErrorAction SilentlyContinue
  if ($awake) { $awake | Stop-Process -Force -ErrorAction SilentlyContinue }
  "restored ini/asi/saves; lock released"
}
$pass = $true
foreach ($k in $results.Keys) { "$k : $($results[$k])"; if ($results[$k] -match '=False') { $pass = $false } }
if ($results.Count -lt $Copies) { $pass = $false }
"S-boot " + $(if ($pass) { 'PASS' } else { 'FAIL' })
