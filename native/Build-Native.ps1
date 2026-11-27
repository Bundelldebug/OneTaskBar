[CmdletBinding()]
param([switch]$Clean,[ValidateSet('Release','Debug')][string]$Configuration='Release')
# Builds the C++ One TaskBar into native/out/OneTaskBarNative.exe with the MinGW-w64 toolchain on PATH.
$ErrorActionPreference='Stop'
$root=$PSScriptRoot
$build=Join-Path $root '.build'
$out=Join-Path $root 'out'
foreach($tool in 'g++','cmake','ninja'){if(-not(Get-Command $tool -ErrorAction SilentlyContinue)){throw "$tool is not on PATH (MinGW-w64 WinLibs provides all three)"}}
if($Clean -and (Test-Path $build)){Remove-Item $build -Recurse -Force}
New-Item -ItemType Directory -Force $build,$out|Out-Null
& cmake -S $root -B $build -G Ninja "-DCMAKE_BUILD_TYPE=$Configuration" "-DCMAKE_CXX_COMPILER=g++" "-DCMAKE_RC_COMPILER=windres" "-DCMAKE_CXX_SCAN_FOR_MODULES=OFF"|Out-Null
if($LASTEXITCODE -ne 0){throw 'CMake configure failed'}
& cmake --build $build
if($LASTEXITCODE -ne 0){throw 'Native build failed'}
Copy-Item (Join-Path $build 'OneTaskBarNative.exe') $out -Force
Join-Path $out 'OneTaskBarNative.exe'
