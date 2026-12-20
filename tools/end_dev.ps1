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
Remove-Item $ini; if (Test-Path "$ini.player") { Move-Item "$ini.player" $ini }
New-Item -ItemType Directory -Force "$Repo\build\runs" | Out-Null
Copy-Item $log "$Repo\build\runs\$Label.log" -Force
