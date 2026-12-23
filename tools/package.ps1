# Build the mod and make the download: dist\LegoHobbitVR-<version>.zip.
# Only the files listed here go in - never a game file, log or setting.
param([switch]$SkipBuild)
$ErrorActionPreference = 'Stop'
$root = [IO.Path]::GetFullPath("$PSScriptRoot\..")
$ver = [regex]::Match([IO.File]::ReadAllText("$root\CMakeLists.txt"), 'project\(LegoHobbitVR VERSION ([\d.]+)').Groups[1].Value
if (-not $SkipBuild) {
    foreach ($d in 'build', 'build-host') {
        $out = & cmake --build "$root\$d" --config Release
        if ($LASTEXITCODE) { $out | Select-Object -Last 15; throw "building $d failed" }
    }
    & "$root\build\bin\Release\unit_tests.exe" | Select-Object -Last 1
    if ($LASTEXITCODE) { throw 'unit tests failed' }
}
$name = "LegoHobbitVR-$ver"
$stage = "$root\dist\$name"
if (Test-Path $stage) { Remove-Item $stage -Recurse -Force }
New-Item -ItemType Directory -Force "$stage\files", "$stage\licences" | Out-Null
$list = [ordered]@{
    'packaging\Install.cmd'                  = 'Install.cmd'
    'packaging\Uninstall.cmd'                = 'Uninstall.cmd'
    'packaging\files\common.ps1'             = 'files\common.ps1'
    'packaging\files\install.ps1'            = 'files\install.ps1'
    'packaging\files\uninstall.ps1'          = 'files\uninstall.ps1'
    'build\bin\Release\d3d9.dll'             = 'files\d3d9.dll'
    'build-host\bin\Release\lhobvr-host.exe'  = 'files\lhobvr-host.exe'
    'LICENSE'                                = 'licences\LICENSE.txt'
    'THIRD_PARTY_NOTICES.md'                 = 'licences\THIRD_PARTY_NOTICES.txt'
    'third_party\fear-vr\LICENSE'            = 'licences\fear-vr LICENSE.txt'
    'third_party\minhook\LICENSE.txt'        = 'licences\MinHook LICENSE.txt'
    'third_party\openxr-sdk\LICENSE'         = 'licences\OpenXR-SDK LICENSE.txt'
}
foreach ($k in $list.Keys) { Copy-Item "$root\$k" "$stage\$($list[$k])" }
Copy-Item "$root\packaging\READ ME FIRST.txt" $stage
# Windows line ends, whatever git made of them (.cmd files need them)
Get-ChildItem $stage -Recurse -Include *.cmd, *.ps1, 'READ ME FIRST.txt' | ForEach-Object {
    $t = [IO.File]::ReadAllText($_.FullName).Replace("`r`n", "`n").Replace("`n", "`r`n")
    [IO.File]::WriteAllText($_.FullName, $t, [Text.Encoding]::ASCII)
}
$zip = "$root\dist\$name.zip"
if (Test-Path $zip) { Remove-Item $zip -Force }
Compress-Archive -Path $stage -DestinationPath $zip
Remove-Item $stage -Recurse -Force
"$zip  ($([Math]::Round((Get-Item $zip).Length / 1KB)) KB)"
"SHA-256 $((Get-FileHash $zip).Hash)"
