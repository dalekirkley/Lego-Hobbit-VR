# Stage 0 no-headset test suite.
# Runs the stand-in game (d3d9_harness.exe) against our d3d9.dll in several
# situations and checks the outcome + log. Exit code 0 = all green.
# Usage: powershell -File tests\run_stage0.ps1 [-BinDir build\bin\Release] [-Part 1 -Parts 3]
# With -Parts N, runs every Nth scenario in its own copy of the folder, so the
# parts can run at the same time. All parts 1..N together are the whole suite.
param([string]$BinDir = "$PSScriptRoot\..\build\bin\Release", [int]$Part = 1, [int]$Parts = 1)
$ErrorActionPreference = 'Stop'
$BinDir = (Resolve-Path $BinDir).Path
if ($Part -lt 1 -or $Part -gt $Parts) { throw "-Part must be 1..$Parts" }
if ($Parts -gt 1) {
    $own = Join-Path (Split-Path $BinDir) "stage0-part$Part"
    New-Item -ItemType Directory -Force $own | Out-Null
    Copy-Item (Join-Path $BinDir 'd3d9.dll'), (Join-Path $BinDir 'd3d9_harness.exe') $own -Force
    $BinDir = $own
}
$harness = Join-Path $BinDir 'd3d9_harness.exe'
$ini = Join-Path $BinDir 'lhobvr.ini'
$log = Join-Path $BinDir 'lhobvr.log'
$safe = Join-Path $BinDir 'lhobvr_safe_mode'
$script:fails = 0; $script:seen = 0; $script:ran = 0

function Invoke-Scenario {
    param([string]$Name, [AllowNull()][object]$IniText, [switch]$SafeFile, [double]$Seconds = 1.5,
          [switch]$HotReload, [switch]$Immediate, [hashtable]$Expect, [string[]]$LogMust = @(), [string[]]$LogMustNot = @())
    $script:seen++
    if (($script:seen - 1) % $Parts -ne $Part - 1) { return }
    $script:ran++
    Remove-Item $ini, $log, $safe -ErrorAction SilentlyContinue
    if ($null -ne $IniText) { Set-Content -Path $ini -Value $IniText -Encoding ascii }
    if ($SafeFile) { New-Item -ItemType File $safe | Out-Null }
    $hargs = @("$Seconds"); if ($HotReload) { $hargs += 'hotreload' }; if ($Immediate) { $hargs += 'immediate' }
    Push-Location $BinDir
    try { $out = & $harness @hargs; $code = $LASTEXITCODE } finally { Pop-Location }
    $line = $out | Where-Object { $_ -like 'RESULT*' } | Select-Object -Last 1
    $vals = @{}
    if ($line) { foreach ($kv in ($line -replace '^RESULT\s+','') -split '\s+') { $k,$v = $kv -split '=',2; $vals[$k] = $v } }
    $logText = if (Test-Path $log) { Get-Content $log -Raw } else { '' }
    $problems = @()
    if (-not $line) { $problems += "no RESULT line (output: $out)" }
    if ($code -ne 0) { $problems += ("exit code 0x{0:X8} - process did not exit cleanly" -f $code) }
    foreach ($k in $Expect.Keys) {
        $want = "$($Expect[$k])"; $got = $vals[$k]
        if ($want.StartsWith('>')) { if (-not ([int]$got -gt [int]$want.Substring(1))) { $problems += "$k=$got, want $want" } }
        elseif ($got -ne $want) { $problems += "$k=$got, want $want" }
    }
    foreach ($m in $LogMust) { if ($logText -notmatch $m) { $problems += "log missing /$m/" } }
    foreach ($m in $LogMustNot) { if ($logText -match $m) { $problems += "log has unexpected /$m/" } }
    if ($problems) { $script:fails++; Write-Output "FAIL  $Name"; $problems | ForEach-Object { Write-Output "        $_" } }
    else { Write-Output "PASS  $Name" }
}

$allow = "core.allow_unknown_exe = true"

