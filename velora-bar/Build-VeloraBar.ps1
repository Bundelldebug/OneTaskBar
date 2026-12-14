[CmdletBinding()]
param(
    [switch]$Clean,
    [ValidateSet('Release','Debug')][string]$Configuration = 'Release',
    [ValidatePattern('^\d+\.\d+\.\d+$')][string]$Version = '1.0.0',
    [ValidatePattern('^[A-Z][0-9][A-Z][0-9]$')][string]$BuildCode = 'A1A1',
    [string]$BuildDirectory = '',
    [string]$OutputDirectory = ''
)
$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot
$build = if ($BuildDirectory) { [IO.Path]::GetFullPath($BuildDirectory) } else { Join-Path $root '.build' }
$out = if ($OutputDirectory) { [IO.Path]::GetFullPath($OutputDirectory) } else { Join-Path $root 'out' }
$local = Join-Path (Split-Path (Split-Path $root)) 'otb-toolchain\mingw64\bin'
if (Test-Path -LiteralPath (Join-Path $local 'g++.exe')) { $env:PATH = $local + ';' + $env:PATH }
foreach ($tool in 'g++','cmake','ninja') {
    if (-not (Get-Command $tool -ErrorAction SilentlyContinue)) { throw "$tool is not on PATH" }
}
if ($Clean -and (Test-Path -LiteralPath $build)) { Remove-Item -LiteralPath $build -Recurse -Force }
$rustManifest = Join-Path $root 'rust\otb_core\Cargo.toml'
if (Test-Path -LiteralPath $rustManifest) {
    & cargo +stable-x86_64-pc-windows-gnu build --release --manifest-path $rustManifest
    if ($LASTEXITCODE -ne 0) { throw 'Rust otb_core build failed' }
}
New-Item -ItemType Directory -Force $build, $out | Out-Null
& cmake -S $root -B $build -G Ninja "-DCMAKE_BUILD_TYPE=$Configuration" "-DCMAKE_CXX_COMPILER=g++" "-DCMAKE_RC_COMPILER=windres" "-DCMAKE_CXX_SCAN_FOR_MODULES=OFF" "-DOTB_VERSION=$Version" "-DOTB_BUILD_CODE=$BuildCode" | Out-Null
if ($LASTEXITCODE -ne 0) { throw 'CMake configure failed' }
& cmake --build $build
if ($LASTEXITCODE -ne 0) { throw 'Velora Bar build failed' }
Copy-Item (Join-Path $build 'VeloraBar.exe') $out -Force
Join-Path $out 'VeloraBar.exe'
