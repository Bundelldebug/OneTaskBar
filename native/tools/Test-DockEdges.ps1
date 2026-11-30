[CmdletBinding()]
param([string]$Report = '.qa-data/native-dock-edges', [switch]$Fluid)
$ErrorActionPreference = 'Stop'
$repo = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$target = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Report)
if (-not $target.StartsWith($repo + '\', [StringComparison]::OrdinalIgnoreCase)) { throw 'Reports must stay in this checkout' }
$data = Join-Path $target 'data'
New-Item -ItemType Directory -Force $data | Out-Null
$source = Join-Path ([Environment]::GetFolderPath('UserProfile')) 'AppData\Local\OneTaskBar\Data'
Get-ChildItem -LiteralPath $source -Filter '*.json' -File | Copy-Item -Destination $data -Force
$build = Join-Path $repo 'native\out\OneTaskBarNative.exe'
$oldData = $env:ONETASKBAR_DATA_FOLDER
$oldReport = $env:ONETASKBAR_REPORT_FOLDER
$oldFluid = $env:ONETASKBAR_PROBE_FLUID
try {
    $env:ONETASKBAR_DATA_FOLDER = $data
    $env:ONETASKBAR_REPORT_FOLDER = $target
    $env:ONETASKBAR_PROBE_FLUID = $(if ($Fluid) { '1' } else { $null })
    $started = Get-Date
    $process = Start-Process -FilePath $build -ArgumentList '--dock-edges-test', '--unpackaged' -WindowStyle Hidden -PassThru
    if (-not $process.WaitForExit(45000)) {
        Stop-Process -Id $process.Id -Force
        throw 'Dock probe exceeded 45 seconds'
    }
    $shots = @(Get-ChildItem -LiteralPath $target -Filter '*.png' | Where-Object { $_.LastWriteTime -ge $started })
    $passed = $process.ExitCode -eq 0 -and $shots.Count -eq 16
    $result = [ordered]@{ executable = $build; sha256 = (Get-FileHash -LiteralPath $build).Hash; sourceCommit = (& git -C $repo rev-parse HEAD); exitCode = $process.ExitCode; freshScreenshots = $shots.Count; passed = $passed }
    $result | ConvertTo-Json | Set-Content -LiteralPath (Join-Path $target 'summary.json') -Encoding utf8
    $result | ConvertTo-Json
    if (-not $passed) { throw 'Dock probe failed; inspect summary and native.log' }
} finally {
    $env:ONETASKBAR_DATA_FOLDER = $oldData
    $env:ONETASKBAR_REPORT_FOLDER = $oldReport
    $env:ONETASKBAR_PROBE_FLUID = $oldFluid
}
