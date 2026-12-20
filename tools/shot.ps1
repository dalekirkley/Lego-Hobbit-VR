# Ask the running game for a picture of what it draws; saves a small PNG.
param([string]$Out = "$PSScriptRoot\..\build\runs\shot.png", [int]$Width = 960, [switch]$Marked)
. "$PSScriptRoot\common.ps1"
$bmp = Join-Path $GameDir 'lhobvr_shot.bmp'; $trigger = Join-Path $GameDir $(if ($Marked) { 'lhobvr_shot_marked' } else { 'lhobvr_shot' }); $log = Join-Path $GameDir 'lhobvr.log'
$before = @(Select-String $log -Pattern 'frame_grab:').Count
Set-Content $trigger 'x'
$t = Get-Date
while (@(Select-String $log -Pattern 'frame_grab:').Count -le $before) {
    if (((Get-Date) - $t).TotalSeconds -gt 10) { Remove-Item $trigger -ErrorAction SilentlyContinue; throw 'no picture: the game is not drawing' }
    Start-Sleep -Milliseconds 100
}
Add-Type -AssemblyName System.Drawing
$Out = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Out)  # .NET needs a full path
New-Item -ItemType Directory -Force (Split-Path $Out) | Out-Null
$i = [Drawing.Image]::FromFile($bmp); $s = New-Object Drawing.Bitmap $i, $Width, ([int]($Width * $i.Height / $i.Width))
$s.Save($Out); $i.Dispose(); $s.Dispose(); Remove-Item $bmp
"saved $Out"
