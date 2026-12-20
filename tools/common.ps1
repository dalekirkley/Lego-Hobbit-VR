# Shared by the developer scripts.
$ErrorActionPreference = 'Stop'
$Repo = Split-Path $PSScriptRoot
$GameDir = 'E:\SteamLibrary\steamapps\common\LEGO - The Hobbit'
$TestProfile = Join-Path $GameDir 'lhobvr-test-profile\Warner Bros. Interactive Entertainment\LEGO The Hobbit'

# Another LEGO game or a VR session may be the user playing: never get in the way.
function Assert-Free {
    $busy = Get-Process | Where-Object { $_.ProcessName -match '^LEGO|^lhpvr|^lhobvr|vrserver|vrmonitor|vrcompositor' }
    if ($busy) { throw "Not starting: $(($busy.ProcessName | Sort-Object -Unique) -join ', ') is running." }
}

# Fingerprint of the player's real cloud saves, to prove a test run left them alone.
function Get-SaveSums {
    (Get-ChildItem 'C:\Program Files (x86)\Steam\userdata\*\285160\remote' -Recurse -File -ErrorAction SilentlyContinue |
        Sort-Object FullName | ForEach-Object { "$($_.FullName) $((Get-FileHash $_.FullName).Hash) $($_.LastWriteTimeUtc.Ticks)" }) -join "`n"
}

function Test-OurDll([string]$path) {
    [Text.Encoding]::ASCII.GetString([IO.File]::ReadAllBytes($path)).Contains('LhobVr_GetStatus')
}
