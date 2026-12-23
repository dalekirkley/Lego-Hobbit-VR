# Shared by install.ps1 and uninstall.ps1. ASCII only (Windows PowerShell 5.1).
$GameSha = '072E25E2C0BE8619D92ACD4AE14319164D2EE1CDB1425A295EC2E0F6E2F5C998'  # Steam app 285160, build 475949
$GameExe = 'LEGOHobbit.exe'

# The game's folder, from Steam's own list of libraries.
function Find-GameFolder {
    $roots = @()
    foreach ($k in 'HKCU:\Software\Valve\Steam', 'HKLM:\SOFTWARE\WOW6432Node\Valve\Steam') {
        $p = Get-ItemProperty $k -ErrorAction SilentlyContinue
        foreach ($v in $p.SteamPath, $p.InstallPath) { if ($v) { $roots += $v } }
    }
    $libs = @($roots)
    foreach ($r in $roots) {
        $vdf = Join-Path $r 'steamapps\libraryfolders.vdf'
        if (Test-Path -LiteralPath $vdf) {
            foreach ($m in [regex]::Matches([IO.File]::ReadAllText($vdf), '"path"\s+"([^"]+)"')) { $libs += $m.Groups[1].Value.Replace('\\', '\') }
        }
    }
    foreach ($l in $libs) {
        $acf = "$l\steamapps\appmanifest_285160.acf"
        if (-not (Test-Path -LiteralPath $acf)) { continue }
        $m = [regex]::Match([IO.File]::ReadAllText($acf), '"installdir"\s+"([^"]+)"')
        if (-not $m.Success) { continue }
        $dir = "$l\steamapps\common\$($m.Groups[1].Value)"
        if (Test-Path -LiteralPath "$dir\$GameExe") { return [IO.Path]::GetFullPath($dir) }
    }
    return $null
}

function Resolve-GameFolder([string]$given) {
    $dir = if ($given) { $given } else { Find-GameFolder }
    if (-not $dir) {
        Write-Host 'Steam does not list LEGO The Hobbit on this PC.'
        Write-Host 'In Steam: right-click the game > Manage > Browse local files. Copy that folder''s address and paste it here.'
        $dir = "$(Read-Host 'Game folder')".Trim().Trim('"')
    }
    if (-not $dir -or -not (Test-Path -LiteralPath "$dir\$GameExe")) { throw "$GameExe is not in '$dir'. Nothing was changed." }
    return $dir.TrimEnd('\')
}

function Assert-GameClosed {
    if (Get-Process LEGOHobbit -ErrorAction SilentlyContinue) { throw 'The game is running. Close it and try again. Nothing was changed.' }
}

# The headset program closes by itself about 2 seconds after the game.
function Wait-HostClosed {
    $p = Get-Process lhobvr-host -ErrorAction SilentlyContinue
    if ($p) { $p | Wait-Process -Timeout 10 -ErrorAction SilentlyContinue }
    if (Get-Process lhobvr-host -ErrorAction SilentlyContinue) { throw 'The mod''s headset program (lhobvr-host.exe) is still running. Restart the PC and try again. Nothing was changed.' }
}

# True if this d3d9.dll is this mod's (and not another mod's).
function Test-OurDll([string]$path) {
    return [Text.Encoding]::ASCII.GetString([IO.File]::ReadAllBytes($path)).Contains('LhobVr_GetStatus')
}
