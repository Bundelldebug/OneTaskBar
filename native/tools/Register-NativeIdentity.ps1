[CmdletBinding()]
param([string]$Exe, [string]$Result)
# Gives the native One TaskBar the app's Windows identity (OneTaskBar.Desktop) so it can read Windows notifications:
# copies the native exe to <installed app>\Native\OneTaskBarNative.exe and registers the identity package again from
# the repository's Package.appxmanifest (which lists the "Native" application) at the same external location, with a
# higher version so the existing registration, its data and the notification consent are kept. The package is built
# with the Windows packaging API the same way the C# app builds it (IdentityPackage.Build).
# When the C# app holds the package, the update waits until it closes (DeferRegistrationWhenPackagesAreInUse).
$ErrorActionPreference = 'Stop'
$root = Split-Path (Split-Path $PSScriptRoot -Parent) -Parent
$installed = Join-Path ([Environment]::GetFolderPath('LocalApplicationData')) 'OneTaskBar\App'
if (-not (Test-Path -LiteralPath (Join-Path $installed 'OneTaskBar.exe'))) { throw 'One TaskBar is not installed.' }
if (-not $Exe) { $Exe = Join-Path $root 'native\out\OneTaskBarNative.exe' }
$target = Join-Path $installed 'Native'
New-Item -ItemType Directory -Force $target | Out-Null
Copy-Item -LiteralPath $Exe -Destination (Join-Path $target 'OneTaskBarNative.exe') -Force

# The version: above the registered one (same external location: an in-place update keeps data and consent).
$manifestText = Get-Content -LiteralPath (Join-Path $root 'Package.appxmanifest') -Raw
[xml]$manifest = $manifestText
$floor = [Version]$manifest.Package.Identity.Version
$registered = Get-AppxPackage -Name 'OneTaskBar.Desktop' -ErrorAction SilentlyContinue | Sort-Object { [Version]$_.Version } -Descending | Select-Object -First 1
$version = $floor
if ($registered) {
    $current = [Version]$registered.Version
    if ($current -ge $version) { $version = New-Object Version $current.Major, $current.Minor, $current.Build, ($current.Revision + 1) }
}
$manifest.Package.Identity.Version = $version.ToString()
$work = Join-Path $env:TEMP ('onetaskbar-identity-' + [Guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Force $work | Out-Null
$manifestFile = Join-Path $work 'AppxManifest.xml'
[IO.File]::WriteAllText($manifestFile, $manifest.OuterXml, (New-Object Text.UTF8Encoding $false))

. (Join-Path $PSScriptRoot 'IdentityPackage.ps1')
$package = [NativeIdentityPackage]::Build($manifestFile, (Join-Path $installed 'assets'), $work)
# The external location exactly as registered (with its trailing backslash), or Windows sees a move. Windows refuses an
# unsigned package with an executable from a normal token (0x80073D2B); run this as administrator for the same user, as
# the C# app does (NotificationIdentity.RegisterHelper).
Add-AppxPackage -Path $package -ExternalLocation ($installed + [IO.Path]::DirectorySeparatorChar) -AllowUnsigned -DeferRegistrationWhenPackagesAreInUse
$after = Get-AppxPackage -Name 'OneTaskBar.Desktop' | Sort-Object { [Version]$_.Version } -Descending | Select-Object -First 1
$summary = [pscustomobject]@{
    Requested = $version.ToString()
    Registered = $after.Version
    Deferred = ([Version]$after.Version -lt $version)
    NativeAppId = $after.PackageFamilyName + '!Native'
    Exe = Join-Path $target 'OneTaskBarNative.exe'
}
$summary
if ($Result) { $summary | ConvertTo-Json | Set-Content -LiteralPath $Result -Encoding utf8 }
Remove-Item -LiteralPath $work -Recurse -Force -ErrorAction SilentlyContinue
