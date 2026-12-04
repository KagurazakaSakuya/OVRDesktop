param([ValidateSet('Release','Debug')][string]$Configuration = 'Release')
$ErrorActionPreference = 'Stop'
$projectRoot = Split-Path -Parent $PSScriptRoot
$outputPath = Join-Path $projectRoot "build\$Configuration"
$packageParent = [System.IO.Path]::GetFullPath((Join-Path $projectRoot 'build\package'))
$packagePath = [System.IO.Path]::GetFullPath((Join-Path $packageParent 'OVRDesktop'))
$runtimeFiles = @('OVRDesktop.exe','openvr_api.dll','application.vrmanifest','Notifications.msix')
$assetFiles = @('actions.json','bindings\oculus_touch.json','bindings\knuckles.json','bindings\vive_controller.json')
foreach ($name in $runtimeFiles) {
    if (-not (Test-Path -LiteralPath (Join-Path $outputPath $name) -PathType Leaf)) { throw "Missing runtime file: $name. Run scripts/build.ps1 first." }
}
foreach ($name in $assetFiles) {
    if (-not (Test-Path -LiteralPath (Join-Path $projectRoot "assets\$name") -PathType Leaf)) { throw "Missing controller asset: $name" }
}
# This staging directory is regenerated from an explicit allowlist, so old docs,
# previews or diagnostics cannot leak into the next distribution.
if (-not $packagePath.StartsWith($packageParent + [System.IO.Path]::DirectorySeparatorChar,[System.StringComparison]::OrdinalIgnoreCase) -or
    (Split-Path -Leaf $packagePath) -ne 'OVRDesktop') { throw 'Unsafe package staging path.' }
if (Test-Path -LiteralPath $packagePath) { Remove-Item -LiteralPath $packagePath -Recurse -Force }
New-Item -ItemType Directory -Path $packagePath -Force | Out-Null
foreach ($name in $runtimeFiles) {
    Copy-Item -LiteralPath (Join-Path $outputPath $name) -Destination $packagePath
}
foreach ($name in $assetFiles) {
    $assetDestination = Join-Path $packagePath "assets\$name"
    New-Item -ItemType Directory -Path (Split-Path -Parent $assetDestination) -Force | Out-Null
    Copy-Item -LiteralPath (Join-Path $projectRoot "assets\$name") -Destination $assetDestination
}
# Preserve the bundled DLL's required redistribution notice without adding a
# separate document. INI comments do not affect application configuration.
$defaultSettings = [System.IO.File]::ReadAllText((Join-Path $projectRoot 'config\settings.ini'))
$licenseLines = [System.IO.File]::ReadAllLines((Join-Path $projectRoot 'third_party\openvr\LICENSE'))
$licenseComments = ($licenseLines | ForEach-Object { '; ' + $_ }) -join "`r`n"
$settingsText = $defaultSettings.TrimEnd() + "`r`n`r`n; OpenVR runtime redistribution notice`r`n" + $licenseComments + "`r`n"
[System.IO.File]::WriteAllText((Join-Path $packagePath 'settings.ini'),$settingsText,[System.Text.UTF8Encoding]::new($false))
$allowedFiles = @($runtimeFiles) + @($assetFiles | ForEach-Object { "assets\$_" }) + @('settings.ini')
$actualFiles = @(Get-ChildItem -LiteralPath $packagePath -File -Recurse | ForEach-Object { $_.FullName.Substring($packagePath.Length+1) })
$unexpected = @($actualFiles | Where-Object { $_ -notin $allowedFiles })
if ($unexpected.Count -or $actualFiles.Count -ne $allowedFiles.Count) { throw 'Package does not match its runtime-only file list.' }
$zipPath = Join-Path $projectRoot 'build\OVRDesktop-performance-win64.zip'
Compress-Archive -LiteralPath $packagePath -DestinationPath $zipPath -Force
Write-Host "Packaged: $zipPath ($($actualFiles.Count) runtime/configuration files; launch OVRDesktop.exe directly)"
