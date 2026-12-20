# The same short walk every time, from where slot 1 loads; prints the speed lines.
. "$PSScriptRoot\common.ps1"
$log = Join-Path $GameDir 'lhobvr.log'
function Get-Speed { @(Select-String -Path $log -Pattern 'speed: ') }
$n = (Get-Speed).Count
'--standing'; (Get-Speed)[-2..-1] | ForEach-Object { $_.Line }
& "$PSScriptRoot\press.ps1" 'ldown:9000 lleft:4000 a ldown:9000 lright:4000 x x lup:5000 a ldown:9000'
$end = (Get-Speed).Count
'--walking'; Get-Speed | Select-Object -Skip ($n + 1) -First ($end - $n - 1) | ForEach-Object { $_.Line }
'--warnings'; Select-String -Path $log -Pattern 'WARN|ERROR|crash:' | ForEach-Object { $_.Line }