# Close the test game (only one started with the test profile), put the player's
# mod settings back and keep the log in build\runs\.
param([string]$Label = 'run')
. "$PSScriptRoot\common.ps1"
$ini = Join-Path $GameDir 'lhobvr.ini'; $log = Join-Path $GameDir 'lhobvr.log'
if (-not (Select-String $ini -Pattern '^dev\.test_profile = true' -Quiet)) { throw 'This is not a test run: leaving it alone.' }
Get-Process LEGOHobbit -ErrorAction SilentlyContinue | ForEach-Object {
    [void]$_.CloseMainWindow()
    if ($_.WaitForExit(15000)) { 'closed normally' } else { $_.Kill(); [void]$_.WaitForExit(10000); 'did not close by itself, ended' }
}
Remove-Item (Join-Path $GameDir 'lhobvr_safe_mode.txt') -ErrorAction SilentlyContinue
Remove-Item $ini; if (Test-Path "$ini.player") { Move-Item "$ini.player" $ini }
Copy-Item $log "$Repo\build\runs\$Label.log" -Force
$now = Get-SaveSums
if (((Get-Content "$Repo\build\runs\saves-before.txt" -Raw).Trim() -replace "`r", '') -ne $now) { throw "THE PLAYER'S REAL SAVES CHANGED during this run: compare with backups\saves" }
"real saves unchanged ($(@($now -split "`n").Count) files compared)"
