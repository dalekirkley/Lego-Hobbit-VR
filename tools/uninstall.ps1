# Remove the mod from the game folder and check the game is back to stock.
# Deletes only our own files, then compares every game file with the
# fingerprints taken before the mod was ever installed.
. "$PSScriptRoot\common.ps1"
Assert-Free
$dll = Join-Path $GameDir 'd3d9.dll'
if (Test-Path $dll) {
    if (Test-OurDll $dll) { Remove-Item $dll -Force } else { Write-Output 'd3d9.dll is not ours: left alone.' }
}
# Put the player's own values back into their pcconfig.txt (the mod changed
# some for VR and kept the originals in lhobvr-game-settings.txt).
$orig = Join-Path $GameDir 'lhobvr-game-settings.txt'
$pc = "$env:APPDATA\Warner Bros. Interactive Entertainment\LEGO The Hobbit\pcconfig.txt"
if ((Test-Path $orig) -and (Test-Path $pc)) {
    $vals = @{}
    Get-Content $orig | ForEach-Object { $k, $v = ($_ -split '\s+', 2); if ($k) { $vals[$k] = $v } }
    $lines = Get-Content $pc | ForEach-Object {
        $k = ($_ -split '\s+')[0]
        if ($vals.ContainsKey($k)) { $k.PadRight(30) + $vals[$k] } else { $_ }
    }
    Set-Content $pc -Encoding ascii -Value $lines
    Write-Output "pcconfig.txt: your own values put back ($($vals.Keys -join ', '))"
}
Get-ChildItem $GameDir -Filter 'lhobvr*' | Remove-Item -Recurse -Force
$expected = @{}
Import-Csv "$Repo\backups\stock-buildid-475949\hashes.csv" | ForEach-Object { $expected[$_.Name] = $_.Hash }
$bad = 0
foreach ($name in $expected.Keys) {
    $p = Join-Path $GameDir $name
    if (-not (Test-Path $p)) { Write-Output "MISSING  $name"; $bad++ }
    elseif ((Get-FileHash $p).Hash -ne $expected[$name]) { Write-Output "CHANGED  $name"; $bad++ }
}
Get-ChildItem $GameDir | Where-Object { -not $expected.ContainsKey($_.Name) } | ForEach-Object { Write-Output "EXTRA    $($_.Name)"; $bad++ }
if ($bad) { Write-Output "NOT STOCK: $bad problem(s). Steam > LEGO The Hobbit > Properties > Installed Files > Verify integrity repairs it."; exit 1 }
Write-Output "Game folder is stock: all $($expected.Count) files match the original fingerprints."
