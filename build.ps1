# Fetches GoodbyeDPI and builds DpiTray.exe and the manager window.
# Needs: Visual Studio Build Tools (C++ workload) and the .NET 9 SDK. Exit DpiTray first.
$ErrorActionPreference = 'Stop'
$env:PATH = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer;$env:PATH"

& "$PSScriptRoot\get-goodbyedpi.ps1"

& "$PSScriptRoot\tray\build.cmd"
if ($LASTEXITCODE) { throw 'Tray build failed.' }

dotnet publish "$PSScriptRoot\ui\DpiTray.Manager.csproj" -c Release -p:Platform=x64 -o "$PSScriptRoot\manager"
if ($LASTEXITCODE) { throw 'Manager build failed.' }

Write-Host "Done. Run DpiTray.exe"
