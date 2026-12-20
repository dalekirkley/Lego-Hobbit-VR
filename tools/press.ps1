# Play gamepad buttons in the test game and return when the last one is done,
# e.g. tools\press.ps1 'a wait:1000 down a'
param([Parameter(Mandatory)][string]$Script, [int]$TimeoutSec = 120)
. "$PSScriptRoot\common.ps1"
$log = Join-Path $GameDir 'lhobvr.log'
function Count-Done { @(Select-String -Path $log -Pattern 'xinput_hook: (script done|press script rejected)').Count }
$before = Count-Done
Set-Content (Join-Path $GameDir 'lhobvr_press') -Encoding ascii -Value $Script
$t = Get-Date
while ((Count-Done) -le $before) {
    if (((Get-Date) - $t).TotalSeconds -gt $TimeoutSec) { throw 'button script did not finish (game not reading the pad?)' }
    Start-Sleep -Milliseconds 100
}
(Select-String -Path $log -Pattern 'press script rejected' | Select-Object -Last 1).Line