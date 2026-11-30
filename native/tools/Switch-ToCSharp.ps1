# Gives this PC back to the C# One TaskBar: stops the native app (which restores the Windows taskbar), removes its
# logon entry and starts the C# logon task again. The data files are shared and stay as they are.
$ErrorActionPreference = 'Stop'
$native = Join-Path $env:LOCALAPPDATA 'OneTaskBar\App\Native\OneTaskBarNative.exe'
$run = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Run'
if (Test-Path -LiteralPath $native) {
    & $native --stop
    Wait-Process -Name OneTaskBarNative -Timeout 8 -ErrorAction SilentlyContinue
    if (Get-Process OneTaskBarNative -ErrorAction SilentlyContinue) { throw 'The native app did not stop; nothing else was changed.' }
    # Nothing to do after a clean stop; gives the taskbar back if the app had died with it hidden.
    & $native --restore
}
Unregister-ScheduledTask -TaskName 'OneTaskBar.Native' -Confirm:$false -ErrorAction SilentlyContinue
# The Run value earlier switches wrote.
Remove-ItemProperty -Path $run -Name 'OneTaskBarNative' -ErrorAction SilentlyContinue
Enable-ScheduledTask -TaskName 'OneTaskBar.Startup' | Out-Null
Start-ScheduledTask -TaskName 'OneTaskBar.Startup'
'C# app started; its logon task is enabled again'
