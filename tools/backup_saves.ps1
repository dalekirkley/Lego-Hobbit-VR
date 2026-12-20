# Copy the player's settings and Steam cloud saves to backups\saves\<time>_<label>.
# Only reads the originals.
param([string]$Label = 'manual')
. "$PSScriptRoot\common.ps1"
$dst = "$Repo\backups\saves\$(Get-Date -Format 'yyyy-MM-dd_HHmmss')_$Label"
New-Item -ItemType Directory -Force "$dst\settings", "$dst\steam-cloud" | Out-Null
$settings = "$env:APPDATA\Warner Bros. Interactive Entertainment\LEGO The Hobbit"
if (Test-Path $settings) { Copy-Item "$settings\*" "$dst\settings" -Recurse }
Get-ChildItem 'C:\Program Files (x86)\Steam\userdata\*\285160' -Directory -ErrorAction SilentlyContinue |
    ForEach-Object { Copy-Item $_.FullName "$dst\steam-cloud\$($_.Parent.Name)" -Recurse }
$n = @(Get-ChildItem "$dst\steam-cloud" -Recurse -Filter *.savegamedata).Count
"backed up $n save file(s) to $dst"
