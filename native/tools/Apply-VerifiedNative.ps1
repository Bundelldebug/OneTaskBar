[CmdletBinding()]
param([string]$Report = '.qa-data/native-apply', [string]$Executable = '')
$ErrorActionPreference = 'Stop'
$repo = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$build = if ($Executable) { (Resolve-Path -LiteralPath $Executable).Path } else { Join-Path $repo 'native\out\OneTaskBarNative.exe' }
$installed = Join-Path ([Environment]::GetFolderPath('UserProfile')) 'AppData\Local\OneTaskBar\App\Native\OneTaskBarNative.exe'
$target = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Report)
if (-not $target.StartsWith($repo + '\', [StringComparison]::OrdinalIgnoreCase)) { throw 'Reports must stay in this checkout' }
if (-not (Test-Path -LiteralPath $installed)) { throw 'No installed native app at the expected path' }
if (Get-Process -Name OneTaskBar -ErrorAction SilentlyContinue) { throw 'The C# app is running' }
New-Item -ItemType Directory -Force $target | Out-Null
$backup = Join-Path $target 'previous.exe'
Copy-Item -LiteralPath $installed -Destination $backup -Force
$expected = (Get-FileHash -LiteralPath $build).Hash
# Start-Process fails on the installed exe from some agent shells (0xfffffffe); cmd's start does not.
function Start-Installed { cmd /c start '""' "`"$installed`"" --replace }
$stopped = $false
try {
    & $build --stop
    Wait-Process -Name OneTaskBarNative -Timeout 12 -ErrorAction SilentlyContinue
    if (Get-Process -Name OneTaskBarNative -ErrorAction SilentlyContinue) { throw 'Native app did not stop' }
    $stopped = $true
    Copy-Item -LiteralPath $build -Destination $installed -Force
    Start-Installed
    # The app and its guard may take a while to both appear on a busy desktop: wait up to 20 s for the pair.
    $until = (Get-Date).AddSeconds(20)
    do {
        Start-Sleep -Seconds 1
        $running = @(Get-Process -Name OneTaskBarNative -ErrorAction SilentlyContinue | Where-Object { $_.Path -eq $installed })
    } while ($running.Count -ne 2 -and (Get-Date) -lt $until)
    $actual = (Get-FileHash -LiteralPath $installed).Hash
    if ($running.Count -ne 2 -or $actual -ne $expected) { throw 'Installed path, app/guard count or hash did not match' }
    $stopped = $false
    $result = [ordered]@{ installed = $installed; sha256 = $actual; sourceCommit = (& git -C $repo rev-parse HEAD); processes = @($running.Id); applied = (Get-Date).ToString('o') }
    $result | ConvertTo-Json | Set-Content -LiteralPath (Join-Path $target 'installed.json') -Encoding utf8
    $result | ConvertTo-Json
} catch {
    if ($stopped) {
        & $build --stop
        Wait-Process -Name OneTaskBarNative -Timeout 12 -ErrorAction SilentlyContinue
        if (-not (Get-Process -Name OneTaskBarNative -ErrorAction SilentlyContinue)) {
            Copy-Item -LiteralPath $backup -Destination $installed -Force
            Start-Installed
        }
    }
    throw
}
