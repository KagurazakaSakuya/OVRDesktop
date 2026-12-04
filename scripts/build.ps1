param([ValidateSet('Release','Debug')][string]$Configuration = 'Release')
$ErrorActionPreference = 'Stop'
$projectRoot = Split-Path -Parent $PSScriptRoot
$vswherePath = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
if (-not (Test-Path -LiteralPath $vswherePath)) { throw 'Install Visual Studio 2022 with Desktop development with C++.' }
$msbuildPath = & $vswherePath -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -find 'MSBuild\**\Bin\MSBuild.exe' | Select-Object -First 1
if (-not $msbuildPath) { throw 'MSVC C++ build tools were not found.' }
& $msbuildPath (Join-Path $projectRoot 'OVRDesktop.vcxproj') /nologo /m /v:minimal "/p:Configuration=$Configuration" /p:Platform=x64
if ($LASTEXITCODE -ne 0) { throw 'Application build failed.' }
& $msbuildPath (Join-Path $projectRoot 'tests\CoreTests.vcxproj') /nologo /m /v:minimal "/p:Configuration=$Configuration" /p:Platform=x64
if ($LASTEXITCODE -ne 0) { throw 'Test build failed.' }
& (Join-Path $projectRoot "build\tests\$Configuration\CoreTests.exe")
if ($LASTEXITCODE -ne 0) { throw 'Core tests failed.' }
& $msbuildPath (Join-Path $projectRoot 'tests\SettingsPersistenceTests.vcxproj') /nologo /m /v:minimal "/p:Configuration=$Configuration" /p:Platform=x64
if ($LASTEXITCODE -ne 0) { throw 'Settings persistence test build failed.' }
& (Join-Path $projectRoot "build\settings-persistence-tests\$Configuration\bin\SettingsPersistenceTests.exe")
if ($LASTEXITCODE -ne 0) { throw 'Settings persistence tests failed.' }
& (Join-Path $PSScriptRoot 'validate-assets.ps1')
& (Join-Path $PSScriptRoot 'build-notification-package.ps1') -Configuration $Configuration
Write-Host "Built: $(Join-Path $projectRoot "build\$Configuration\OVRDesktop.exe")"
