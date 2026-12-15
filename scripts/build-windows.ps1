# Build the native engine and WPF application for Windows.
# Copyright (C) 2026 muzsielod
# SPDX-License-Identifier: GPL-2.0-or-later

$ErrorActionPreference = "Stop"
$Root = Split-Path -Parent $PSScriptRoot
$BuildDir = Join-Path $Root "build"
$PublishDir = Join-Path $Root "publish"
$AppProject = Join-Path $Root "windows/FlickerCorrectionApp/FlickerCorrectionApp.csproj"

if (-not $env:VCPKG_ROOT) {
    throw "VCPKG_ROOT is not set. Install vcpkg and set VCPKG_ROOT to its directory."
}
if (-not (Get-Command cmake -ErrorAction SilentlyContinue)) {
    throw "CMake was not found. Install CMake 3.21 or newer."
}
if (-not (Get-Command dotnet -ErrorAction SilentlyContinue)) {
    throw ".NET SDK was not found. Install the .NET 8 SDK."
}

cmake -S $Root -B $BuildDir -DCMAKE_TOOLCHAIN_FILE="$env:VCPKG_ROOT/scripts/buildsystems/vcpkg.cmake" -DVCPKG_TARGET_TRIPLET=x64-windows
cmake --build $BuildDir --config Release --parallel
ctest --test-dir $BuildDir -C Release --output-on-failure

if (Test-Path $PublishDir) {
    Remove-Item $PublishDir -Recurse -Force
}
$EngineDir = Join-Path $PublishDir "engine"
New-Item -ItemType Directory -Path $EngineDir -Force | Out-Null

$EngineExe = Join-Path $BuildDir "Release/flicker-correct.exe"
if (-not (Test-Path $EngineExe)) {
    $EngineExe = Join-Path $BuildDir "flicker-correct.exe"
}
if (-not (Test-Path $EngineExe)) {
    throw "The flicker-correct executable was not produced."
}
Copy-Item $EngineExe $EngineDir

$VcpkgBin = Join-Path $BuildDir "vcpkg_installed/x64-windows/bin"
if (Test-Path $VcpkgBin) {
    Get-ChildItem $VcpkgBin -Filter "*.dll" | Copy-Item -Destination $EngineDir
}

dotnet publish $AppProject -c Release -r win-x64 --self-contained true -p:PublishSingleFile=false -o $PublishDir

Write-Host ""
Write-Host "Build complete: $PublishDir"
Write-Host "Run FlickerCorrection.exe from that folder."
