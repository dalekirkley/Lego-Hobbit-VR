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

# Fingerprint of the player's real cloud saves, to prove a test run left them
# alone. Finding no save is an error, never a pass (BUG-002).
function Get-SaveSums {
    $files = @(Get-ChildItem 'C:\Program Files (x86)\Steam\userdata' -Directory |
        ForEach-Object { Join-Path $_.FullName '285160\remote' } | Where-Object { Test-Path $_ } |
        ForEach-Object { Get-ChildItem $_ -Recurse -File } | Sort-Object FullName)
    if (-not $files) { throw 'Save check found no real saves: cannot prove they are safe.' }
    ($files | ForEach-Object { "$($_.FullName) $((Get-FileHash $_.FullName).Hash) $($_.LastWriteTimeUtc.Ticks)" }) -join "`n"
}

function Test-OurDll([string]$path) {
    [Text.Encoding]::ASCII.GetString([IO.File]::ReadAllBytes($path)).Contains('LhobVr_GetStatus')
}
