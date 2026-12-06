[CmdletBinding()]
param([Parameter(Mandatory)][string]$OwnerSid, [switch]$Now)
# Gives the installed native app One TaskBar's Windows identity (OneTaskBar.Desktop) so it can read Windows
# notifications. Run elevated, as the same Windows account that installed the app; the installer asks for it only when
# the user ticks the notification option. An existing registration keeps its data and notification consent.
$ErrorActionPreference = 'Stop'
if ([Security.Principal.WindowsIdentity]::GetCurrent().User.Value -ne $OwnerSid) {
    throw 'Approve the prompt with the same Windows account that installed One TaskBar.'
}
$app = Join-Path ([Environment]::GetFolderPath('LocalApplicationData')) 'OneTaskBar\App'
$native = Join-Path $app 'Native'
if (-not (Test-Path -LiteralPath (Join-Path $native 'OneTaskBarNative.exe'))) { throw 'Install One TaskBar first.' }

[xml]$manifest = Get-Content -LiteralPath (Join-Path $PSScriptRoot 'Package.appxmanifest') -Raw
# Without the classic app on this PC, the identity lists the native app only.
if (-not (Test-Path -LiteralPath (Join-Path $app 'OneTaskBar.exe'))) {
    foreach ($entry in @($manifest.Package.Applications.Application)) {
        if ($entry.Id -eq 'OneTaskBar') { [void]$manifest.Package.Applications.RemoveChild($entry) }
    }
}
$version = [Version]$manifest.Package.Identity.Version
$registered = Get-AppxPackage -Name 'OneTaskBar.Desktop' -ErrorAction SilentlyContinue |
    Sort-Object { [Version]$_.Version } -Descending | Select-Object -First 1
if ($registered -and [Version]$registered.Version -ge $version) {
    $current = [Version]$registered.Version
    $version = New-Object Version $current.Major, $current.Minor, $current.Build, ($current.Revision + 1)
}
$manifest.Package.Identity.Version = $version.ToString()
$work = Join-Path $env:TEMP ('onetaskbar-identity-' + [Guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $work | Out-Null
try {
    $file = Join-Path $work 'AppxManifest.xml'
    [IO.File]::WriteAllText($file, $manifest.OuterXml, (New-Object Text.UTF8Encoding $false))
    . (Join-Path $PSScriptRoot 'IdentityPackage.ps1')
    $package = [NativeIdentityPackage]::Build($file, (Join-Path $PSScriptRoot 'assets'), $work)
    $location = $app + [IO.Path]::DirectorySeparatorChar
    if ($Now) {
        # From the app's own button (issue 35): the app restarts right after this and must find the new registration, so it
        # is applied now instead of waiting until nothing uses the old one.
        Add-AppxPackage -Path $package -ExternalLocation $location -AllowUnsigned -ForceApplicationShutdown
    } else {
        Add-AppxPackage -Path $package -ExternalLocation $location -AllowUnsigned -DeferRegistrationWhenPackagesAreInUse
    }
} finally {
    Remove-Item -LiteralPath $work -Recurse -Force -ErrorAction SilentlyContinue
}
if ($Now) {
    $active = Get-AppxPackage -Name 'OneTaskBar.Desktop' -ErrorAction SilentlyContinue | Sort-Object { [Version]$_.Version } -Descending | Select-Object -First 1
    if (-not $active -or [Version]$active.Version -lt $version) { exit 3 }
}
