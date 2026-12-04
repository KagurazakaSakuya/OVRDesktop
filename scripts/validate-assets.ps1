$ErrorActionPreference = 'Stop'
$projectRoot = Split-Path -Parent $PSScriptRoot
$assetsPath = Join-Path $projectRoot 'assets'
$manifest = Get-Content -Raw -Encoding UTF8 -LiteralPath (Join-Path $assetsPath 'actions.json') | ConvertFrom-Json
$actions = @{}
foreach ($action in $manifest.actions) {
    if ($actions.ContainsKey($action.name)) { throw "Duplicate action: $($action.name)" }
    $actions[$action.name] = $action.type
}
$controllerSource = Get-Content -Raw -Encoding UTF8 -LiteralPath (Join-Path $projectRoot 'src\ControllerInput.h')
foreach ($match in [regex]::Matches($controllerSource, 'action\("([^"\r\n]+)"\)')) {
    $path = $match.Groups[1].Value
    if (-not $actions.ContainsKey($path)) { throw "C++ references missing action: $path" }
}
foreach ($default in $manifest.default_bindings) {
    $binding = Get-Content -Raw -Encoding UTF8 -LiteralPath (Join-Path $assetsPath $default.binding_url) | ConvertFrom-Json
    if ($binding.controller_type -ne $default.controller_type) { throw 'Mismatched controller type.' }
    $grips = @($binding.bindings.'/actions/global'.sources)
    if ($grips.Count -ne 2) { throw 'Global shortcut must have exactly two grip sources.' }
    foreach ($hand in @('left','right')) {
        $source = @($grips | Where-Object { $_.path -eq "/user/hand/$hand/input/grip" })
        if ($source.Count -ne 1 -or $source[0].inputs.click.output -ne '/actions/global/in/grip' -or $source[0].mode -ne 'button') {
            throw "Missing physical $hand grip in $($binding.controller_type)"
        }
    }
    if (@($binding.bindings.'/actions/desktop'.sources | Where-Object { $_.path -like '*/input/grip' }).Count) {
        throw 'Grip must not be duplicated across action sets; route grab and shortcut from the global action.'
    }
    $seen = @{}
    foreach ($set in $binding.bindings.PSObject.Properties) {
        if ($set.Name -notin $manifest.action_sets.name) { throw "Unknown action set: $($set.Name)" }
        foreach ($pose in $set.Value.poses) {
            if ($actions[$pose.output] -ne 'pose') { throw "Invalid pose: $($pose.output)" }
            $seen[$pose.output] = $true
        }
        foreach ($source in $set.Value.sources) {
            foreach ($inputEntry in $source.inputs.PSObject.Properties) {
                $output = $inputEntry.Value.output
                if (-not $actions.ContainsKey($output)) { throw "Unresolved action: $output" }
                if (-not $output.StartsWith($set.Name + '/')) { throw "Action in wrong set: $output" }
                $seen[$output] = $true
            }
        }
    }
    foreach ($action in $manifest.actions) {
        if ($action.requirement -ne 'optional' -and -not $seen.ContainsKey($action.name)) { throw "Missing binding in $($default.controller_type): $($action.name)" }
    }
    foreach ($set in $binding.bindings.PSObject.Properties) {
        foreach ($kind in @('sources','poses')) {
            $left = @($set.Value.$kind | Where-Object { $_ -and $_.path -and $_.path.StartsWith('/user/hand/left/') })
            $right = @($set.Value.$kind | Where-Object { $_ -and $_.path -and $_.path.StartsWith('/user/hand/right/') })
            $leftJson = ConvertTo-Json -InputObject $left -Depth 20 -Compress
            $rightJson = ConvertTo-Json -InputObject $right -Depth 20 -Compress
            $leftJson = $leftJson.Replace('/user/hand/left/','/user/hand/right/')
            if ($binding.controller_type -eq 'oculus_touch') {
                $leftJson = $leftJson.Replace('/input/x"','/input/a"').Replace('/input/y"','/input/b"')
            }
            if ($leftJson -cne $rightJson) { throw "Asymmetric $kind in $($binding.controller_type) $($set.Name)" }
        }
    }
}
$app = Get-Content -Raw -Encoding UTF8 -LiteralPath (Join-Path $projectRoot 'application.vrmanifest') | ConvertFrom-Json
if ($app.applications[0].app_key -ne 'local.ovrdesktop') { throw 'App identity mismatch.' }
if ($app.applications[0].is_dashboard_overlay -ne $true) { throw 'SteamVR auto-launch requires an overlay manifest.' }
if ($app.applications[0].arguments -ne '--background') { throw 'Auto-launch must use background mode.' }
Write-Host "PASS: action references, dual-grip shortcut and symmetric sources/poses in all $($manifest.default_bindings.Count) default bindings. Runtime binding validation still requires SteamVR."
