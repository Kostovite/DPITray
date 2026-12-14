# Downloads the official GoodbyeDPI release next to this script, if it is missing.
# The archive is checked against a pinned SHA-256 because it contains a kernel driver (WinDivert).
$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'

$tag    = '0.2.3rc3'
$name   = 'goodbyedpi-0.2.3rc3-2'
$sha256 = '37F96B32D050DADCC930A639EBA68E1CCD57ED5C04A5F77DFCA908F01905A4C5'
$url    = "https://github.com/ValdikSS/GoodbyeDPI/releases/download/$tag/$name.zip"

$dest   = Join-Path $PSScriptRoot $name
$needed = 'goodbyedpi.exe', 'WinDivert.dll', 'WinDivert64.sys' | ForEach-Object { Join-Path $dest "x86_64\$_" }
if (-not ($needed | Where-Object { -not (Test-Path -LiteralPath $_) })) {
    Write-Host "GoodbyeDPI is already present: $dest"
    exit 0
}

$tmp = Join-Path ([IO.Path]::GetTempPath()) ([guid]::NewGuid().ToString('N'))
try {
    New-Item -ItemType Directory -Path $tmp | Out-Null
    $zip = Join-Path $tmp "$name.zip"

    Write-Host "Downloading $url"
    [Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12
    Invoke-WebRequest -Uri $url -OutFile $zip -UseBasicParsing

    $actual = (Get-FileHash -LiteralPath $zip -Algorithm SHA256).Hash
    if ($actual -ne $sha256) { throw "Checksum mismatch, nothing was installed. Expected $sha256, got $actual" }

    Expand-Archive -LiteralPath $zip -DestinationPath $tmp
    New-Item -ItemType Directory -Path $dest -Force | Out-Null
    Copy-Item -Path (Join-Path $tmp "$name\*") -Destination $dest -Recurse -Force
    Write-Host "Installed to $dest"
}
finally {
    if (Test-Path -LiteralPath $tmp) { Remove-Item -LiteralPath $tmp -Recurse -Force }
}
