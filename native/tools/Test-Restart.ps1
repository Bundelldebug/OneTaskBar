# Whether the app comes back after a lost drawing device, a crash and an uncaught error, stops after the third time, and
# leaves the Windows taskbar as it was. Runs the build on a copy of the data; the installed app is stopped and started again.
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$Report,
    [string]$Executable = 'native/out/OneTaskBarNative.exe',
    [ValidateSet('device','crash','error')][string[]]$Faults = @('device','crash','error')
)
$ErrorActionPreference = 'Stop'
$repo = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$build = (Resolve-Path -LiteralPath $Executable).Path
$target = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Report)
if (-not $target.StartsWith($repo + '\', [StringComparison]::OrdinalIgnoreCase)) { throw 'Reports must stay inside this checkout' }
if (Test-Path $target) { throw 'Use a fresh report directory' }
if (Get-Process | Where-Object { $_.Name -like '*Shipping*' }) { throw 'A game is running' }
$home_ = [Environment]::GetFolderPath('UserProfile')
$installed = Join-Path $home_ 'AppData\Local\OneTaskBar\App\Native\OneTaskBarNative.exe'
$data = Join-Path $target 'data'
New-Item -ItemType Directory -Force $data | Out-Null
Get-ChildItem -LiteralPath (Join-Path $home_ 'AppData\Local\OneTaskBar\Data') -Filter '*.json' -File | Copy-Item -Destination $data
Add-Type @'
using System;
using System.Runtime.InteropServices;
public static class RestartState {
 [StructLayout(LayoutKind.Sequential)] public struct Rect { public int Left,Top,Right,Bottom; }
 [DllImport("user32.dll")] public static extern bool SystemParametersInfo(uint action,uint count,out Rect rect,uint flags);
 [DllImport("user32.dll",CharSet=CharSet.Unicode)] public static extern IntPtr FindWindow(string cls,string title);
 [DllImport("user32.dll")] public static extern bool GetLayeredWindowAttributes(IntPtr hwnd,out uint color,out byte alpha,out uint flags);
 public static string Read() {
  Rect r; SystemParametersInfo(48,0,out r,0); uint c,f; byte a; bool layered=GetLayeredWindowAttributes(FindWindow("Shell_TrayWnd",null),out c,out a,out f);
  return r.Left+","+r.Top+","+r.Right+","+r.Bottom+" hidden="+(layered&&a==0);
 }
}
'@
function Running([string]$path) { @(Get-Process -Name OneTaskBarNative -ErrorAction SilentlyContinue | Where-Object { $_.Path -eq $path }) }
$names = 'ONETASKBAR_DATA_FOLDER','ONETASKBAR_REPORT_FOLDER','ONETASKBAR_FAULT'
$results = @()
$restored = $false
try {
    & $installed --stop
    $watch = [Diagnostics.Stopwatch]::StartNew()
    while ((Running $installed) -and $watch.ElapsedMilliseconds -lt 12000) { Start-Sleep -Milliseconds 100 }
    if (Running $installed) { throw 'The installed app did not stop' }
    Start-Sleep -Milliseconds 700
    $before = [RestartState]::Read()
    foreach ($fault in $Faults) {
        $folder = Join-Path $target $fault
        New-Item -ItemType Directory -Force $folder | Out-Null
        $env:ONETASKBAR_DATA_FOLDER = $data; $env:ONETASKBAR_REPORT_FOLDER = $folder; $env:ONETASKBAR_FAULT = $fault
        Start-Process -FilePath $build -ArgumentList '--replace','--unpackaged' -WindowStyle Hidden | Out-Null
        $log = Join-Path $folder 'native.log'
        $hidden = 0
        $watch.Restart()
        do {
            Start-Sleep -Milliseconds 250
            if ([RestartState]::Read() -like '*hidden=True') { $hidden++ }
            $text = if (Test-Path $log) { Get-Content -LiteralPath $log -Raw } else { '' }
            $gaveUp = $text -like '*not started again: it ended too often*'
        } while (-not ($gaveUp -and -not (Running $build)) -and $watch.ElapsedMilliseconds -lt 35000)
        Start-Sleep -Milliseconds 500
        $after = [RestartState]::Read()
        $starts = ([regex]::Matches($text, '\[app\] started')).Count
        $results += [ordered]@{ fault = $fault; starts = $starts; again = ([regex]::Matches($text, 'started again as')).Count; gaveUp = $gaveUp
            seconds = [int]$watch.Elapsed.TotalSeconds; tookTaskbar = $hidden -gt 0; before = $before; after = $after
            passed = $starts -eq 4 -and $gaveUp -and $hidden -gt 0 -and $after -eq $before -and -not (Running $build) }
    }
} finally {
    # The fixture keeps the taskbar's earlier state in its own folder: give that back before the installed app reads it.
    Running $build | ForEach-Object { Stop-Process -Id $_.Id -Force }
    & $build --restore --unpackaged | Out-Null
    foreach ($name in $names) { [Environment]::SetEnvironmentVariable($name, $null) }
    Start-Sleep -Milliseconds 700
    if (-not (Running $installed)) { cmd /c start '""' "`"$installed`"" --replace }
    $watch = [Diagnostics.Stopwatch]::StartNew()
    while ((Running $installed).Count -lt 2 -and $watch.ElapsedMilliseconds -lt 15000) { Start-Sleep -Milliseconds 200 }
    $restored = (Running $installed).Count -ge 2
    [ordered]@{ sha256 = (Get-FileHash $build).Hash; results = $results; ownerRestored = $restored } | ConvertTo-Json -Depth 5 |
        Tee-Object -FilePath (Join-Path $target 'summary.json')
}
if (-not $restored -or @($results | Where-Object { -not $_.passed }).Count) { throw 'Restart check failed; see summary.json' }
