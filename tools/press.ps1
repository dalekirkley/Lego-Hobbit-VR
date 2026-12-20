# Play gamepad buttons in the test game, e.g. tools\press.ps1 'a wait:1000 down a'
param([Parameter(Mandatory)][string]$Script)
. "$PSScriptRoot\common.ps1"
Set-Content (Join-Path $GameDir 'lhobvr_press') -Encoding ascii -Value $Script
