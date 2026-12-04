# Keep both controllers symmetric; run when changing default mappings.
$ErrorActionPreference = 'Stop'
$projectRoot = Split-Path -Parent $PSScriptRoot
function New-BindingSource([string]$Hand, [string]$Component, [string]$Mode, [hashtable]$Inputs, [hashtable]$Parameters = @{}) {
    $source = [ordered]@{ path="/user/hand/$Hand/input/$Component"; mode=$Mode; inputs=$Inputs }
    if ($Parameters.Count) { $source['parameters'] = $Parameters }
    return $source
}
foreach ($type in @('oculus_touch','knuckles','vive_controller')) {
    $globalSources = @()
    $desktopSources = @()
    $poses = @()
    foreach ($hand in @('left','right')) {
        $axis = if ($type -eq 'knuckles') { 'thumbstick' } elseif ($type -eq 'vive_controller') { 'trackpad' } else { 'joystick' }
        $gripParameters = if ($type -eq 'oculus_touch') { @{ click_activate_threshold='0.7'; click_deactivate_threshold='0.5' } }
            elseif ($type -eq 'knuckles') { @{ force_input='force'; click_activate_threshold='0.65'; click_deactivate_threshold='0.6' } }
            else { @{} }
        $globalSources += New-BindingSource $hand 'grip' 'button' @{ click=@{ output='/actions/global/in/grip' } } $gripParameters
        $poses += [ordered]@{ path="/user/hand/$hand/pose/tip"; output='/actions/desktop/in/pose' }
        $desktopSources += New-BindingSource $hand 'trigger' 'button' @{ click=@{ output='/actions/desktop/in/left_click' } } @{ click_activate_threshold='0.65'; click_deactivate_threshold='0.5' }
        if ($type -ne 'vive_controller') {
            $secondary = if ($type -eq 'oculus_touch' -and $hand -eq 'left') { 'x' } else { 'a' }
            $desktopSources += New-BindingSource $hand $secondary 'button' @{ click=@{ output='/actions/desktop/in/right_click' } }
        }
        $axisInputs = @{ position=@{ output='/actions/desktop/in/scroll' } }
        if ($type -eq 'vive_controller') { $axisInputs['click'] = @{ output='/actions/desktop/in/right_click' } }
        $axisMode = if ($type -eq 'vive_controller') { 'trackpad' } else { 'joystick' }
        $desktopSources += New-BindingSource $hand $axis $axisMode $axisInputs
        if ($type -eq 'oculus_touch') {
            $modeButton = if ($hand -eq 'left') { 'y' } else { 'b' }
            $desktopSources += New-BindingSource $hand $modeButton 'button' @{ click=@{ output='/actions/desktop/in/touch_mode' } }
        }
    }
    $binding = [ordered]@{
        app_key='local.ovrdesktop'; controller_type=$type
        description='Double-squeeze BOTH grips together to show/hide; hold one grip to move screen; symmetric controls'
        name="OVRDesktop - $type - Dual Grip"
        bindings=[ordered]@{
            '/actions/global'=[ordered]@{ sources=$globalSources }
            '/actions/desktop'=[ordered]@{ poses=$poses; sources=$desktopSources }
        }
    }
    $path = Join-Path $projectRoot "assets\bindings\$type.json"
    [IO.File]::WriteAllText($path, ($binding | ConvertTo-Json -Depth 20) + [Environment]::NewLine, [Text.UTF8Encoding]::new($false))
}
Write-Host 'Generated symmetric Touch, Index and Vive bindings.'
