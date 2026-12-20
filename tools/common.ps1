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

function Test-OurDll([string]$path) {
    [Text.Encoding]::ASCII.GetString([IO.File]::ReadAllBytes($path)).Contains('LhobVr_GetStatus')
}
