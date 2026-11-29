# Makes the native (C++) app this PC's One TaskBar: stops the C# app, turns its logon task off, installs the native
# build and starts it with --replace (it hides the Windows taskbar itself). Switch-ToCSharp.ps1 undoes all of it.
$ErrorActionPreference = 'Stop'
$build = Join-Path (Split-Path -Parent $PSScriptRoot) 'out\OneTaskBarNative.exe'
$base = Join-Path $env:LOCALAPPDATA 'OneTaskBar'
$classic = Join-Path $base 'App\OneTaskBar.exe'
$native = Join-Path $base 'App\Native\OneTaskBarNative.exe'
$run = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Run'
if (-not (Test-Path -LiteralPath $build)) { throw 'Build the native app first (native\Build-Native.ps1).' }

# The native app changes the same data files from now on: keep a copy of them as the C# app left them.
$backup = Join-Path $base ('Data.before-native-' + (Get-Date -Format 'yyyyMMdd-HHmmss'))
New-Item -ItemType Directory -Path $backup | Out-Null
Get-ChildItem -LiteralPath (Join-Path $base 'Data') -File -Filter '*.json' | Copy-Item -Destination $backup
"data backup: $backup"

function Test-Classic { Get-CimInstance Win32_Process | Where-Object { $_.Name -in 'OneTaskBar.exe', 'OneTaskBar.Guard.exe' } }
if (Test-Classic) {
    cmd /c start '""' "$classic" --stop
    $deadline = (Get-Date).AddSeconds(25)
    while ((Test-Classic) -and (Get-Date) -lt $deadline) { Start-Sleep -Milliseconds 300 }
    if (Get-CimInstance Win32_Process | Where-Object { $_.Name -eq 'OneTaskBar.exe' -and $_.CommandLine -like '*--desktop*' }) {
        throw 'The C# app did not stop; nothing else was changed.'
    }
}
'C# app stopped'
Disable-ScheduledTask -TaskName 'OneTaskBar.Startup' | Out-Null
'logon task OneTaskBar.Startup disabled'

if (Get-Process OneTaskBarNative -ErrorAction SilentlyContinue) {
    & $build --stop
    Wait-Process -Name OneTaskBarNative -Timeout 8 -ErrorAction SilentlyContinue
}
New-Item -ItemType Directory -Path (Split-Path -Parent $native) -Force | Out-Null
Copy-Item -LiteralPath $build -Destination $native -Force
Set-ItemProperty -Path $run -Name 'OneTaskBarNative' -Value ('"' + $native + '" --replace')
cmd /c start '""' "$native" --replace
'native app installed and started with --replace'
