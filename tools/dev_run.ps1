# Developer launch: install the current build and start the game in a window with
# the test profile (own settings and saves, never the player's). Returns once the
# game draws its first frame. Finish with tools\end_dev.ps1.
#   tools\dev_run.ps1 -Width 3840 -Height 2160 -RenderThread 0 -Extra 'diagnostics.gpu_time = true'
param([int]$Width = 1280, [int]$Height = 720, [int]$RenderThread = 1, [string[]]$Extra = @(), [hashtable]$GameSettings = @{}, [switch]$SaveCopy, [string]$SaveFrom = '', [switch]$SafeMode, [switch]$Fullscreen)
. "$PSScriptRoot\common.ps1"
Assert-Free
& "$PSScriptRoot\install.ps1"
$ini = Join-Path $GameDir 'lhobvr.ini'; $log = Join-Path $GameDir 'lhobvr.log'
if ((Test-Path $ini) -and -not (Select-String $ini -Pattern '^dev\.test_profile = true' -Quiet)) { Move-Item $ini "$ini.player" -Force }
$safe = Join-Path $GameDir 'lhobvr_safe_mode.txt'
if ($SafeMode) { Set-Content $safe 'step aside' } else { Remove-Item $safe -ErrorAction SilentlyContinue }
Set-Content $ini -Encoding ascii -Value (@('dev.test_profile = true', 'dev.input_inject = true') + $Extra)
# start from the game's own first-run settings, with the wanted changes
$want = @{ ScreenWidth = $Width; ScreenHeight = $Height; WindowWidth = $Width; WindowHeight = $Height; AllowRenderThread = $RenderThread } + $GameSettings
New-Item -ItemType Directory -Force $TestProfile | Out-Null
$cfg = Get-Content "$Repo\backups\saves\2026-12-20_stock\pcconfig.txt" | ForEach-Object {
    $k = ($_ -split '\s+')[0]
    if ($want.ContainsKey($k)) { $k.PadRight(30) + $want[$k] } else { $_ }
}
Set-Content (Join-Path $TestProfile 'pcconfig.txt') -Encoding ascii -Value $cfg
$cloud = Join-Path $GameDir 'lhobvr-test-profile\cloud'
if ($SaveCopy) {  # play from a copy of the backed-up saves
    Remove-Item $cloud -Recurse -Force -ErrorAction SilentlyContinue
    New-Item -ItemType Directory -Force $cloud | Out-Null
    # -SaveFrom: a folder of tools\backup_saves.ps1 under backups\saves (default: the 2026-12-20 one)
    $from = "$Repo\backups\saves\2026-12-20_steam-cloud\remote"
    if ($SaveFrom) { $from = (Get-ChildItem "$Repo\backups\saves\$SaveFrom\steam-cloud\*\remote" -Directory | Select-Object -First 1).FullName }
    if (-not $from) { throw "no saves in $SaveFrom" }
    Copy-Item "$from\*" $cloud -Recurse
}
New-Item -ItemType Directory -Force "$Repo\build\runs" | Out-Null
Set-Content "$Repo\build\runs\saves-before.txt" -Value (Get-SaveSums)
$t = Get-Date
& 'C:\Program Files (x86)\Steam\steam.exe' -applaunch 285160 $(if (-not $Fullscreen) { '-Windowed' })
while (-not ((Test-Path $log) -and (Get-Item $log).LastWriteTime -gt $t -and (Select-String $log -Pattern $(if ($SafeMode) { 'mode: PASSTHROUGH' } else { 'first frame presented' }) -Quiet))) {
    if (((Get-Date) - $t).TotalSeconds -gt 90) { throw 'No first frame within 90 s (see lhobvr.log)' }
    Start-Sleep -Milliseconds 250
}
if (-not (Select-String $log -Pattern 'test_profile: on \(settings folder and Steam cloud' -Quiet)) { throw 'test profile is not on: close the game now' }
"first frame after $([int]((Get-Date) - $t).TotalSeconds) s"
