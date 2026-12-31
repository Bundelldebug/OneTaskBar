[CmdletBinding()]
param(
    [ValidateSet('thread-lifetime','dock-power','reference-motion','island-reference','activity-output','dock-row-motion','clock-controls','clock-inspect','live-notifications','live-cards','work-area','rows','power-cadence','nowbar-reference','dock-alignment','display-parts','linked-apps','loading','island-order','topbar-output','recent-apps','widget-displays','media-art','render-quality','media-logo','reference-ui','widgets','dex','activation','nowbar-order','output-devices','launch','activity','chips','topbar-art','live-tray','pinned-tray','topbar-power','icons','preferences','start-phone','touch','options','wallpaper','data','apps','loc','band','island','drop','flight','nowbar-ink','hud','buds','fullscreen','dock-edges','startup-check','update-check','notice','services','recovery','reminder-sync','admin-trust','window-table','oriel','bar-widgets','start-key','features')]
    [Parameter(Mandatory)][string]$Mode,
    [Parameter(Mandatory)][string]$Report,
    [string]$Executable = 'native/out/OneTaskBarNative.exe',
    [ValidateSet(85,90,95,100)][int]$UIVersion = 100,
    [ValidateRange(10,300)][int]$Timeout = 60,
    # Half of a check: what needs the real screen, or everything else (native/src/core/CheckPart.h).
    [ValidateSet('','screen','rest')][string]$Part = '',
    [switch]$Contrast
)
$ErrorActionPreference = 'Stop'
$repo = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$build = (Resolve-Path -LiteralPath $Executable).Path
$target = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Report)
if (-not $target.StartsWith($repo + '\', [StringComparison]::OrdinalIgnoreCase)) { throw 'Reports must stay in this checkout' }
if (Test-Path (Join-Path $target 'summary.json')) { throw 'Use a fresh report directory' }
$data = Join-Path $target 'data'
New-Item -ItemType Directory -Force $data | Out-Null
$source = Join-Path ([Environment]::GetFolderPath('UserProfile')) 'AppData\Local\OneTaskBar\Data'
Get-ChildItem -LiteralPath $source -Filter '*.json' -File | Copy-Item -Destination $data -Force
$settingsPath = Join-Path $data 'settings.json'
# Windows PowerShell 5.1 has no -AsHashtable: values are set through Add-Member so missing keys are added too.
$settings = Get-Content -LiteralPath $settingsPath -Raw -Encoding UTF8 | ConvertFrom-Json
function Set-ProbeSetting([string]$Name, $Value) { $settings | Add-Member -NotePropertyName $Name -NotePropertyValue $Value -Force }
Set-ProbeSetting UIVersion ($UIVersion)
if ($Contrast) { Set-ProbeSetting HighContrast ($true) }
# Fixtures must not request the PC's location or modify startup/admin/desktop-menu state.
Set-ProbeSetting WeatherAutoLocation ($false)
Set-ProbeSetting WeatherPlace ($null)
if ($Mode -eq 'nowbar-reference') {
    # This fixture asserts the default compact width. The owner's saved custom width remains untouched.
    Set-ProbeSetting NowBarMediaWidth (164)
}
if ($Mode -eq 'island-reference') {
    # The80/200ms reference frames use standard timing, independently of either saved speed control.
    Set-ProbeSetting FluidMotionSpeed (100)
    Set-ProbeSetting FluidSpeedPercent (100)
}
if ($Mode -eq 'nowbar-order') {
    Set-ProbeSetting ShowNowBar ($true)
    Set-ProbeSetting DexDesktop ($false)
    Set-ProbeSetting DockEdge (3)
}
$settings | ConvertTo-Json -Depth 50 | Set-Content -LiteralPath $settingsPath -Encoding utf8
$oldData = $env:ONETASKBAR_DATA_FOLDER
$oldReport = $env:ONETASKBAR_REPORT_FOLDER
$oldFluid = $env:ONETASKBAR_PROBE_FLUID
$oldClock = $env:ONETASKBAR_CLOCK_FILE
$oldRecordings = $env:ONETASKBAR_RECORDINGS_FOLDER
$started = Get-Date
try {
    $env:ONETASKBAR_DATA_FOLDER = $data
    $env:ONETASKBAR_REPORT_FOLDER = $target
    $env:ONETASKBAR_PROBE_FLUID = if ($UIVersion -ge 100) { '1' } else { $null }
    if ($Mode -in @('island-reference','clock-controls','activity','chips','display-parts','dock-alignment','live-notifications','live-cards')) {
        # A private app hive and recording folder; never read/write the owner's Windows Clock state.
        $env:ONETASKBAR_CLOCK_FILE = Join-Path $target 'clock-fixture.hiv'
        $env:ONETASKBAR_RECORDINGS_FOLDER = Join-Path $target 'recordings'
        New-Item -ItemType Directory -Force $env:ONETASKBAR_RECORDINGS_FOLDER | Out-Null
    }
    $flag = if ($Mode.EndsWith('-check')) { "--$Mode" } else { "--$Mode-test" }
    $foregroundTrace = @()
    if ($Mode -eq 'render-quality' -and -not ('NativeProbeForeground' -as [type])) {
        Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
public static class NativeProbeForeground {
 [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
 [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr hwnd,out uint pid);
}
'@
    }
    $process = Start-Process -FilePath $build -ArgumentList (@($flag, '--unpackaged') + @(if ($Part) { "--part=$Part" })) -WindowStyle Hidden -PassThru
    if ($Mode -eq 'render-quality') {
        $watch = [Diagnostics.Stopwatch]::StartNew()
        $lastForeground = -1L
        do {
            $foregroundWindow = [NativeProbeForeground]::GetForegroundWindow()
            if ($foregroundWindow.ToInt64() -ne $lastForeground) {
                [uint32]$foregroundProcess = 0
                $null = [NativeProbeForeground]::GetWindowThreadProcessId($foregroundWindow,[ref]$foregroundProcess)
                $foregroundTrace += [pscustomobject]@{elapsedMs=[int]$watch.ElapsedMilliseconds; hwnd=$foregroundWindow.ToInt64(); processId=$foregroundProcess; owned=$foregroundProcess -eq $process.Id}
                $lastForeground = $foregroundWindow.ToInt64()
            }
            $ended = $process.WaitForExit(100)
        } while (-not $ended -and $watch.ElapsedMilliseconds -lt $Timeout * 1000)
        $timedOut = -not $ended
    } else {
        $timedOut = -not $process.WaitForExit($Timeout * 1000)
    }
    if ($timedOut) {
        Stop-Process -Id $process.Id -Force
        $process.WaitForExit()
    }
    $result = [ordered]@{
        mode = $Mode; part = $Part; executable = $build; sha256 = (Get-FileHash -LiteralPath $build).Hash
        sourceCommit = (& git -C $repo rev-parse HEAD); uiVersion = $UIVersion
        exitCode = $process.ExitCode; timedOut = $timedOut; finished = (Get-Date).ToString('o')
        screenshots = @(Get-ChildItem -LiteralPath $target -Filter '*.png' | Where-Object { $_.LastWriteTime -ge $started } | Select-Object -ExpandProperty Name)
        scope = 'isolated native fixture; no global input; installed app not stopped'
        foregroundTrace = $foregroundTrace
    }
    $result | ConvertTo-Json -Depth 4 | Set-Content -LiteralPath (Join-Path $target 'summary.json') -Encoding utf8
    $result | ConvertTo-Json -Depth 4
    if ($timedOut -or $process.ExitCode -ne 0) { throw 'Native probe failed; inspect summary and its report/log' }
} finally {
    $env:ONETASKBAR_DATA_FOLDER = $oldData
    $env:ONETASKBAR_REPORT_FOLDER = $oldReport
    $env:ONETASKBAR_PROBE_FLUID = $oldFluid
    $env:ONETASKBAR_CLOCK_FILE = $oldClock
    $env:ONETASKBAR_RECORDINGS_FOLDER = $oldRecordings
}
