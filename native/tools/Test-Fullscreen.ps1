[CmdletBinding()]
param([string]$Report = '.qa-data/native-fullscreen-port')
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
try {
    $env:ONETASKBAR_DATA_FOLDER = $data
    $env:ONETASKBAR_REPORT_FOLDER = $target
    $process = Start-Process -FilePath $build -ArgumentList '--fullscreen-test', '--unpackaged' -WindowStyle Hidden -PassThru
    if (-not $process.WaitForExit(30000)) {
        Stop-Process -Id $process.Id -Force
        throw 'Fullscreen probe exceeded 30 seconds'
    }
    $result = [ordered]@{
        executable = $build
        sha256 = (Get-FileHash -LiteralPath $build -Algorithm SHA256).Hash
        sourceCommit = (& git -C $repo rev-parse HEAD)
        exitCode = $process.ExitCode
        finished = (Get-Date).ToString('o')
        screenshots = @(Get-ChildItem -LiteralPath $target -Filter '*.png' | Select-Object -ExpandProperty Name)
    }
    $result | ConvertTo-Json | Set-Content -LiteralPath (Join-Path $target 'summary.json') -Encoding utf8
    Get-Content -LiteralPath (Join-Path $target 'summary.json')
    if ($process.ExitCode -ne 0) { throw "Fullscreen probe failed: $($process.ExitCode)" }
} finally {
    $env:ONETASKBAR_DATA_FOLDER = $oldData
    $env:ONETASKBAR_REPORT_FOLDER = $oldReport
}
