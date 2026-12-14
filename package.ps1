# Packs what build.ps1 produced into dist\: a portable zip, and an installer if Inno Setup 6 is present.
param([string]$Version = '0.0.0')
$ErrorActionPreference = 'Stop'

$root  = $PSScriptRoot
$dist  = Join-Path $root 'dist'
$stage = Join-Path $dist 'DpiTray'
$gdpi  = 'goodbyedpi-0.2.3rc3-2'

if (Test-Path -LiteralPath $dist) { Remove-Item -LiteralPath $dist -Recurse -Force }
New-Item -ItemType Directory -Path "$stage\$gdpi" | Out-Null

# Named one by one: DpiTray.ini and DpiTray.hosts next to the exe are personal and must not ship.
Copy-Item "$root\DpiTray.exe", "$root\README.md", "$root\get-goodbyedpi.ps1" $stage
Copy-Item "$root\manager" $stage -Recurse
Copy-Item "$root\$gdpi\x86_64", "$root\$gdpi\licenses" "$stage\$gdpi" -Recurse

Compress-Archive -Path $stage -DestinationPath "$dist\DpiTray-$Version-x64-portable.zip"

$iscc = "${env:ProgramFiles(x86)}\Inno Setup 6\ISCC.exe", "$env:LOCALAPPDATA\Programs\Inno Setup 6\ISCC.exe" |
    Where-Object { Test-Path -LiteralPath $_ } | Select-Object -First 1
if (-not $iscc) { Write-Warning 'Inno Setup 6 not found: only the zip was made.'; exit 0 }
& $iscc /Qp "/DVersion=$Version" "$root\installer\dpitray.iss"
if ($LASTEXITCODE) { throw 'Installer build failed.' }
