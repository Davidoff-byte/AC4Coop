# One-off (2026-12-06, docs/v2/evidence/regroup-key-2026-12-06.md): bring a game window (by pid) to the front and send a real
# key press (keybd_event) only if it is the foreground window. Prints "pressed <vk> pid <pid> fg ok" or "not pressed: ...".
param([Parameter(Mandatory)][int]$ProcessId, [int]$Vk = 0x75, [int]$HoldMs = 250)
Add-Type -Namespace PressKey -Name W -MemberDefinition @'
[DllImport("user32.dll")] public static extern bool SetForegroundWindow(System.IntPtr h);
[DllImport("user32.dll")] public static extern System.IntPtr GetForegroundWindow();
[DllImport("user32.dll")] public static extern bool ShowWindow(System.IntPtr h, int cmd);
[DllImport("user32.dll")] public static extern void keybd_event(byte vk, byte scan, uint flags, System.UIntPtr extra);
[DllImport("user32.dll")] public static extern uint MapVirtualKey(uint code, uint type);
'@
$h = (Get-Process -Id $ProcessId).MainWindowHandle
if ($h -eq [IntPtr]::Zero) { "not pressed: no window for pid $ProcessId"; return }
for ($i = 0; $i -lt 5 -and [PressKey.W]::GetForegroundWindow() -ne $h; ++$i) {
  [PressKey.W]::keybd_event(0x12, 0, 0, [UIntPtr]::Zero); [PressKey.W]::keybd_event(0x12, 0, 2, [UIntPtr]::Zero)   # Alt tap: lets this process set the foreground
  [void][PressKey.W]::ShowWindow($h, 5); [void][PressKey.W]::SetForegroundWindow($h); Start-Sleep -Milliseconds 400
}
if ([PressKey.W]::GetForegroundWindow() -ne $h) { "not pressed: pid $ProcessId's window is not in front"; return }
Start-Sleep -Milliseconds 300
$sc = [byte][PressKey.W]::MapVirtualKey([uint32]$Vk, 0)
[PressKey.W]::keybd_event([byte]$Vk, $sc, 0, [UIntPtr]::Zero); Start-Sleep -Milliseconds $HoldMs; [PressKey.W]::keybd_event([byte]$Vk, $sc, 2, [UIntPtr]::Zero)
"pressed $Vk pid $ProcessId fg ok at $(Get-Date -Format HH:mm:ss.fff)"
