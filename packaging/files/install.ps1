# Copies the mod into the game folder. Changes nothing else on the PC.
# -GameDir: use this folder instead of asking Steam.
param([string]$GameDir = '')
$ErrorActionPreference = 'Stop'
trap { Write-Host ''; Write-Host "STOPPED: $($_.Exception.Message)" -ForegroundColor Red; exit 1 }  # plain words, no stack trace
. "$PSScriptRoot\common.ps1"

Write-Host 'LEGO The Hobbit VR - install'
Write-Host ''
foreach ($f in 'd3d9.dll', 'lhobvr-host.exe') {
    if (-not (Test-Path -LiteralPath "$PSScriptRoot\$f")) { throw "$f is missing from this download. Extract the whole zip file again. (Some antivirus programs remove it.)" }
}
$GameDir = Resolve-GameFolder $GameDir
Write-Host "Game folder: $GameDir"
Assert-GameClosed
Wait-HostClosed

if ((Get-FileHash -LiteralPath "$GameDir\$GameExe" -Algorithm SHA256).Hash -ne $GameSha) {
    throw 'This is not the version of the game the mod was made for (Steam, DirectX 9, build 475949). Nothing was changed.'
}
$dll = "$GameDir\d3d9.dll"
if ((Test-Path -LiteralPath $dll) -and -not (Test-OurDll $dll)) {
    throw 'Another mod''s d3d9.dll is already in the game folder. Remove that mod first. Nothing was changed.'
}

foreach ($f in 'lhobvr-host.exe', 'd3d9.dll') {
    Copy-Item -LiteralPath "$PSScriptRoot\$f" -Destination "$GameDir\$f" -Force
    if ((Get-FileHash -LiteralPath "$GameDir\$f").Hash -ne (Get-FileHash -LiteralPath "$PSScriptRoot\$f").Hash) { throw "Copying $f failed. Run Install.cmd again." }
    Write-Host "Copied $f"
}

# Things the mod needs that are not ours to change: only say so.
$notes = @()
if (-not (Test-Path "$env:windir\System32\vcruntime140_1.dll") -or -not (Test-Path "$env:windir\System32\msvcp140.dll")) {
    $notes += 'Microsoft''s Visual C++ runtime (x64) is missing. Get it from https://aka.ms/vs/17/release/vc_redist.x64.exe - without it the headset stays empty.'
}
$runtime = (Get-ItemProperty 'HKLM:\SOFTWARE\Khronos\OpenXR\1' -ErrorAction SilentlyContinue).ActiveRuntime
if ($runtime -notlike '*steamxr*') {
    $notes += 'SteamVR is not this PC''s active VR system (OpenXR runtime). In SteamVR: Settings > OpenXR > Set SteamVR as OpenXR runtime.'
}
Write-Host ''
foreach ($n in $notes) { Write-Host "NOTE: $n" -ForegroundColor Yellow }
Write-Host 'Installed. Start SteamVR, put the headset on, then start the game from Steam.' -ForegroundColor Green
Write-Host 'Your saved games are not touched. To remove the mod, run Uninstall.cmd.'
exit 0
