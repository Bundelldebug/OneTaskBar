[CmdletBinding()]
param(
    [switch]$Clean,
    [ValidateSet('Release','Debug')][string]$Configuration = 'Release',
    [ValidatePattern('^\d+\.\d+\.\d+$')][string]$Version = '10.0.1',
    [ValidatePattern('^[A-Z][0-9][A-Z][0-9]$')][string]$BuildCode = 'A1A4',
    [switch]$Beta,
    [ValidateSet('x64','arm64')][string]$Architecture = 'x64',
    [string]$BuildDirectory = '',
    [string]$OutputDirectory = ''
)
# Builds the C++ One TaskBar into native/out/OneTaskBarNative.exe with the MinGW-w64 toolchain on PATH.
# -Architecture arm64 cross-compiles it for Windows on Arm into native/out/arm64 with llvm-mingw (GCC has no such target here).
$ErrorActionPreference='Stop'
$root=$PSScriptRoot
$build = if ($BuildDirectory) { [IO.Path]::GetFullPath($BuildDirectory) } else { Join-Path $root $(if ($Architecture -eq 'arm64') { '.build\arm64' } else { '.build' }) }
$out = if ($OutputDirectory) { [IO.Path]::GetFullPath($OutputDirectory) } else { Join-Path $root $(if ($Architecture -eq 'arm64') { 'out\arm64' } else { 'out' }) }
foreach ($target in $build, $out) {
    if (-not $target.StartsWith($root + '\', [StringComparison]::OrdinalIgnoreCase)) {
        throw 'Build and output directories must stay inside native/'
    }
}
# A toolchain unpacked beside the checkout (..\..\otb-toolchain, a path without spaces: ld cannot take one) is used
# when present.
$local = Join-Path (Split-Path (Split-Path $root)) 'otb-toolchain\mingw64\bin'
if (Test-Path -LiteralPath (Join-Path $local 'g++.exe')) { $env:PATH = $local + ';' + $env:PATH }
$cxx = 'g++'
$windres = 'windres'
$rustTarget = ''
if ($Architecture -eq 'arm64') {
    $llvm = Get-ChildItem -Path (Join-Path (Split-Path (Split-Path $root)) 'otb-toolchain\llvm-mingw-*\bin') -Directory -ErrorAction SilentlyContinue |
        Sort-Object FullName | Select-Object -Last 1
    # After the MinGW folder: llvm-mingw has a g++ of its own, which the x64 build must not pick up.
    if ($llvm) { $env:PATH = $env:PATH + ';' + $llvm.FullName }
    $cxx = 'aarch64-w64-mingw32-g++'
    $windres = 'aarch64-w64-mingw32-windres'
    $rustTarget = 'aarch64-pc-windows-gnullvm'
}
foreach($tool in $cxx,$windres,'cmake','ninja'){if(-not(Get-Command $tool -ErrorAction SilentlyContinue)){throw "$tool is not on PATH (MinGW-w64 WinLibs provides the x64 tools, cmake and ninja; llvm-mingw the ARM64 ones)"}}
if($Clean -and (Test-Path -LiteralPath $build)){Remove-Item -LiteralPath $build -Recurse -Force}
$rustManifest = Join-Path $root 'rust\otb_core\Cargo.toml'
if (Test-Path -LiteralPath $rustManifest) {
    if (-not (Get-Command cargo -ErrorAction SilentlyContinue)) { throw 'cargo is not on PATH (required for native/rust/otb_core)' }
    $cargo = @('+stable-x86_64-pc-windows-gnu', 'build', '--release', '--manifest-path', $rustManifest)
    if ($rustTarget) { $cargo += @('--target', $rustTarget) }
    & cargo @cargo
    if ($LASTEXITCODE -ne 0) { throw 'Rust otb_core build failed' }
}
New-Item -ItemType Directory -Force $build,$out|Out-Null
& cmake -S $root -B $build -G Ninja "-DCMAKE_BUILD_TYPE=$Configuration" "-DCMAKE_CXX_COMPILER=$cxx" "-DCMAKE_RC_COMPILER=$windres" "-DOTB_ARCHITECTURE=$Architecture" "-DCMAKE_CXX_SCAN_FOR_MODULES=OFF" "-DOTB_VERSION=$Version" "-DOTB_BUILD_CODE=$BuildCode" "-DOTB_BETA=$(if ($Beta) { 'ON' } else { 'OFF' })"|Out-Null
if($LASTEXITCODE -ne 0){throw 'CMake configure failed'}
& cmake --build $build
if($LASTEXITCODE -ne 0){throw 'Native build failed'}
Copy-Item (Join-Path $build 'OneTaskBarNative.exe') $out -Force
Join-Path $out 'OneTaskBarNative.exe'
