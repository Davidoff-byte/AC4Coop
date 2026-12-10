# Hides a process's main window from the user for some seconds, so Windows 11 stops honouring that process's
# timeBeginPeriod (and its windowless children's, e.g. the EOS bridge): Sleep(1) and 1 ms waits then take ~15.6 ms
# (docs/v2/evidence/timer-2026-12-10.md). The rig trigger of S-timer.
#   tools\cover_window.ps1 -ProcessId <pid> -Seconds 60 [-Mode minimize|regular|popup] [-DelaySec 0] [-Log <file>]
#     minimize  the window is minimized (SW_MINIMIZE, the trigger that works), then restored without activation
#     regular   an ordinary captioned always-on-top window of this script is put over it
#     popup     a borderless always-on-top window of this script is put over it (2026-12-10 probe o5: Windows did NOT
#               count this as occlusion: kept as the negative example)
# Prints / logs "cover up ..." and "cover down ..." with wall times. Nothing takes the focus.
param([Parameter(Mandatory)][int]$ProcessId, [int]$Seconds = 60, [ValidateSet('minimize', 'regular', 'popup')][string]$Mode = 'minimize',
      [int]$DelaySec = 0, [string]$Log = '')
Add-Type -AssemblyName System.Windows.Forms
Add-Type @'
using System; using System.Runtime.InteropServices;
public struct CwRect { public int L, T, R, B; }
public static class CwWin {
  [DllImport("user32.dll")] public static extern IntPtr SetThreadDpiAwarenessContext(IntPtr ctx);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out CwRect r);
  [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr a, int x, int y, int cx, int cy, uint f);
  [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int cmd);
  [DllImport("user32.dll")] public static extern int GetWindowLong(IntPtr h, int i);
  [DllImport("user32.dll")] public static extern IntPtr GetWindow(IntPtr h, uint cmd);
  [DllImport("user32.dll")] public static extern IntPtr GetTopWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool IsIconic(IntPtr h);
}
'@
function Note([string]$t) { $line = "{0} {1:HH:mm:ss.fff}" -f $t, (Get-Date); $line; if ($Log) { Add-Content -Path $Log -Value $line -Encoding ascii } }
[void][CwWin]::SetThreadDpiAwarenessContext([IntPtr](-4))   # physical pixels, as arrange_windows.ps1
if ($DelaySec -gt 0) { Start-Sleep -Seconds $DelaySec }
$p = Get-Process -Id $ProcessId -ErrorAction SilentlyContinue
if (-not $p -or $p.MainWindowHandle -eq [IntPtr]::Zero) { Note "cover failed: pid $ProcessId has no window"; exit 1 }
$target = $p.MainWindowHandle
$r = New-Object CwRect
[void][CwWin]::GetWindowRect($target, [ref]$r)
if ($Mode -eq 'minimize') {
  [void][CwWin]::ShowWindow($target, 6)   # SW_MINIMIZE (2026-12-10: 7, SW_SHOWMINNOACTIVE, did NOT trigger the throttle)
  Start-Sleep -Milliseconds 200
  Note "cover up pid $ProcessId mode minimize iconic=$([CwWin]::IsIconic($target))"
  Start-Sleep -Seconds $Seconds
  [void][CwWin]::ShowWindow($target, 4)   # SW_SHOWNOACTIVATE: back to its place and size, no focus
  Start-Sleep -Milliseconds 200
  Note "cover down pid $ProcessId iconic=$([CwWin]::IsIconic($target))"
  exit 0
}
# A topmost target (arrange_windows.ps1 makes the game windows topmost) goes back among the normal windows for the time of
# the cover, so the cover is certainly above it.
$wasTop = ([CwWin]::GetWindowLong($target, -20) -band 0x8) -ne 0   # GWL_EXSTYLE, WS_EX_TOPMOST
if ($wasTop) { [void][CwWin]::SetWindowPos($target, [IntPtr](-2), 0, 0, 0, 0, 0x0013) }   # HWND_NOTOPMOST, NOSIZE | NOMOVE | NOACTIVATE
$f = New-Object System.Windows.Forms.Form
$f.StartPosition = 'Manual'; $f.BackColor = 'Black'; $f.TopMost = $true
$f.Text = "cover of pid $ProcessId"
if ($Mode -eq 'popup') { $f.FormBorderStyle = 'None'; $f.ShowInTaskbar = $false }
$h = $f.Handle
[void][CwWin]::ShowWindow($h, 4)   # SW_SHOWNOACTIVATE
# HWND_TOPMOST (-1), SWP_NOACTIVATE (0x10) | SWP_SHOWWINDOW (0x40)
[void][CwWin]::SetWindowPos($h, [IntPtr](-1), $r.L - 40, $r.T - 40, ($r.R - $r.L) + 80, ($r.B - $r.T) + 80, 0x0050)
$above = $false; $w = [CwWin]::GetTopWindow([IntPtr]::Zero)   # is the cover above the target in the z order?
for ($i = 0; $i -lt 4000 -and $w -ne [IntPtr]::Zero; $i++) { if ($w -eq $h) { $above = $true; break }; if ($w -eq $target) { break }; $w = [CwWin]::GetWindow($w, 2) }   # GW_HWNDNEXT
Note "cover up pid $ProcessId mode $Mode rect $($r.L),$($r.T) $($r.R - $r.L)x$($r.B - $r.T) above=$above targetWasTopmost=$wasTop"
$end = (Get-Date).AddSeconds($Seconds)
while ((Get-Date) -lt $end) { [System.Windows.Forms.Application]::DoEvents(); Start-Sleep -Milliseconds 100 }
$f.Close(); $f.Dispose()
if ($wasTop) { [void][CwWin]::SetWindowPos($target, [IntPtr](-1), 0, 0, 0, 0, 0x0013) }   # topmost again
Note "cover down pid $ProcessId"
