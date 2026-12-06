# S-2pc-local (docs/v2/evidence/two-machine.md, "Local dry run"): the two-machine kit end to end on this PC.
# Installs the kit into the game folder, runs its setup (host role: ini + preflight), starts the host, waits for its LAN
# code, puts the kit's guest ini in place (arm code: with JoinCode=<the host's LAN code>; arm f8: no JoinCode, then the
# code on the clipboard and F8 pressed in the guest's window), starts the guest, holds -Minutes after the join, closes
# the guest first and then the host (the guide's order), zips the logs with the kit's collect.ps1 and judges the zip
# with tools\two_machine_judge.py --min-minutes 10.
# PASS iff the judge's last line is "S-2pc PASS (LAN)". Everything installed is backed up first and restored after.
#   tools\scenarios\S-2pc-local.ps1 -Kit <dist\AC4Coop-CoopTest-<commit>> -Arm code|f8 [-Minutes 13] [-SaveFrom <dir>]
param(
  [Parameter(Mandatory)][string]$Kit,
  [Parameter(Mandatory)][ValidateSet('code', 'f8')][string]$Arm,
  [int]$Minutes = 13,
  [ValidateSet(1, 2)][int]$Session = 1,   # 2026-12-06 (infrastructure): 2 = the kit's session-2 inis (every feature on)
  [string]$SaveFrom = '',
  [string]$Asi = '',          # 2026-12-06 (JoinerClock): this ASI replaces the kit's (DevTools for [Net] ClockSkewSec)
  [string[]]$GuestSet = @(),  # Section.Key=Value lines set in the guest's ini (each key must be in it)
  [string]$GameDir = $(if ($env:AC4_GAME_DIR) { $env:AC4_GAME_DIR } else { "D:\SteamLibrary\steamapps\common\Assassin's Creed IV Black Flag" })
)
$ErrorActionPreference = 'Stop'
$tools = Split-Path (Split-Path $MyInvocation.MyCommand.Path)
$lock = 'D:\AC4-RE\rig.lock'
$exe = Join-Path $GameDir 'AC4BFSP.exe'; $gameIni = Join-Path $GameDir 'AC4Coop.ini'
$saves = Join-Path $GameDir 'save3dmgames'
$run = Join-Path $env:TEMP "s2pc_local_$Arm`_$(Get-Date -Format yyyyMMdd-HHmmss)"
New-Item -ItemType Directory -Force $run | Out-Null
if (Get-Process AC4BFSP -ErrorAction SilentlyContinue) { throw 'AC4BFSP already running' }
try { $fs = [IO.File]::Open($lock, [IO.FileMode]::CreateNew, [IO.FileAccess]::Write); $sw = New-Object IO.StreamWriter($fs); $sw.Write("S-2pc-local $Arm $(Get-Date -Format s)"); $sw.Close() }
catch { throw "rig locked: $(Get-Content $lock -ErrorAction SilentlyContinue)" }
Add-Type @'
using System; using System.Runtime.InteropServices;
public static class S2pcKey {
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
  [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int c);
  [DllImport("user32.dll")] public static extern void keybd_event(byte vk, byte scan, uint flags, UIntPtr extra);
  public static bool Press(IntPtr h, byte vk) {
    keybd_event(0x12, 0, 0, UIntPtr.Zero); keybd_event(0x12, 0, 2, UIntPtr.Zero);   // an Alt tap lets SetForegroundWindow through
    ShowWindow(h, 9); SetForegroundWindow(h); System.Threading.Thread.Sleep(400);
    if (GetForegroundWindow() != h) return false;
    keybd_event(vk, 0, 0, UIntPtr.Zero); System.Threading.Thread.Sleep(150); keybd_event(vk, 0, 2, UIntPtr.Zero);
    return true;
  }
}
'@
function LogOf($id) { Join-Path $GameDir "phase1_log_$id.txt" }
function WaitLine($id, $pat, $sec) {
  $end = (Get-Date).AddSeconds($sec)
  while ((Get-Date) -lt $end) {
    $p = LogOf $id
    # 2026-12-06 (S-clock arm F try 1): a reused pid leaves an older run's log under the same name until the new copy
    # truncates it; that log's "[Tick] in world" sent F8 at 5 s. Only a log written since the process started counts.
    $st = (Get-Process -Id $id -ErrorAction SilentlyContinue).StartTime
    if ((Test-Path $p) -and $st -and (Get-Item -LiteralPath $p).LastWriteTime -ge $st.AddSeconds(-1)) { $m = Select-String -LiteralPath $p -Pattern $pat | Select-Object -Last 1; if ($m) { return $m } }
    if (-not (Get-Process -Id $id -ErrorAction SilentlyContinue)) { return $null }
    Start-Sleep 2
  }
  $null
}
$bk = "D:\AC4-RE\deploy-backups\$(Get-Date -Format yyyyMMdd-HHmmss)-S-2pc-local"
New-Item -ItemType Directory -Force $bk | Out-Null
$kitItems = @(Get-ChildItem -LiteralPath $Kit)
$added = @($kitItems | Where-Object { -not (Test-Path -LiteralPath (Join-Path $GameDir $_.Name)) } | ForEach-Object { Join-Path $GameDir $_.Name })
$replaced = @($kitItems | Where-Object { -not $_.PSIsContainer -and (Test-Path -LiteralPath (Join-Path $GameDir $_.Name)) } | ForEach-Object Name)
$awake = Start-Process powershell -ArgumentList @('-NoProfile', '-File', (Join-Path $tools 'keep_awake.ps1'), '-Minutes', ($Minutes + 20)) -WindowStyle Hidden -PassThru
$verdict = 'S-2pc-local FAIL (not run to the end)'
$runStart = (Get-Date).AddSeconds(-2)
try {
  foreach ($n in @($replaced + 'AC4Coop.ini')) { $p = Join-Path $GameDir $n; if (Test-Path -LiteralPath $p) { Copy-Item -LiteralPath $p -Destination (Join-Path $bk $n) -Force } }
  if (Test-Path $saves) { Copy-Item $saves (Join-Path $bk 'save3dmgames') -Recurse -Force }
  "kit $Kit -> game (added: $(($added | ForEach-Object { Split-Path $_ -Leaf }) -join ', '); replaced: $($replaced -join ', ')); backup $bk"
  Copy-Item -Path (Join-Path $Kit '*') -Destination $GameDir -Recurse -Force
  if ($SaveFrom) { Copy-Item (Join-Path $SaveFrom '*.save') $saves -Force }
  if ($Asi) { Copy-Item -LiteralPath $Asi -Destination (Join-Path $GameDir 'AC4Coop.asi') -Force; "asi $Asi -> game" }
  # the kit's own setup for the host: the ini and the preflight, as a tester would run it
  & (Join-Path $GameDir 'AC4Coop-2pc\setup.ps1') -Role host -Session $Session *>&1 | ForEach-Object { "setup: $_" }
  Copy-Item -LiteralPath (Join-Path $GameDir 'AC4Coop-2pc\preflight.txt') -Destination (Join-Path $run 'preflight-host.txt') -ErrorAction SilentlyContinue
  $h = Start-Process -FilePath $exe -WorkingDirectory $GameDir -PassThru
  "host pid $($h.Id)"
  $code = WaitLine $h.Id '\[Lobby\] host LAN code (\S+)' 300
  if (-not $code) { throw 'the host logged no LAN code in 5 min' }
  $lan = $code.Matches[0].Groups[1].Value
  "host LAN code $lan; $((WaitLine $h.Id '\[Lobby\] host verdict=.*' 60).Line -replace '^\s*[\d.]+\s+\d+\s+\w\s+', '')"
  # the guest's ini: the kit's, written after the host read its own (one game folder for both copies)
  $g = [IO.File]::ReadAllLines((Join-Path $GameDir "AC4Coop-2pc\AC4Coop-GUEST$(if ($Session -eq 2) { '-ALL' }).ini"))
  if ($Arm -eq 'code') { $g = $g | ForEach-Object { if ($_ -match '^JoinCode=') { "JoinCode=$lan" } else { $_ } } }
  foreach ($kv in $GuestSet) {
    $sk, $v = $kv -split '=', 2; $sec, $k = $sk -split '\.', 2; $cur = ''; $hit = $false
    $g = $g | ForEach-Object { if ($_ -match '^\s*\[(.+)\]') { $cur = $Matches[1] }; if ($cur -eq $sec -and $_ -match "^$k=") { $hit = $true; "$k=$v" } else { $_ } }
    if (-not $hit) { throw "guest ini has no $sk" }
    "guest ini: $sk=$v"
  }
  [IO.File]::WriteAllLines($gameIni, [string[]]$g, (New-Object Text.UTF8Encoding $false))
  $gp = Start-Process -FilePath $exe -WorkingDirectory $GameDir -PassThru
  "guest pid $($gp.Id)"
  if (-not (WaitLine $gp.Id '\[Tick\] in world' 300)) { throw 'the guest was not in the world in 5 min' }
  if ($Arm -eq 'f8') {
    Start-Sleep 5
    $joined = $null
    for ($try = 1; $try -le 4 -and -not $joined; ++$try) {
      Set-Clipboard -Value $lan
      $w = (Get-Process -Id $gp.Id).MainWindowHandle
      $ok = [S2pcKey]::Press($w, 0x77)
      "F8 try $try in the guest window: foreground $ok"
      $joined = WaitLine $gp.Id '\[Lobby\] join by code' 15
    }
    if (-not $joined) { throw 'F8 did not join in 4 tries' }
    "guest: $($joined.Line -replace '^\s*[\d.]+\s+\d+\s+\w\s+', '')"
  }
  & (Join-Path $tools 'arrange_windows.ps1') $h.Id $gp.Id -Resize | Out-Null
  if (-not (WaitLine $gp.Id '\[Net\] peer 0 joined' 60)) { throw 'the guest never joined the host' }
  "joined; holding $Minutes min"
  $deadline = (Get-Date).AddMinutes($Minutes)
  while ((Get-Date) -lt $deadline) {
    Start-Sleep 5
    if (-not (Get-Process -Id $h.Id -ErrorAction SilentlyContinue) -or -not (Get-Process -Id $gp.Id -ErrorAction SilentlyContinue)) { 'a copy exited early'; break }
  }
} catch {
  "error: $($_.Exception.Message)"
} finally {
  # the guide's order: the guest closes first, then the host
  foreach ($p in @($gp, $h)) {
    if ($p -and (Get-Process -Id $p.Id -ErrorAction SilentlyContinue)) { [void](Get-Process -Id $p.Id).CloseMainWindow(); Start-Sleep 12 }
  }
  Get-Process AC4BFSP -ErrorAction SilentlyContinue | Stop-Process -Force; Start-Sleep 2
  & (Join-Path $GameDir 'AC4Coop-2pc\collect.ps1') -Hours 1 -OutDir $run -NoShow *>&1 | ForEach-Object { "collect: $_" }
  foreach ($f in Get-ChildItem -LiteralPath $bk -File) { for ($try = 1; $try -le 15; ++$try) { try { Copy-Item -LiteralPath $f.FullName -Destination (Join-Path $GameDir $f.Name) -Force -ErrorAction Stop; break } catch { Start-Sleep 2 } } }
  foreach ($a in $added) { Remove-Item -LiteralPath $a -Recurse -Force -ErrorAction SilentlyContinue }
  # the kit's setup kept the old ini as AC4Coop.ini.bak-<time>; the backup above restored it, so drop that copy
  Get-ChildItem -LiteralPath $GameDir -Filter 'AC4Coop.ini.bak-*' | Where-Object CreationTime -ge $runStart | Remove-Item -Force
  if (Test-Path (Join-Path $bk 'save3dmgames')) { Copy-Item (Join-Path $bk 'save3dmgames\*') $saves -Recurse -Force }
  Remove-Item $lock -ErrorAction SilentlyContinue
  if ($awake) { $awake | Stop-Process -Force -ErrorAction SilentlyContinue }
  "restored the game folder; lock released"
}
$zip = Get-ChildItem -LiteralPath $run -Filter 'AC4Coop-Logs-*.zip' | Select-Object -First 1
if ($zip) {
  $j = @(& py -3.14 (Join-Path $tools 'two_machine_judge.py') $zip.FullName $zip.FullName --min-minutes 10)
  $j
  $verdict = if ("$($j | Select-Object -Last 1)" -like 'S-2pc PASS (LAN)*') { 'S-2pc-local PASS' } else { 'S-2pc-local FAIL' }
} else { 'no zip from collect.ps1' }
"run folder $run"
$verdict
