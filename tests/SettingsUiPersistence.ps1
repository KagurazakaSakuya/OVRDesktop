param(
    [Parameter(Mandatory=$true)][string]$Executable,
    [Parameter(Mandatory=$true)][string]$SecondExecutable
)
$ErrorActionPreference = 'Stop'
if (Get-Process OVRDesktop,vrserver -ErrorAction SilentlyContinue) { throw 'Exit OVR Desktop and SteamVR before running this isolated UI test.' }
Add-Type @'
using System;
using System.Text;
using System.Runtime.InteropServices;
public static class SettingsUiFixture {
    private delegate bool Callback(IntPtr h,IntPtr p);
    [DllImport("user32.dll")] private static extern bool EnumWindows(Callback callback,IntPtr p);
    [DllImport("user32.dll")] private static extern uint GetWindowThreadProcessId(IntPtr h,out uint pid);
    [DllImport("user32.dll",CharSet=CharSet.Unicode)] private static extern int GetClassName(IntPtr h,StringBuilder s,int count);
    [DllImport("user32.dll")] public static extern IntPtr GetDlgItem(IntPtr h,int id);
    [DllImport("user32.dll")] public static extern IntPtr SendMessage(IntPtr h,uint m,IntPtr w,IntPtr l);
    [DllImport("kernel32.dll",CharSet=CharSet.Unicode)] private static extern uint GetPrivateProfileString(string section,string key,string fallback,StringBuilder text,uint count,string file);
    public static IntPtr Window(int process) {
        IntPtr found=IntPtr.Zero;
        EnumWindows((h,p)=> {uint pid; GetWindowThreadProcessId(h,out pid); var cls=new StringBuilder(256); GetClassName(h,cls,256);
            if(pid==(uint)process && cls.ToString()=="OVRDesktop.LauncherWindow") {found=h; return false;} return true;},IntPtr.Zero);
        return found;
    }
    public static string Read(string file,string section,string key) {
        var text=new StringBuilder(256); GetPrivateProfileString(section,key,"",text,256,file); return text.ToString();
    }
}
'@
$projectRoot = Split-Path -Parent $PSScriptRoot
$fixtureDirectory = Join-Path $projectRoot ('build\persistence-validation\ui-' + [Guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $fixtureDirectory -Force | Out-Null
$configurationFile = Join-Path $fixtureDirectory 'settings.ini'
[System.IO.File]::WriteAllText($configurationFile,@'
[capture]
monitor=3
fps=60
resolution_height=720
scale=0.75
[input]
touch_mode=0
stabilization=0
deadzone_px=12
smoothing_ms=26
administrator_helper=0
administrator_opt_in=0
[interface]
language=en
[notifications]
enabled=0
[custom]
keep=unchanged
'@,[System.Text.UTF8Encoding]::new($false))
$durableFile = Join-Path $env:LOCALAPPDATA 'OVRDesktop\settings.ini'
$durableHash = if (Test-Path -LiteralPath $durableFile) { (Get-FileHash -LiteralPath $durableFile).Hash } else { $null }
function Send-Command([IntPtr]$Window,[int]$Id) {
    [void][SettingsUiFixture]::SendMessage($Window,0x111,[IntPtr]$Id,[IntPtr]::Zero)
}
function Run-Fixture([string]$Application,[bool]$AllFields,[bool]$AutomaticRefresh=$false) {
    $child = Start-Process -FilePath $Application -ArgumentList @('--background','--settings-file',('"' + $configurationFile + '"')) -WindowStyle Hidden -PassThru
    $window = [IntPtr]::Zero
    try {
        $deadline = (Get-Date).AddSeconds(8)
        do {
            Start-Sleep -Milliseconds 20
            if ($child.HasExited) { throw "Fixture exited before its window opened: $($child.ExitCode)" }
            $window = [SettingsUiFixture]::Window($child.Id)
        } until ($window -ne [IntPtr]::Zero -or (Get-Date) -gt $deadline)
        if ($window -eq [IntPtr]::Zero) { throw 'Own fixture window unavailable.' }
        Send-Command $window 101
        Send-Command $window 121
        if ($AllFields) {
            foreach ($id in @(110,111,123,125,127,129)) { Send-Command $window $id }
            $combo = [SettingsUiFixture]::GetDlgItem($window,113)
            [void][SettingsUiFixture]::SendMessage($combo,0x14e,[IntPtr]2,[IntPtr]::Zero)
            [void][SettingsUiFixture]::SendMessage($window,0x111,[IntPtr](113+65536),$combo)
        }
        if ($AutomaticRefresh) {
            # Move the saved 72 Hz preference down through the presets to Auto.
            for ($step=0; $step -lt 7; ++$step) { Send-Command $window 126 }
        }
        # Exit immediately, before the polling loop has to collect edits.
        Send-Command $window 102
        if (!$child.WaitForExit(5000)) { throw 'Fixture exit did not complete.' }
        if ($child.ExitCode -ne 0) { throw "Fixture failed: $($child.ExitCode)" }
    } finally {
        if (!$child.HasExited) {
            if ($window -ne [IntPtr]::Zero) { Send-Command $window 102 }
            if (!$child.WaitForExit(3000)) { Stop-Process -Id $child.Id }
        }
        $child.Dispose()
    }
}
function Assert-Value([string]$Section,[string]$Key,[string]$Expected) {
    $actual = [SettingsUiFixture]::Read($configurationFile,$Section,$Key)
    if ($actual -ne $Expected) { throw "Saved ${Section}.${Key}: expected $Expected, found $actual" }
}
function Assert-Fields([int]$Radius,[int]$Refresh=72) {
    Assert-Value 'input' 'deadzone_px' "$Radius.000000"
    Assert-Value 'input' 'touch_mode' '1'
    Assert-Value 'input' 'stabilization' '1'
    Assert-Value 'input' 'smoothing_ms' '28.000000'
    Assert-Value 'capture' 'monitor' '3'
    Assert-Value 'capture' 'fps' "$Refresh"
    Assert-Value 'capture' 'resolution_height' '1080'
    Assert-Value 'capture' 'scale' '1.000000'
    Assert-Value 'interface' 'language' 'zh-CN'
    Assert-Value 'notifications' 'enabled' '0'
    Assert-Value 'custom' 'keep' 'unchanged'
}
Run-Fixture ([System.IO.Path]::GetFullPath($Executable)) $true
Assert-Fields 14
Run-Fixture ([System.IO.Path]::GetFullPath($Executable)) $false
Assert-Fields 16
Run-Fixture ([System.IO.Path]::GetFullPath($SecondExecutable)) $false
Assert-Fields 18
Run-Fixture ([System.IO.Path]::GetFullPath($Executable)) $false $true
Assert-Fields 20 0
Run-Fixture ([System.IO.Path]::GetFullPath($SecondExecutable)) $false
Assert-Fields 22 0
$finalHash = if (Test-Path -LiteralPath $durableFile) { (Get-FileHash -LiteralPath $durableFile).Hash } else { $null }
if ($durableHash -ne $finalHash) { throw 'Isolated UI fixtures changed the user settings file.' }
Write-Output 'SETTINGS UI PASS: manual and automatic refresh preferences survive immediate Exit, fresh-process reload and launching from another directory; all settings-page fields and custom keys retained; user configuration unchanged.'
