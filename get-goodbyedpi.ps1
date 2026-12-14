# Downloads the official GoodbyeDPI release next to this script, if it is missing.
# The archive is checked against a pinned SHA-256 because it contains a kernel driver (WinDivert).
# Written for PowerShell 2.0 and later, so that it also runs on Windows 7.
$ErrorActionPreference = 'Stop'

$tag    = '0.2.3rc3'
$name   = 'goodbyedpi-0.2.3rc3-2'
$sha256 = '37F96B32D050DADCC930A639EBA68E1CCD57ED5C04A5F77DFCA908F01905A4C5'
$url    = "https://github.com/ValdikSS/GoodbyeDPI/releases/download/$tag/$name.zip"

$root   = Split-Path -Parent $MyInvocation.MyCommand.Path
$dest   = Join-Path $root $name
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
    # 3072 = TLS 1.2, which GitHub requires (on Windows 7 this needs .NET 4.5 or later)
    try { [Net.ServicePointManager]::SecurityProtocol = 3072 } catch { }
    (New-Object Net.WebClient).DownloadFile($url, $zip)

    $stream = [IO.File]::OpenRead($zip)
    try { $actual = [BitConverter]::ToString([Security.Cryptography.SHA256]::Create().ComputeHash($stream)) -replace '-', '' }
    finally { $stream.Close() }
    if ($actual -ne $sha256) { throw "Checksum mismatch, nothing was installed. Expected $sha256, got $actual" }

    if (Get-Command Expand-Archive -ErrorAction SilentlyContinue) {
        Expand-Archive -LiteralPath $zip -DestinationPath $tmp
    } else {
        $shell = New-Object -ComObject Shell.Application
        $shell.NameSpace($tmp).CopyHere($shell.NameSpace($zip).Items(), 0x14)
    }
    New-Item -ItemType Directory -Path $dest -Force | Out-Null
    Copy-Item -Path (Join-Path $tmp "$name\*") -Destination $dest -Recurse -Force
    Write-Host "Installed to $dest"
}
finally {
    if (Test-Path -LiteralPath $tmp) { Remove-Item -LiteralPath $tmp -Recurse -Force }
}
