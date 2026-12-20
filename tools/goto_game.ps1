# From anywhere in the start-up screens of a dev_run -SaveCopy game to gameplay:
# press A (logos, title, Load Game, slot 1, Yes, OK) until the log shows the world
# loading, then wait until it is steady. Check the result with shot.ps1.
param([int]$TimeoutSec = 180)
. "$PSScriptRoot\common.ps1"
$log = Join-Path $GameDir 'lhobvr.log'
function Get-Speed { @(Select-String -Path $log -Pattern 'speed: .* max ([\d.]+) .*free address space (\d+) MB') }
$t = Get-Date
function Assert-Time { if (((Get-Date) - $t).TotalSeconds -gt $TimeoutSec) { throw 'not in gameplay: look with tools\shot.ps1' } }
# the world takes the free memory below 2730 MB; menus and logos stay above 2750
function Test-World { $s = Get-Speed; $s.Count -and [int]$s[-1].Matches[0].Groups[2].Value -lt 2730 }
while (-not (Test-World)) { Assert-Time; & "$PSScriptRoot\press.ps1" 'a wait:2500' }
$seen = (Get-Speed).Count; $steady = 0
while ($steady -lt 4) {  # four steady log lines (20 s) in a row: past the loading map
    Assert-Time
    $s = Get-Speed
    if ($s.Count -gt $seen) {
        $seen = $s.Count
        if ([double]$s[-1].Matches[0].Groups[1].Value -lt 15) { $steady++ } else { $steady = 0 }
    }
    Start-Sleep -Milliseconds 250
}
"in the world after $([int]((Get-Date) - $t).TotalSeconds) s"