Invoke-Scenario 'unknown exe -> mod steps aside (default settings)' -IniText $null `
    -Expect @{ proxy_loaded = 1; active = 0; hooked = 0; marker_pixel = 0; perf = 0 } `
    -LogMust @('UNKNOWN BUILD', 'PASSTHROUGH', 'lhobvr.ini not found - writing defaults')

Invoke-Scenario 'override on -> hooks, marker visible, smoke line' -IniText $allow -Seconds 11 `
    -Expect @{ active = 1; hooked = 1; frames = '>100'; markers = '>100'; marker_pixel = 1; viewport_kept = 1; test_profile = 0; outside_pixel = '1428C8' } `
    -LogMust @('mode: ACTIVE', 'hook IDirect3DDevice9::Present installed', 'first frame presented', 'SMOKE: proxy=ok', 'speed: .* fps .* gpu off .* free address space') `
    -LogMustNot @('\[ERROR\]', '\[WARN \]', 'test_profile:', 'render.no_vsync: interval')

Invoke-Scenario 'safe-mode file -> steps aside' -IniText $allow -SafeFile `
    -Expect @{ active = 0; hooked = 0; marker_pixel = 0 } -LogMust @('safe-mode file present')

Invoke-Scenario 'features.vr_enabled=false -> steps aside' -IniText "$allow`nfeatures.vr_enabled = false" `
    -Expect @{ active = 0; marker_pixel = 0 } -LogMust @('features.vr_enabled = false')

Invoke-Scenario 'marker flag off -> active, no marker' -IniText "$allow`nfeatures.stage0_marker = false" `
    -Expect @{ active = 1; hooked = 1; markers = 0; marker_pixel = 0 }

Invoke-Scenario 'bad settings -> warnings + defaults, no crash' `
    -IniText "$allow`nfeatures.stage0_marker = maybe`ndiagnostics.log_level = loud`nnonsense line`nmystery.key = 3" `
    -Expect @{ active = 1; marker_pixel = 1 } `
    -LogMust @('stage0_marker = ''maybe'' expected true/false', 'log_level = ''loud'' expected one of', 'no ''=''', 'unknown setting ''mystery.key''', 'config: diagnostics.log_level = info')

Invoke-Scenario 'hot reload: marker turned off while running' -IniText $allow -HotReload `
    -Expect @{ active = 1; marker_pixel = 1; hot_off_pixel = 0 } `
    -LogMust @('hot-reload features.stage0_marker: true -> false')

Invoke-Scenario 'test profile + no vsync + graphics card timers' -Seconds 6 `
    -IniText "$allow`ndev.test_profile = true`nrender.no_vsync = true`ndiagnostics.gpu_time = true" `
    -Expect @{ active = 1; hooked = 1; test_profile = 1 } `
    -LogMust @('test_profile: on', 'speed: .* gpu \d') -LogMustNot @('\[ERROR\]', '\[WARN \]')

Invoke-Scenario 'game asks for vsync off -> kept on (render.flat_vsync default)' -IniText $allow -Immediate `
    -Expect @{ active = 1; interval = 'one' } -LogMust @('render.flat_vsync: the game asked for vsync off -> kept on')

Invoke-Scenario 'render.flat_vsync = game -> left off' -IniText "$allow`nrender.flat_vsync = game" -Immediate `
    -Expect @{ active = 1; interval = 'immediate' } -LogMustNot @('render.flat_vsync: the game asked')

Invoke-Scenario 'render.no_vsync wins over render.flat_vsync' -IniText "$allow`nrender.no_vsync = true" `
    -Expect @{ active = 1; interval = 'immediate' } -LogMust @('render.no_vsync: interval 0x1 -> immediate')

Remove-Item $ini, $log, $safe, (Join-Path $BinDir 'lhobvr-test-profile') -Recurse -ErrorAction SilentlyContinue
Write-Output "part $Part of ${Parts}: ran $script:ran of $script:seen scenarios"
if ($script:fails) { Write-Output "STAGE 0 SUITE: $script:fails FAILED"; exit 1 } else { Write-Output 'STAGE 0 SUITE: ALL GREEN'; exit 0 }
