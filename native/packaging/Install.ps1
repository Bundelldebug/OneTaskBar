[CmdletBinding()]
param(
    [switch]$StagingOnly, [string]$Destination,
    [switch]$NoLaunch, [switch]$NoShortcut,
    [switch]$NoStartup, [switch]$EnableStartup, [switch]$PreserveStartup,
    [switch]$ConnectNotifications,
    # Remove an earlier C# installation after this one is in place (Remove-Classic.ps1).
    [switch]$RemoveClassic,
    # An unattended update: keep what the user had chosen for sign-in startup.
    [switch]$KeepStartupChoice
)
$ErrorActionPreference = 'Stop'
$source = $PSScriptRoot
$payload = Get-Content -LiteralPath (Join-Path $source 'payload.json') -Raw | ConvertFrom-Json
$sourcePrefix = [IO.Path]::GetFullPath($source).TrimEnd('\') + '\'
if ($payload.flavor -ne 'native-cpp' -or $payload.files.Count -lt 10) { throw 'Invalid native payload.' }
foreach ($entry in $payload.files) {
    $file = [IO.Path]::GetFullPath((Join-Path $source $entry.path))
    if (-not $file.StartsWith($sourcePrefix,[StringComparison]::OrdinalIgnoreCase)) { throw 'Invalid payload path.' }
    if (-not (Test-Path -LiteralPath $file -PathType Leaf) -or (Get-FileHash -LiteralPath $file).Hash -ne $entry.sha256) { throw ('Payload verification failed: ' + $entry.path) }
}
# Windows' own architecture, from the registry: a PowerShell started by an emulated x64 setup may be told AMD64 on ARM64.
$machine = (Get-ItemProperty -LiteralPath 'HKLM:\SYSTEM\CurrentControlSet\Control\Session Manager\Environment' -Name 'PROCESSOR_ARCHITECTURE').PROCESSOR_ARCHITECTURE
if ($payload.architecture -eq 'arm64' -and $machine -ne 'ARM64' -and -not $StagingOnly) {
    throw 'This setup is for Windows on Arm (ARM64) PCs. Use OneTaskBar-Setup.exe on this PC.'
}
$local = [Environment]::GetFolderPath('LocalApplicationData')
$base = Join-Path $local 'OneTaskBar'
$app = Join-Path $base 'App'
$target = Join-Path $app 'Native'
if ($StagingOnly) {
    if (-not $Destination) { throw 'StagingOnly requires Destination.' }
    $target = [IO.Path]::GetFullPath($Destination)
    if ($target.StartsWith(($base + '\'),[StringComparison]::OrdinalIgnoreCase)) { throw 'Staging must not write to the installed app or data.' }
} elseif ($Destination) { throw 'A custom destination is only supported for staging.' }
$executable = Join-Path $target 'OneTaskBarNative.exe'
$classicExecutable = Join-Path $app 'OneTaskBar.exe'
# Sign-in startup of an installed C# version, to carry over: its logon task or its Run value.
function Test-ClassicStartup {
    $task = Get-ScheduledTask -TaskName 'OneTaskBar.Startup' -ErrorAction SilentlyContinue
    if ($task) { return $task.State -ne 'Disabled' }
    $run = Get-ItemProperty -LiteralPath 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Run' -Name 'OneTaskBar' -ErrorAction SilentlyContinue
    return $null -ne $run
}
if ($KeepStartupChoice -and -not $StagingOnly -and -not $NoStartup) {
    $hadStartup = $null -ne (Get-ScheduledTask -TaskName 'OneTaskBar.Native' -ErrorAction SilentlyContinue)
    $wasInstalled = (Test-Path -LiteralPath (Join-Path $base 'Data\installation.json')) -or (Test-Path -LiteralPath $executable)
    $EnableStartup = [switch]($hadStartup -or (Test-ClassicStartup) -or -not $wasInstalled)
}
$wasRunning = $false
$backup = $null
function Stop-Installed([string]$path) {
    $processes = @(Get-Process -ErrorAction SilentlyContinue | Where-Object { $_.Path -eq $path })
    if ($processes.Count -eq 0) { return $false }
    & $path --stop
    foreach ($process in $processes) {
        if (-not $process.WaitForExit(15000)) { throw ('Close One TaskBar before installing: ' + $path) }
    }
    return $true
}
if (-not $StagingOnly) {
    if ([Environment]::OSVersion.Version.Build -lt $payload.minimumBuild -or -not [Environment]::Is64BitOperatingSystem) { throw ('64-bit Windows build ' + $payload.minimumBuild + ' or later is required.') }
    $backup = Join-Path $base ('Backups\native-' + (Get-Date -Format 'yyyyMMdd-HHmmss-fff'))
    New-Item -ItemType Directory -Path $backup -Force | Out-Null
    $data = Join-Path $base 'Data'
    if (Test-Path -LiteralPath $data) {
        Get-ChildItem -LiteralPath $data -Filter '*.json' -File | Copy-Item -Destination $backup
    }
    $classic = Join-Path $app 'OneTaskBar.exe'
    if (Test-Path -LiteralPath $classic) { $null = Stop-Installed $classic }
    if (Test-Path -LiteralPath $executable) {
        $wasRunning = Stop-Installed $executable
        Copy-Item -LiteralPath $executable -Destination (Join-Path $backup 'OneTaskBarNative.exe')
    }
}
try {
    New-Item -ItemType Directory -Path $target -Force | Out-Null
    foreach ($name in @($payload.files.path) + @('payload.json')) {
        $from = Join-Path $source $name
        $to = Join-Path $target $name
        if ([string]::Equals($from,$to,[StringComparison]::OrdinalIgnoreCase)) { continue }
        New-Item -ItemType Directory -Path (Split-Path -Parent $to) -Force | Out-Null
        Copy-Item -LiteralPath $from -Destination $to -Force
    }
    foreach ($entry in $payload.files) {
        if ((Get-FileHash -LiteralPath (Join-Path $target $entry.path)).Hash -ne $entry.sha256) { throw ('Installed file mismatch: ' + $entry.path) }
    }
} catch {
    if ($backup -and (Test-Path -LiteralPath (Join-Path $backup 'OneTaskBarNative.exe'))) {
        Copy-Item -LiteralPath (Join-Path $backup 'OneTaskBarNative.exe') -Destination $executable -Force
        if ($wasRunning) { Start-Process -FilePath $executable -ArgumentList '--replace' -WindowStyle Hidden }
    }
    throw
}
if ($StagingOnly) { Write-Output ('Verified native payload: ' + $target); return }

# Installation is an explicit user action. No startup, notification consent or elevated helper is enabled implicitly.
if (-not $PreserveStartup) {
    $existing = Get-ScheduledTask -TaskName 'OneTaskBar.Native' -ErrorAction SilentlyContinue
    if ($existing -and $existing.Actions.Execute -ne $executable) { throw 'A different program owns the OneTaskBar.Native startup task.' }
    if ($EnableStartup -and -not $NoStartup) {
        $user = [Security.Principal.WindowsIdentity]::GetCurrent().User.Value
        $action = New-ScheduledTaskAction -Execute $executable -Argument '--replace' -WorkingDirectory $target
        $trigger = New-ScheduledTaskTrigger -AtLogOn -User $user
        $principal = New-ScheduledTaskPrincipal -UserId $user -LogonType Interactive -RunLevel Limited
        $settings = New-ScheduledTaskSettingsSet -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries -StartWhenAvailable -ExecutionTimeLimit ([TimeSpan]::Zero)
        Register-ScheduledTask -TaskName 'OneTaskBar.Native' -Action $action -Trigger $trigger -Principal $principal -Settings $settings -Description 'One TaskBar native sign-in startup' -Force | Out-Null
    } elseif ($NoStartup -and $existing) {
        Unregister-ScheduledTask -TaskName 'OneTaskBar.Native' -Confirm:$false
    }
}
$classicTask = Get-ScheduledTask -TaskName 'OneTaskBar.Startup' -ErrorAction SilentlyContinue
if ($classicTask -and $classicTask.Actions.Execute -eq (Join-Path $app 'OneTaskBar.exe')) {
    Disable-ScheduledTask -TaskName 'OneTaskBar.Startup' | Out-Null
}
# The C# version must not start beside the native one at sign-in.
$runKey = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Run'
$classicRun = (Get-ItemProperty -LiteralPath $runKey -Name 'OneTaskBar' -ErrorAction SilentlyContinue).OneTaskBar
if ($classicRun -and $classicRun.IndexOf($classicExecutable,[StringComparison]::OrdinalIgnoreCase) -ge 0) {
    Remove-ItemProperty -LiteralPath $runKey -Name 'OneTaskBar'
}
# A failed removal does not undo the installation; it is reported at the end.
$classicLeft = $false
if ($RemoveClassic) {
    try { & (Join-Path $target 'Remove-Classic.ps1') } catch { Write-Output ('Removal of the earlier version: ' + $_.Exception.Message) }
    $classicLeft = Test-Path -LiteralPath $classicExecutable
}
if (-not $NoShortcut) {
    $shell = New-Object -ComObject WScript.Shell
    try {
        foreach ($folder in @([Environment]::GetFolderPath('Desktop'),[Environment]::GetFolderPath('Programs'))) {
            if (-not $folder -or -not (Test-Path -LiteralPath $folder)) { continue }
            # Earlier builds named the shortcut "One TaskBar Native".
            $before = Join-Path $folder 'One TaskBar Native.lnk'
            if ((Test-Path -LiteralPath $before) -and $shell.CreateShortcut($before).TargetPath -eq $executable) { Remove-Item -LiteralPath $before -Force }
            $path = Join-Path $folder 'One TaskBar.lnk'
            # A shortcut of the same name is replaced only when it starts One TaskBar.
            if ((Test-Path -LiteralPath $path) -and @($executable, $classicExecutable) -notcontains $shell.CreateShortcut($path).TargetPath) { continue }
            $link = $shell.CreateShortcut($path)
            $link.TargetPath = $executable
            $link.Arguments = '--replace'
            $link.WorkingDirectory = $target
            $link.IconLocation = $executable + ',0'
            $link.Save()
            [Runtime.InteropServices.Marshal]::FinalReleaseComObject($link) | Out-Null
        }
    } finally { [Runtime.InteropServices.Marshal]::FinalReleaseComObject($shell) | Out-Null }
}
$uninstallKey = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\OneTaskBarNative'
New-Item -Path $uninstallKey -Force | Out-Null
$powershell = Join-Path $env:WINDIR 'System32\WindowsPowerShell\v1.0\powershell.exe'
$uninstallCommand = '"' + $powershell + '" -NoProfile -ExecutionPolicy Bypass -File "' + (Join-Path $target 'Uninstall.ps1') + '"'
$values = @{ DisplayName='One TaskBar'; DisplayVersion=$payload.version; Publisher='OneTaskBar contributors'; InstallLocation=$target; DisplayIcon=$executable; UninstallString=$uninstallCommand; QuietUninstallString=($uninstallCommand + ' -Quiet') }
foreach ($name in $values.Keys) { New-ItemProperty -Path $uninstallKey -Name $name -Value $values[$name] -PropertyType String -Force | Out-Null }
if ($ConnectNotifications) {
    [xml]$identity = Get-Content -LiteralPath (Join-Path $target 'Package.appxmanifest') -Raw
    if ([Environment]::OSVersion.Version -lt [Version]$identity.Package.Dependencies.TargetDeviceFamily.MinVersion) {
        throw 'The app is installed. Connecting Windows notifications needs Windows 11, so that was left out.'
    }
    $sid = [Security.Principal.WindowsIdentity]::GetCurrent().User.Value
    $arguments = '-NoProfile -ExecutionPolicy Bypass -File "' + (Join-Path $target 'Register-Identity.ps1') + '" -OwnerSid "' + $sid + '"'
    $registration = Start-Process -FilePath $powershell -ArgumentList $arguments -Verb RunAs -WindowStyle Hidden -PassThru -Wait
    if ($registration.ExitCode -ne 0) { throw 'The app is installed, but Windows notification registration was not completed. See README.md.' }
}
# True once the app itself (not its guard) has been running for ten seconds; a version that cannot start never gets there.
function Test-Running([string]$path, [int]$seconds) {
    $until = (Get-Date).AddSeconds($seconds)
    while ((Get-Date) -lt $until) {
        $running = @(Get-CimInstance Win32_Process -Filter "Name='OneTaskBarNative.exe'" -ErrorAction SilentlyContinue | Where-Object {
            $_.ExecutablePath -eq $path -and $_.CommandLine -notlike '*--guard*' -and $_.CreationDate -lt (Get-Date).AddSeconds(-10) })
        if ($running.Count -gt 0) { return $true }
        Start-Sleep -Milliseconds 1000
    }
    return $false
}
if (-not $NoLaunch) {
    Start-Process -FilePath $executable -ArgumentList '--replace' -WindowStyle Hidden
    # An update of a running app that does not come up is taken back.
    $earlier = Join-Path $backup 'OneTaskBarNative.exe'
    if ($wasRunning -and (Test-Path -LiteralPath $earlier) -and -not (Test-Running $executable 45)) {
        try { $null = Stop-Installed $executable } catch { Write-Output $_.Exception.Message }
        Copy-Item -LiteralPath $earlier -Destination $executable -Force
        Start-Process -FilePath $executable -ArgumentList '--replace' -WindowStyle Hidden
        throw 'The new version did not start, so the earlier one is back. Your settings are unchanged.'
    }
}
Write-Output ('Installed ' + $payload.version + '; backup: ' + $backup)
if ($classicLeft) { throw 'The app is installed, but the earlier C# version was not removed. You can remove it later from the About page of the settings.' }
