# Records the app's transitions (src/MotionFilm.cpp) on a copy of the owner's data, then starts the installed app again.
# The fixture draws its own backdrop, uses a sample track and sample notifications, and sends no input.
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$Report,
    [Parameter(Mandatory)][string]$Ffmpeg,
    [string]$Executable = 'native/out/OneTaskBarNative.exe',
    [ValidateSet(85,90,95,100)][int]$UIVersion = 95,
    [ValidateRange(0,2)][int]$Theme = 1,
    [int]$Rate = 60,
    [string]$Parts = 'start'  # start, launchers, quick, notices, player, settings: comma separated
)
$ErrorActionPreference = 'Stop'
$repo = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$build = (Resolve-Path -LiteralPath $Executable).Path
$installed = Join-Path ([Environment]::GetFolderPath('UserProfile')) 'AppData\Local\OneTaskBar\App\Native\OneTaskBarNative.exe'
$target = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Report)
if (-not $target.StartsWith($repo + '\', [StringComparison]::OrdinalIgnoreCase)) { throw 'Reports must stay in this checkout' }
if (Test-Path (Join-Path $target 'motion.mp4')) { throw 'Use a fresh report directory' }
$data = Join-Path $target 'data'
New-Item -ItemType Directory -Force $data | Out-Null
Get-ChildItem -LiteralPath (Join-Path ([Environment]::GetFolderPath('UserProfile')) 'AppData\Local\OneTaskBar\Data') -Filter '*.json' -File | Copy-Item -Destination $data -Force
$path = Join-Path $data 'settings.json'
$settings = Get-Content -LiteralPath $path -Raw -Encoding UTF8 | ConvertFrom-Json
foreach ($pair in @(@('UIVersion',$UIVersion),@('UITheme',$Theme),@('WeatherAutoLocation',$false),@('WeatherPlace',$null),@('EmergencyExit',$false),@('StartMenuMedia',$true))) {
    $settings | Add-Member -NotePropertyName $pair[0] -NotePropertyValue $pair[1] -Force
}
[IO.File]::WriteAllText($path, ($settings | ConvertTo-Json -Depth 50), [Text.UTF8Encoding]::new($false))
function Installed-App { @(Get-Process -Name OneTaskBarNative -ErrorAction SilentlyContinue | Where-Object { $_.Path -eq $installed }) }
$names = 'ONETASKBAR_DATA_FOLDER','ONETASKBAR_REPORT_FOLDER','ONETASKBAR_PROBE_MOTIONS'
$old = @{}; foreach ($name in $names) { $old[$name] = [Environment]::GetEnvironmentVariable($name) }
$film = $null; $probe = $null; $finished = $false
try {
    & $installed --stop
    foreach ($process in Installed-App) { $null = $process.WaitForExit(10000) }
    if (Installed-App) { throw 'Installed app did not stop' }
    $env:ONETASKBAR_DATA_FOLDER = $data; $env:ONETASKBAR_REPORT_FOLDER = $target; $env:ONETASKBAR_PROBE_MOTIONS = $Parts
    $probe = Start-Process -FilePath $build -ArgumentList '--replace','--panel-probe','--unpackaged' -WindowStyle Hidden -PassThru
    Start-Sleep -Seconds 4
    $start = [Diagnostics.ProcessStartInfo]::new($Ffmpeg)
    $start.Arguments = "-hide_banner -loglevel warning -y -f lavfi -i ddagrab=framerate=${Rate}:draw_mouse=0 -c:v h264_nvenc -preset p4 -cq 17 `"$(Join-Path $target 'motion.mp4')`""
    $start.RedirectStandardInput = $true; $start.RedirectStandardError = $true; $start.UseShellExecute = $false; $start.CreateNoWindow = $true
    $film = [Diagnostics.Process]::Start($start)
    $finished = $probe.WaitForExit(75000)
} finally {
    if ($film -and -not $film.HasExited) { $film.StandardInput.Write('q'); if (-not $film.WaitForExit(8000)) { $film.Kill() } }
    if ($film) { $film.StandardError.ReadToEnd() | Set-Content (Join-Path $target 'ffmpeg.txt') }
    if ($probe -and -not $probe.HasExited) { Stop-Process -Id $probe.Id -Force }
    & $build --restore --unpackaged
    foreach ($name in $names) { [Environment]::SetEnvironmentVariable($name, $old[$name]) }
    if (-not (Installed-App)) { cmd /c start '""' "`"$installed`"" --replace }
    $until = (Get-Date).AddSeconds(20)
    while ((Installed-App).Count -ne 2 -and (Get-Date) -lt $until) { Start-Sleep -Milliseconds 300 }
    "finished=$finished exit=$($probe.ExitCode) owner processes=$((Installed-App).Count)"
}
