# Processor by cycles, private memory and what the time goes to ([loop] and [work] lines), panels closed, on a copy of the
# data in the installed app's place, which comes back afterwards. About a minute and a half.
#   ./native/tools/Measure-Work.ps1 -Report .qa-data/<new folder> [-Music] [-Executable ...] [-Seconds 35]
param([Parameter(Mandatory)][string]$Report, [string]$Executable = 'native/out/OneTaskBarNative.exe', [switch]$Music, [int]$Seconds = 35)
$ErrorActionPreference = 'Stop'
Set-Location (Split-Path -Parent (Split-Path -Parent $PSScriptRoot))
$module = $env:PSModulePath; $env:PSModulePath = $null; $env:ONETASKBAR_LOOP_PROFILE = '1'
try {
    New-Item -ItemType Directory -Force (Split-Path -Parent $Report) | Out-Null
    & "$env:WINDIR\System32\WindowsPowerShell\v1.0\powershell.exe" -NoProfile -ExecutionPolicy Bypass -File native/tools/Test-NativeSession.ps1 -Mode Runtime -Scenario $(if ($Music) { 'Used' } else { 'Fresh' }) -Report $Report -Executable $Executable -UIVersion 95 -DesktopProfile Desktop -WidgetProfile Primary -MediaProfile $(if ($Music) { 'Reference' } else { 'Hidden' }) -Seconds $Seconds *> "$Report.log"
} finally { $env:PSModulePath = $module; Remove-Item Env:ONETASKBAR_LOOP_PROFILE }
$x = Get-Content "$Report/runtime.json" -Raw | ConvertFrom-Json
"$($x.cyclesOneCorePercent) % of one core by cycles, $($x.animationFramesPerSecond) pictures a second, $($x.samples[-1].privateBytesMiB) MiB private"
Get-ChildItem $Report -Recurse -Filter native.log | ForEach-Object { Select-String -Path $_.FullName '\[(loop|work)\]' | Select-Object -Last 40 | ForEach-Object { $_.Line.Substring(24) } }
