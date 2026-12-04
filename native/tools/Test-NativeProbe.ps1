[CmdletBinding()]
param(
    [ValidateSet('thread-lifetime','dock-power','reference-motion','island-reference','activity-output','dock-row-motion','clock-controls','clock-inspect','live-notifications','live-cards','work-area','rows','power-cadence','nowbar-reference','dock-alignment','display-parts','linked-apps','loading','island-order','topbar-output','recent-apps','widget-displays','media-art','render-quality','media-logo','reference-ui','widgets','dex','activation','nowbar-order','output-devices','launch','activity','chips','topbar-art','pinned-tray','topbar-power','icons','preferences','start-phone','touch','options','wallpaper','data','apps','loc','band','island','drop','flight','nowbar-ink','hud','buds','fullscreen','dock-edges','startup-check','update-check','notice','services')]
    [Parameter(Mandatory)][string]$Mode,
    [Parameter(Mandatory)][string]$Report,
    [string]$Executable = 'native/out/OneTaskBarNative.exe',
    [ValidateSet(85,90,95,100)][int]$UIVersion = 100,
    [ValidateRange(10,300)][int]$Timeout = 60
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
$settings = Get-Content -LiteralPath $settingsPath -Raw | ConvertFrom-Json -AsHashtable
$settings.UIVersion = $UIVersion
# Fixtures must not request the PC's location or modify startup/admin/desktop-menu state.
$settings.WeatherAutoLocation = $false
$settings.WeatherPlace = $null
if ($Mode -eq 'nowbar-order') {
    $settings.ShowNowBar = $true
    $settings.DexDesktop = $false
    $settings.DockEdge = 3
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
    $process = Start-Process -FilePath $build -ArgumentList $flag, '--unpackaged' -WindowStyle Hidden -PassThru
    $timedOut = -not $process.WaitForExit($Timeout * 1000)
    if ($timedOut) {
        Stop-Process -Id $process.Id -Force
        $process.WaitForExit()
    }
    $result = [ordered]@{
        mode = $Mode; executable = $build; sha256 = (Get-FileHash -LiteralPath $build).Hash
        sourceCommit = (& git -C $repo rev-parse HEAD); uiVersion = $UIVersion
        exitCode = $process.ExitCode; timedOut = $timedOut; finished = (Get-Date).ToString('o')
        screenshots = @(Get-ChildItem -LiteralPath $target -Filter '*.png' | Where-Object { $_.LastWriteTime -ge $started } | Select-Object -ExpandProperty Name)
        scope = 'isolated native fixture; no global input; installed app not stopped'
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
