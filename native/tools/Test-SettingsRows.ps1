[CmdletBinding()]
param(
    [string]$Executable = 'native/out/OneTaskBarNative.exe',
    [string]$Report = '.qa-data/native-settings-rows',
    [ValidateSet(85,90,95,100)][int]$UIVersion = 100
)
$ErrorActionPreference = 'Stop'
$repo = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$build = (Resolve-Path -LiteralPath $Executable).Path
$target = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Report)
if (-not $target.StartsWith($repo + '\', [StringComparison]::OrdinalIgnoreCase)) { throw 'Reports must stay in this checkout' }
$data = Join-Path $target 'data'
New-Item -ItemType Directory -Force $data | Out-Null
$source = Join-Path ([Environment]::GetFolderPath('UserProfile')) 'AppData\Local\OneTaskBar\Data'
Get-ChildItem -LiteralPath $source -Filter '*.json' -File | Copy-Item -Destination $data -Force
$settingsPath = Join-Path $data 'settings.json'
$settings = Get-Content -LiteralPath $settingsPath -Raw | ConvertFrom-Json -AsHashtable
$settings.UIVersion = $UIVersion
$settings | ConvertTo-Json -Depth 50 | Set-Content -LiteralPath $settingsPath -Encoding utf8
$before = (Get-FileHash -LiteralPath $settingsPath).Hash
$oldData = $env:ONETASKBAR_DATA_FOLDER
$oldReport = $env:ONETASKBAR_REPORT_FOLDER
try {
    $env:ONETASKBAR_DATA_FOLDER = $data
    $env:ONETASKBAR_REPORT_FOLDER = $target
    $process = Start-Process -FilePath $build -ArgumentList '--rows-test', '--unpackaged' -WindowStyle Hidden -PassThru
    if (-not $process.WaitForExit(45000)) {
        Stop-Process -Id $process.Id -Force
        throw 'Settings model probe exceeded 45 seconds'
    }
    $rows = Get-Content -LiteralPath (Join-Path $target 'settings-rows.json') -Raw | ConvertFrom-Json
    $result = [ordered]@{
        scope = $rows.scope; version = $rows.version; uiVersion = $UIVersion
        executable = $build; sha256 = (Get-FileHash -LiteralPath $build).Hash
        sourceCommit = (& git -C $repo rev-parse HEAD); exitCode = $process.ExitCode
        rows = $rows.rows.Count; checked = $rows.checked; failed = $rows.failed
        runtimeCasesOutstanding = $rows.runtimeCasesOutstanding; restored = $rows.restored
        storagePassed = $rows.storagePassed
        inputCopySha256 = $before
    }
    $result | ConvertTo-Json | Set-Content -LiteralPath (Join-Path $target 'summary.json') -Encoding utf8
    $result | ConvertTo-Json
    if ($process.ExitCode -ne 0) { throw 'Settings model probe failed; inspect settings-rows.json and native.log' }
} finally {
    $env:ONETASKBAR_DATA_FOLDER = $oldData
    $env:ONETASKBAR_REPORT_FOLDER = $oldReport
}
