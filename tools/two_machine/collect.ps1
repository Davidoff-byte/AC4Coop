# AC4Coop two-machine kit: zip this session's game logs, crash files and dumps (last -Hours) to the Desktop.
# Read only, apart from writing the zip. The logs hold this PC's IP address: send the zip only to the owner.
param([int]$Hours = 12, [string]$OutDir = '', [switch]$NoShow, [string]$Game = '')   # -OutDir / -NoShow: for the local dry run
$ErrorActionPreference = 'Stop'                                                                      # -Game: the launcher's Save logs button
$kit = $PSScriptRoot
$game = if ($Game) { $Game } else { Split-Path $kit -Parent }
$since = (Get-Date).AddHours(-$Hours)
$mode = 'unknown'
$ini = Join-Path $game 'AC4Coop.ini'
if (Test-Path -LiteralPath $ini) { $m = Select-String -LiteralPath $ini -Pattern '^\s*Mode\s*=\s*(\w+)' | Select-Object -First 1; if ($m) { $mode = $m.Matches[0].Groups[1].Value } }
$role = switch ($mode) { 'host' { 'host' } 'join' { 'guest' } default { $mode } }
$files = @()
$files += Get-ChildItem -LiteralPath $game -File -ErrorAction SilentlyContinue | Where-Object {
  $_.LastWriteTime -ge $since -and ($_.Name -match '^phase1_log_\d+\.txt$|^AC4Coop_crashctx_\d+_\d+\.txt$|\.dmp$')
}
# EOS transport (docs/v2/design/eos-core.md): each game process's bridge log and last status line
$eosDir = Join-Path $game 'eos'
if (Test-Path -LiteralPath $eosDir) { $files += Get-ChildItem -LiteralPath $eosDir -File -ErrorAction SilentlyContinue | Where-Object { $_.LastWriteTime -ge $since -and $_.Name -match '^(bridge|status)_\d+\.(log|txt)$' } }
$wer = Join-Path $env:LOCALAPPDATA 'CrashDumps'
if (Test-Path -LiteralPath $wer) { $files += Get-ChildItem -LiteralPath $wer -Filter 'AC4BFSP*.dmp' -File -ErrorAction SilentlyContinue | Where-Object LastWriteTime -ge $since }
$big = @($files | Where-Object { $_.Name -like '*.dmp' -and $_.Length -gt 300MB })
$files = @($files | Where-Object { $big -notcontains $_ })
foreach ($f in @($ini, (Join-Path $kit 'preflight.txt'), (Join-Path $kit 'kit.txt'))) { if (Test-Path -LiteralPath $f) { $files += Get-Item -LiteralPath $f } }
if (-not ($files | Where-Object Name -like 'phase1_log_*')) { Write-Host "No game log from the last $Hours hours in $game." -ForegroundColor Red; return }
$stage = Join-Path $env:TEMP ("AC4Coop-2pc-collect-" + [guid]::NewGuid().ToString('N').Substring(0, 8))
New-Item -ItemType Directory -Path $stage | Out-Null
foreach ($f in $files) { Copy-Item -LiteralPath $f.FullName -Destination (Join-Path $stage $f.Name) -Force }
$desk = if ($OutDir) { $OutDir } else { [Environment]::GetFolderPath('Desktop') }
$zip = Join-Path $desk ("AC4Coop-Logs-{0}-{1}.zip" -f $(if ($role -eq 'host') { 'Host' } elseif ($role -eq 'guest') { 'Guest' } else { $role }), (Get-Date -Format 'yyyyMMdd-HHmm'))
Compress-Archive -Path (Join-Path $stage '*') -DestinationPath $zip -Force
Remove-Item -LiteralPath $stage -Recurse -Force
Write-Host "`n$($files.Count) file(s) zipped:" -ForegroundColor Cyan
$files | ForEach-Object { "  {0}  {1:N0} KB  {2}" -f $_.Name, ($_.Length / 1KB), $_.LastWriteTime }
if ($big) { Write-Host "left out (over 300 MB): $($big.Name -join ', ') - tell the owner" -ForegroundColor Yellow }
Write-Host "`n$zip" -ForegroundColor Green
Write-Host 'Send this file to the owner. It contains your IP address: send it only to them.'
if (-not $NoShow) { Start-Process explorer.exe -ArgumentList "/select,`"$zip`"" }
