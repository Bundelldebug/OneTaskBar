[CmdletBinding()]
param(
    [string]$Version = '1.0.0',
    [string]$Output = ''
)
# Stages Velora Bar for Microsoft Store MSIX submission (using MakeAppx.exe when Windows SDK is installed)
# and builds a clean portable archive with SHA256SUMS.txt.
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
if (-not $Output) { $Output = Join-Path $root ('out\VeloraBar-Store-' + $Version) }
$stage = Join-Path $Output 'msix-stage'
New-Item -ItemType Directory -Force $stage, (Join-Path $stage 'assets') | Out-Null

$exe = Join-Path $root 'out\VeloraBar.exe'
if (-not (Test-Path -LiteralPath $exe)) {
    $exe = & (Join-Path $root 'Build-VeloraBar.ps1') -Version $Version
}

Copy-Item -Force $exe (Join-Path $stage 'VeloraBar.exe')
Copy-Item -Force (Join-Path $PSScriptRoot 'Package.appxmanifest') (Join-Path $stage 'AppxManifest.xml')
Copy-Item -Force (Join-Path $root 'assets\*') (Join-Path $stage 'assets\')

Add-Type -AssemblyName System.IO.Compression.FileSystem
$zip = Join-Path $Output "VeloraBar-$Version-x64-Portable.zip"
if (Test-Path -LiteralPath $zip) { Remove-Item -Force $zip }
[System.IO.Compression.ZipFile]::CreateFromDirectory($stage, $zip)

# Build unsigned .msix when Windows SDK MakeAppx.exe is present (Store signs automatically on submission)
$makeAppx = Get-ChildItem 'C:\Program Files (x86)\Windows Kits\10\bin' -Recurse -Filter 'MakeAppx.exe' -ErrorAction SilentlyContinue |
    Where-Object { $_.FullName -like '*\x64\MakeAppx.exe' } | Sort-Object FullName -Descending | Select-Object -First 1
$msix = Join-Path $Output "VeloraBar-$Version-x64.msix"
if ($makeAppx) {
    & $makeAppx.FullName pack /d $stage /p $msix /o | Out-Null
    Write-Host "Built MSIX: $msix"
} else {
    Write-Host "MakeAppx.exe not found; staged MSIX layout at $stage"
}

$sums = foreach ($f in @($zip, $msix) | Where-Object { Test-Path -LiteralPath $_ }) {
    (Get-FileHash -LiteralPath $f).Hash.ToLowerInvariant() + '  ' + (Split-Path -Leaf $f)
}
Set-Content -LiteralPath (Join-Path $Output 'SHA256SUMS.txt') -Value $sums -Encoding ASCII
Write-Host "Packaged Velora Bar $Version -> $Output"
