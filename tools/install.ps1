# Install the mod into the game folder: one file, our d3d9.dll, next to the game.
# Never overwrites a d3d9.dll that isn't ours (another mod) - it stops instead.
param([string]$Dll = "$PSScriptRoot\..\build\bin\Release\d3d9.dll")
. "$PSScriptRoot\common.ps1"
Assert-Free
$target = Join-Path $GameDir 'd3d9.dll'
if (-not (Test-Path (Join-Path $GameDir 'LEGOHobbit.exe'))) { throw "Game not found in $GameDir" }
if (-not (Test-Path $Dll)) { throw "Mod not built: $Dll missing" }
if ((Test-Path $target) -and -not (Test-OurDll $target)) { throw "A different d3d9.dll (another mod?) is already in the game folder. Not touching it." }
Copy-Item $Dll $target -Force
Write-Output "Installed: $target"
