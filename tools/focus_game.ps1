# Brings the game window to the front. The game stops drawing while another
# window is in front (TARGET_PROFILE), so test tools call this first.
. "$PSScriptRoot\common.ps1"
Add-Type -Namespace W -Name U -MemberDefinition @'
[DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
[DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int c);
[DllImport("user32.dll")] public static extern bool IsIconic(IntPtr h);
[DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
[DllImport("user32.dll")] public static extern void keybd_event(byte k, byte s, uint f, UIntPtr e);
'@
$p = Get-Process LEGOHobbit -ErrorAction SilentlyContinue | Select-Object -First 1
if (-not $p -or $p.MainWindowHandle -eq 0) { throw 'game window not found' }
$h = $p.MainWindowHandle
if ([W.U]::IsIconic($h)) { [W.U]::ShowWindow($h, 9) | Out-Null }   # 9 = restore
# Windows only lets the program that has the last input move focus; a tap of
# Alt counts as input from us.
[W.U]::keybd_event(0x12, 0, 0, [UIntPtr]::Zero); [W.U]::keybd_event(0x12, 0, 2, [UIntPtr]::Zero)
[W.U]::SetForegroundWindow($h) | Out-Null
Start-Sleep -Milliseconds 500
if ([W.U]::GetForegroundWindow() -ne $h) { throw 'could not bring the game to the front' }
'game in front'
