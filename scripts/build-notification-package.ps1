param([ValidateSet('Release','Debug')][string]$Configuration = 'Release')
$ErrorActionPreference = 'Stop'
$projectRoot = Split-Path -Parent $PSScriptRoot
$source = Join-Path $projectRoot 'packaging\notifications'
$output = Join-Path $projectRoot "build\$Configuration"
$sdkRoot = Join-Path ${env:ProgramFiles(x86)} 'Windows Kits\10\bin'
$makeappx = Get-ChildItem -LiteralPath $sdkRoot -Directory | Sort-Object Name -Descending |
    ForEach-Object { Join-Path $_.FullName 'x64\makeappx.exe' } | Where-Object { Test-Path -LiteralPath $_ } | Select-Object -First 1
if (-not $makeappx) { throw 'Windows SDK MakeAppx.exe is required.' }
Add-Type -AssemblyName System.Drawing
$logo = [System.Drawing.Bitmap]::new(150,150)
$graphics = [System.Drawing.Graphics]::FromImage($logo)
try {
    $graphics.Clear([System.Drawing.Color]::FromArgb(15,21,30))
    $pen = [System.Drawing.Pen]::new([System.Drawing.Color]::FromArgb(91,227,226),8)
    try { $graphics.DrawRectangle($pen,25,35,100,70); $graphics.DrawLine($pen,55,122,95,122); $graphics.DrawLine($pen,75,108,75,120) } finally { $pen.Dispose() }
    $logo.Save((Join-Path $source 'Logo.png'),[System.Drawing.Imaging.ImageFormat]::Png)
} finally { $graphics.Dispose(); $logo.Dispose() }
# External executables deliberately remain in the portable application directory.
& $makeappx pack /o /d $source /nv /p (Join-Path $output 'Notifications.msix') | Out-Null
if ($LASTEXITCODE -ne 0) { throw 'Notification identity package build failed.' }
Write-Host 'Built optional Windows 11 notification identity package.'
