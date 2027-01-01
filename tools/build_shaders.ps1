# Turn src/render/shaders/*.hlsl into the .h files the mod is built with (only
# needed after changing a shader; uses fxc from the Windows SDK).
$fxc = Get-ChildItem "${env:ProgramFiles(x86)}\Windows Kits\10\bin\*\x64\fxc.exe" | Sort-Object FullName | Select-Object -Last 1
if (-not $fxc) { throw 'fxc.exe (Windows SDK) not found' }
$dir = "$PSScriptRoot\..\src\render\shaders"
foreach ($e in 'Tiles', 'Window', 'Map', 'Colour') {
    & $fxc.FullName /nologo /T ps_3_0 /E $e /O3 /Vn "kSecondEye$e" /Fh "$dir\second_eye_$($e.ToLower()).h" "$dir\second_eye.hlsl"
    if ($LASTEXITCODE) { throw 'shader build failed' }
}
