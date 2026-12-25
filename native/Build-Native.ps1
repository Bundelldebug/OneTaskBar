[CmdletBinding()]
param(
    [switch]$Clean,
    [ValidateSet('Release','Debug')][string]$Configuration = 'Release',
    [ValidatePattern('^\d+\.\d+\.\d+$')][string]$Version = '10.0.0',
    [ValidatePattern('^[A-Z][0-9][A-Z][0-9]$')][string]$BuildCode = 'A1B4',
    [switch]$Beta,
    [string]$BuildDirectory = '',
    [string]$OutputDirectory = ''
)
# Builds the C++ One TaskBar into native/out/OneTaskBarNative.exe with the MinGW-w64 toolchain on PATH.
$ErrorActionPreference='Stop'
$root=$PSScriptRoot
$build = if ($BuildDirectory) { [IO.Path]::GetFullPath($BuildDirectory) } else { Join-Path $root '.build' }
$out = if ($OutputDirectory) { [IO.Path]::GetFullPath($OutputDirectory) } else { Join-Path $root 'out' }
foreach ($target in $build, $out) {
    if (-not $target.StartsWith($root + '\', [StringComparison]::OrdinalIgnoreCase)) {
        throw 'Build and output directories must stay inside native/'
    }
}
# A toolchain unpacked beside the checkout (..\..\otb-toolchain, a path without spaces: ld cannot take one) is used
# when present.
$local = Join-Path (Split-Path (Split-Path $root)) 'otb-toolchain\mingw64\bin'
if (Test-Path -LiteralPath (Join-Path $local 'g++.exe')) { $env:PATH = $local + ';' + $env:PATH }
foreach($tool in 'g++','cmake','ninja'){if(-not(Get-Command $tool -ErrorAction SilentlyContinue)){throw "$tool is not on PATH (MinGW-w64 WinLibs provides all three)"}}
if($Clean -and (Test-Path -LiteralPath $build)){Remove-Item -LiteralPath $build -Recurse -Force}
$rustManifest = Join-Path $root 'rust\otb_core\Cargo.toml'
if (Test-Path -LiteralPath $rustManifest) {
    if (-not (Get-Command cargo -ErrorAction SilentlyContinue)) { throw 'cargo is not on PATH (required for native/rust/otb_core)' }
    & cargo +stable-x86_64-pc-windows-gnu build --release --manifest-path $rustManifest
    if ($LASTEXITCODE -ne 0) { throw 'Rust otb_core build failed' }
}
New-Item -ItemType Directory -Force $build,$out|Out-Null
& cmake -S $root -B $build -G Ninja "-DCMAKE_BUILD_TYPE=$Configuration" "-DCMAKE_CXX_COMPILER=g++" "-DCMAKE_RC_COMPILER=windres" "-DCMAKE_CXX_SCAN_FOR_MODULES=OFF" "-DOTB_VERSION=$Version" "-DOTB_BUILD_CODE=$BuildCode" "-DOTB_BETA=$(if ($Beta) { 'ON' } else { 'OFF' })"|Out-Null
if($LASTEXITCODE -ne 0){throw 'CMake configure failed'}
& cmake --build $build
if($LASTEXITCODE -ne 0){throw 'Native build failed'}
Copy-Item (Join-Path $build 'OneTaskBarNative.exe') $out -Force
Join-Path $out 'OneTaskBarNative.exe'
