# Removes the mod's own files and puts the game's settings back as they were.
# -GameDir: use this folder instead of asking Steam. -Yes: do not ask.
# -ConfigFile: the game's pcconfig.txt (for tests).
param([string]$GameDir = '', [switch]$Yes, [string]$ConfigFile = '')
$ErrorActionPreference = 'Stop'
trap { Write-Host ''; Write-Host "STOPPED: $($_.Exception.Message)" -ForegroundColor Red; exit 1 }  # plain words, no stack trace
. "$PSScriptRoot\common.ps1"

Write-Host 'LEGO The Hobbit VR - uninstall'
Write-Host ''
$GameDir = Resolve-GameFolder $GameDir
Write-Host "Game folder: $GameDir"
Assert-GameClosed
Wait-HostClosed
if (-not $Yes) {
    Write-Host 'This removes the mod, its VR settings, its logs and any snapshots you took (the lhobvr-logs folder).'
    Write-Host 'Your saved games are not touched.'
    $answer = "$(Read-Host 'Remove the mod? (y/n)')"  # quoted: no answer must count as no
    if (-not ($answer -match '^\s*y')) { Write-Host 'Nothing was changed.'; exit 0 }
}

# 1. The game's own settings the mod changed (picture size, depth of field,
#    motion and speed blur, drawing thread): back to the player's values.
$saved = "$GameDir\lhobvr-game-settings.txt"
if (Test-Path -LiteralPath $saved) {
    if (-not $ConfigFile) {
        $p = "$env:APPDATA\Warner Bros. Interactive Entertainment\LEGO The Hobbit\pcconfig.txt"
        if (Test-Path -LiteralPath $p) { $ConfigFile = $p }
    }
    if ($ConfigFile) {
        $latin = [Text.Encoding]::GetEncoding(28591)  # byte for byte
        $text = [IO.File]::ReadAllText($ConfigFile, $latin)
        foreach ($line in [IO.File]::ReadAllLines($saved)) {
            $key, $value = $line.Trim() -split '\s+', 2
            if ($key -notmatch '^\w+$' -or $value -notmatch '^[\w.\-]+$') { continue }
            $text = [regex]::Replace($text, "(?m)^($key[ \t]+)[^ \t\r\n]+", ('${1}' + $value))
        }
        [IO.File]::WriteAllText($ConfigFile, $text, $latin)
        Remove-Item -LiteralPath "$ConfigFile.lhobvr-backup" -Force -ErrorAction SilentlyContinue  # the mod's safety copy
        Write-Host 'Put back the game''s own settings'
    } else { Write-Host 'NOTE: the game''s settings file was not found - check the picture size in the game''s options.' -ForegroundColor Yellow }
}

# 2. The mod's files. d3d9.dll only if it is this mod's.
$dll = "$GameDir\d3d9.dll"
if (Test-Path -LiteralPath $dll) {
    if (Test-OurDll $dll) { Remove-Item -LiteralPath $dll -Force; Write-Host 'Removed d3d9.dll' }
    else { Write-Host 'Left d3d9.dll alone: it belongs to another mod.' -ForegroundColor Yellow }
}
Get-ChildItem -LiteralPath $GameDir -File | Where-Object { $_.Name -like 'lhobvr*' } | ForEach-Object {
    Remove-Item -LiteralPath $_.FullName -Force; Write-Host "Removed $($_.Name)"
}
foreach ($d in 'lhobvr-logs', 'lhobvr-texdump', 'lhobvr-shaderdump', 'lhobvr_shaders') {
    if (Test-Path -LiteralPath "$GameDir\$d") { Remove-Item -LiteralPath "$GameDir\$d" -Recurse -Force; Write-Host "Removed $d" }
}
Write-Host ''
Write-Host 'The mod is gone. The game starts as a normal flat game again.' -ForegroundColor Green
exit 0
