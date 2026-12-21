# Install the mod into the game folder: our d3d9.dll next to the game, plus the
# 64-bit headset program (lhobvr-host.exe, Stage 2) when it is built.
# Never overwrites a d3d9.dll that isn't ours (another mod) - it stops instead.
param([string]$Dll = "$PSScriptRoot\..\build\bin\Release\d3d9.dll",
      [string]$Host64 = "$PSScriptRoot\..\build-host\bin\Release\lhobvr-host.exe")
. "$PSScriptRoot\common.ps1"
Assert-Free
$target = Join-Path $GameDir 'd3d9.dll'
if (-not (Test-Path (Join-Path $GameDir 'LEGOHobbit.exe'))) { throw "Game not found in $GameDir" }
if (-not (Test-Path $Dll)) { throw "Mod not built: $Dll missing" }
if ((Test-Path $target) -and -not (Test-OurDll $target)) { throw "A different d3d9.dll (another mod?) is already in the game folder. Not touching it." }
Copy-Item $Dll $target -Force
Write-Output "Installed: $target"
if (Test-Path $Host64) {
    # a headset program from the last game may still be closing (it exits ~2 s after the game)
    $old = Get-Process lhobvr-host -ErrorAction SilentlyContinue
    if ($old) { $old | ForEach-Object { $_.WaitForExit(10000) | Out-Null } }
    if (Get-Process lhobvr-host -ErrorAction SilentlyContinue) { throw 'The headset program (lhobvr-host) is still running - close the game first.' }
    $hostTarget = Join-Path $GameDir 'lhobvr-host.exe'
    Copy-Item $Host64 $hostTarget -Force
    Write-Output "Installed: $hostTarget (headset program)"
} else {
    Write-Output "Headset program not built ($Host64) - the game will run flat only."
}
