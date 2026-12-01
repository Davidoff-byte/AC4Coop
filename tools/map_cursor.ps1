# map_cursor.ps1 - read the world map cursor's "(x,y)" label from a running copy (dot-source it; Windows PowerShell 5.1).
#   . .\tools\map_cursor.ps1; Get-MapCursor <pid>   -> @(x, y), or $null when no label is on screen (map closed)
# The frame comes from pilot.py (Present hook), the label crop is binarized by `pilot.py frame --label`, and the text is
# read by the Windows OCR engine (Windows.Media.Ocr, en-US). Checked 2026-11-30 on the 115 saved %TEMP%\sea_route_*.png
# frames: 102 read as a pair (7-digit reads are the comma taken for a 1, handled below), 13 empty (map not open).
Add-Type -AssemblyName System.Runtime.WindowsRuntime
$null = [Windows.Media.Ocr.OcrEngine, Windows.Foundation, ContentType = WindowsRuntime]
$null = [Windows.Globalization.Language, Windows.Globalization, ContentType = WindowsRuntime]
$null = [Windows.Storage.StorageFile, Windows.Storage, ContentType = WindowsRuntime]
$null = [Windows.Graphics.Imaging.BitmapDecoder, Windows.Graphics, ContentType = WindowsRuntime]
$script:mcAsTask = ([System.WindowsRuntimeSystemExtensions].GetMethods() | Where-Object { $_.Name -eq 'AsTask' -and $_.GetParameters().Count -eq 1 -and $_.GetParameters()[0].ParameterType.Name -eq 'IAsyncOperation`1' })[0]
$script:mcOcr = [Windows.Media.Ocr.OcrEngine]::TryCreateFromLanguage([Windows.Globalization.Language]::new('en-US'))
$script:mcPilot = Join-Path $PSScriptRoot 'pilot.py'
function Wait-WinRt($op, [type]$t) { $task = $script:mcAsTask.MakeGenericMethod($t).Invoke($null, @($op)); $task.Wait(-1) | Out-Null; $task.Result }
function Read-LabelText([string]$png) {
  $f = Wait-WinRt ([Windows.Storage.StorageFile]::GetFileFromPathAsync($png)) ([Windows.Storage.StorageFile])
  $s = Wait-WinRt ($f.OpenAsync([Windows.Storage.FileAccessMode]::Read)) ([Windows.Storage.Streams.IRandomAccessStream])
  try {
    $d = Wait-WinRt ([Windows.Graphics.Imaging.BitmapDecoder]::CreateAsync($s)) ([Windows.Graphics.Imaging.BitmapDecoder])
    $b = Wait-WinRt ($d.GetSoftwareBitmapAsync()) ([Windows.Graphics.Imaging.SoftwareBitmap])
    (Wait-WinRt ($script:mcOcr.RecognizeAsync($b)) ([Windows.Media.Ocr.OcrResult])).Text
  } finally { $s.Dispose() }
}
function ConvertFrom-MapLabel([string]$text) {
  if ($text -match '\((\d{3})\D(\d{3})\)') { return @([int]$Matches[1], [int]$Matches[2]) }
  $d = ($text -replace '\D', '')
  if ($d.Length -eq 6) { return @([int]$d.Substring(0, 3), [int]$d.Substring(3, 3)) }
  if ($d.Length -eq 7) { return @([int]$d.Substring(0, 3), [int]$d.Substring(4, 3)) }   # "(2351649)": the comma read as 1
  $null
}
function Get-MapCursor([int]$Id) {
  $out = Join-Path $env:TEMP "map_cursor_$Id.png"
  $lbl = Join-Path $env:TEMP "map_cursor_${Id}_lbl.png"
  Remove-Item $lbl -ErrorAction SilentlyContinue
  py -3.14 $script:mcPilot --pid $Id frame --out $out --label 2>&1 | Out-Null
  if (-not (Test-Path $lbl)) { return $null }
  ConvertFrom-MapLabel (Read-LabelText (Resolve-Path $lbl).Path)
}
function Test-MapOpen([int]$Id) {   # the map's "B exit" hint is on screen (pilot.py frame --label writes its crop)
  $out = Join-Path $env:TEMP "map_cursor_$Id.png"
  $ex = Join-Path $env:TEMP "map_cursor_${Id}_exit.png"
  Remove-Item $ex -ErrorAction SilentlyContinue
  py -3.14 $script:mcPilot --pid $Id frame --out $out --label 2>&1 | Out-Null
  if (-not (Test-Path $ex)) { return $false }
  (Read-LabelText (Resolve-Path $ex).Path) -match 'exit'
}
