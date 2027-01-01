[CmdletBinding()]
param(
    [Parameter(Mandatory)][ValidatePattern('^\d+\.\d+\.\d+$')][string]$Version,
    [ValidatePattern('^[A-Z][0-9][A-Z][0-9]$')][string]$BuildCode = 'A1A3',
    [switch]$Beta,
    [ValidateSet('x64','arm64')][string]$Architecture = 'x64',
    # The oldest Windows build the setup accepts: Windows 10 version 2004.
    [int]$MinimumBuild = 19041,
    [string]$Executable = '',
    [string]$ExpectedSha256 = '',
    [Parameter(Mandatory)][string]$Output
)
# Builds the native exe, the portable zip, the setup program and their checksums into $Output, then checks that the
# setup holds exactly the listed files and the zip those of them that a portable copy uses. The ARM64 files have names of
# their own, so one release can hold both. The setup program itself stays x64 (.NET Framework 4) and runs under Windows'
# emulation; what it installs is native.
$ErrorActionPreference = 'Stop'
$native = Split-Path -Parent $PSScriptRoot
$root = Split-Path -Parent $native
$Output = [IO.Path]::GetFullPath($Output)
$release = Join-Path $Output 'release'
$payload = Join-Path $Output 'payload'
if (Test-Path -LiteralPath $Output) { throw 'Choose a new output directory.' }
New-Item -ItemType Directory -Path $release, (Join-Path $payload 'assets') -Force | Out-Null
$channel = if ($Beta) { 'beta' } else { 'stable' }
$arm = $Architecture -eq 'arm64'
# The machine field of a PE file: what the program really was built for.
function Get-Machine([string]$file) {
    $bytes = [IO.File]::ReadAllBytes($file)
    switch ([BitConverter]::ToUInt16($bytes, [BitConverter]::ToInt32($bytes, 0x3C) + 4)) { 0x8664 { 'x64' } 0xAA64 { 'arm64' } default { 'unknown' } }
}
if ($Executable) {
    $exe = (Resolve-Path -LiteralPath $Executable).Path
    if (-not $ExpectedSha256 -or (Get-FileHash -LiteralPath $exe).Hash -ne $ExpectedSha256) { throw 'Reused executable must match the explicitly verified SHA256' }
    if ([Diagnostics.FileVersionInfo]::GetVersionInfo($exe).ProductVersion -ne "$Version $BuildCode") { throw 'Verified executable version does not match this package' }
} else {
    $built = Join-Path $native ('out\package-' + $channel + $(if ($arm) { '-arm64' }))
    & (Join-Path $native 'Build-Native.ps1') -Version $Version -BuildCode $BuildCode -Beta:$Beta -Architecture $Architecture -OutputDirectory $built `
        -BuildDirectory (Join-Path $native ('.build/package-' + $channel + $(if ($arm) { '-arm64' }))) | Out-Null
    $exe = Join-Path $built 'OneTaskBarNative.exe'
}
if ((Get-Machine $exe) -ne $Architecture) { throw "The executable is not built for $Architecture" }
$product = $Version + ' ' + $BuildCode + $(if ($Beta) { ' Beta' } else { '' })

$sources = [ordered]@{
    'OneTaskBarNative.exe'    = $exe
    'Uninstall.ps1'           = Join-Path $PSScriptRoot 'Uninstall.ps1'
    'Uninstall.cmd'           = Join-Path $PSScriptRoot 'Uninstall.cmd'
    'Register-Identity.ps1'   = Join-Path $PSScriptRoot 'Register-Identity.ps1'
    'Remove-Classic.ps1'      = Join-Path $PSScriptRoot 'Remove-Classic.ps1'
    'IdentityPackage.ps1'     = Join-Path $native 'tools\IdentityPackage.ps1'
    'Package.appxmanifest'    = Join-Path $root 'Package.appxmanifest'
    'README.md'               = Join-Path $PSScriptRoot 'README.md'
    'LICENSE'                 = Join-Path $root 'LICENSE'
    'THIRD_PARTY_NOTICES.txt' = Join-Path $root 'THIRD_PARTY_NOTICES.txt'
    'assets/OneTaskBar.ico'          = Join-Path $root 'assets\OneTaskBar.ico'
    'assets/StoreLogo.png'           = Join-Path $root 'assets\StoreLogo.png'
    'assets/Square150x150Logo.png'   = Join-Path $root 'assets\Square150x150Logo.png'
    'assets/Square44x44Logo.png'     = Join-Path $root 'assets\Square44x44Logo.png'
}
$files = foreach ($name in $sources.Keys) {
    $source = $sources[$name]
    if (-not (Test-Path -LiteralPath $source -PathType Leaf)) { $source = Join-Path $root ('dist\' + $name.Replace('/', '\')) }
    $target = Join-Path $payload $name
    # Windows PowerShell 5.1 reads a script without a byte order mark as ANSI.
    if ($name -like '*.ps1') {
        [IO.File]::WriteAllText($target, [IO.File]::ReadAllText($source), (New-Object Text.UTF8Encoding $true))
    } elseif ($arm -and $name -eq 'Package.appxmanifest') {
        # The identity package holds no program of its own. Neutral lets it take the place of an x64 registration made
        # by an emulated installation and stand for the ARM64 program.
        $text = [IO.File]::ReadAllText($source)
        $neutral = $text.Replace('ProcessorArchitecture="x64"', 'ProcessorArchitecture="neutral"')
        if ($neutral -eq $text) { throw 'The package manifest names no x64 architecture to replace' }
        [IO.File]::WriteAllText($target, $neutral, (New-Object Text.UTF8Encoding $false))
    } else {
        Copy-Item -LiteralPath $source -Destination $target
    }
    [ordered]@{ path = $name; sha256 = (Get-FileHash -LiteralPath $target).Hash }
}
$description = [ordered]@{ flavor = 'native-cpp'; version = $product; architecture = $Architecture; minimumBuild = $MinimumBuild; files = @($files) } | ConvertTo-Json -Depth 4
[IO.File]::WriteAllText((Join-Path $payload 'payload.json'), $description, (New-Object Text.UTF8Encoding $false))
$names = @($sources.Keys) + 'payload.json'
# The portable copy is only started, never installed or connected to Windows' notifications: it gets none of the scripts.
$portable = @($sources.Keys | Where-Object { $_ -notmatch '\.(ps1|cmd|appxmanifest)$' })

Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem
$zip = Join-Path $release "OneTaskBar-Portable-$Architecture.zip"
$embedded = Join-Path $Output 'embedded.zip'
foreach ($each in @(@($zip, $portable), @($embedded, $names))) {
    $archive = [IO.Compression.ZipFile]::Open($each[0], [IO.Compression.ZipArchiveMode]::Create)
    try {
        foreach ($name in $each[1]) {
            [IO.Compression.ZipFileExtensions]::CreateEntryFromFile($archive, (Join-Path $payload $name), $name, [IO.Compression.CompressionLevel]::Optimal) | Out-Null
        }
    } finally { $archive.Dispose() }
}

$info = Join-Path $Output 'AssemblyInfo.cs'
[IO.File]::WriteAllText($info, @"
using System.Reflection;
[assembly: AssemblyTitle("One TaskBar")]
[assembly: AssemblyProduct("One TaskBar")]
[assembly: AssemblyCompany("OneTaskBar contributors")]
[assembly: AssemblyCopyright("Copyright 2026 OneTaskBar contributors. GNU GPL 3.0.")]
[assembly: AssemblyVersion("$Version.0")]
[assembly: AssemblyFileVersion("$Version.0")]
[assembly: AssemblyInformationalVersion("$product")]
"@, (New-Object Text.UTF8Encoding $true))
$compiler = Join-Path $env:WINDIR 'Microsoft.NET\Framework64\v4.0.30319\csc.exe'
$setup = Join-Path $release $(if ($arm) { 'OneTaskBar-Setup-arm64.exe' } else { 'OneTaskBar-Setup.exe' })
& $compiler /nologo /target:winexe /platform:x64 /optimize+ /codepage:65001 /define:NATIVE_APP `
    /reference:System.dll /reference:System.Core.dll /reference:System.Drawing.dll /reference:System.Windows.Forms.dll `
    /reference:System.IO.Compression.dll /reference:System.IO.Compression.FileSystem.dll /reference:System.Xml.dll `
    /reference:System.Management.dll /reference:System.Web.Extensions.dll `
    "/win32manifest:$root\OneTaskBar.manifest" "/win32icon:$root\assets\OneTaskBar.ico" `
    "/resource:$embedded,OneTaskBar.Payload.zip" "/out:$setup" (Join-Path $root 'tools\Setup.cs') (Join-Path $root 'tools\SetupInstall.cs') $info
if ($LASTEXITCODE -ne 0) { throw 'Installer compilation failed' }

$lines = foreach ($file in $setup, $zip) { (Get-FileHash -LiteralPath $file).Hash.ToLowerInvariant() + '  ' + (Split-Path -Leaf $file) }
[IO.File]::WriteAllLines((Join-Path $release $(if ($arm) { 'SHA256SUMS-arm64.txt' } else { 'SHA256SUMS.txt' })), [string[]]$lines, [Text.Encoding]::ASCII)

# The setup's own extraction must give exactly the payload that was listed.
$extracted = Join-Path $Output 'verified'
$verify = Start-Process -FilePath $setup -ArgumentList @('--verify-payload', ('"' + $extracted + '"')) -PassThru -WindowStyle Hidden
if (-not $verify.WaitForExit(60000)) { throw 'Setup verification timed out' }
if ($verify.ExitCode -ne 0) { throw 'Setup verification failed' }
$staged = @(Get-ChildItem -LiteralPath $extracted -Recurse -File)
if ($staged.Count -ne $names.Count) { throw ('Unexpected staged file count: ' + $staged.Count) }
foreach ($name in $names) {
    if ((Get-FileHash -LiteralPath (Join-Path $extracted $name)).Hash -ne (Get-FileHash -LiteralPath (Join-Path $payload $name)).Hash) { throw ('Staged file mismatch: ' + $name) }
}
# So must the zip, with the files a portable copy uses.
$unzipped = Join-Path $Output 'portable'
[IO.Compression.ZipFile]::ExtractToDirectory($zip, $unzipped)
if (@(Get-ChildItem -LiteralPath $unzipped -Recurse -File).Count -ne $portable.Count) { throw 'Unexpected file count in the portable zip' }
foreach ($name in $portable) {
    if ((Get-FileHash -LiteralPath (Join-Path $unzipped $name)).Hash -ne (Get-FileHash -LiteralPath (Join-Path $payload $name)).Hash) { throw ('Portable file mismatch: ' + $name) }
}
$report = [ordered]@{
    passed = $true; product = $product; architecture = $Architecture; minimumBuild = $MinimumBuild; files = $names.Count; portableFiles = $portable.Count
    exeSha256 = (Get-FileHash -LiteralPath $exe).Hash
    setupSha256 = (Get-FileHash -LiteralPath $setup).Hash
    zipSha256 = (Get-FileHash -LiteralPath $zip).Hash
    setupVersion = [Diagnostics.FileVersionInfo]::GetVersionInfo($setup).ProductVersion
    exeVersion = [Diagnostics.FileVersionInfo]::GetVersionInfo($exe).ProductVersion
    signature = (Get-AuthenticodeSignature -LiteralPath $setup).Status.ToString()
}
$report | ConvertTo-Json | Set-Content -LiteralPath (Join-Path $Output 'verification.json') -Encoding UTF8
$report | ConvertTo-Json
