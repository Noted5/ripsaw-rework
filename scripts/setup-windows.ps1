# setup-windows.ps1: builds Ripsaw rework on a Windows x64 PC and runs the tests.
#   powershell -ExecutionPolicy Bypass -File scripts\setup-windows.ps1
# Needs: Git for Windows and CMake. Everything else is downloaded into the build folder (default
# %USERPROFILE%\Code\ripsaw-build) and checked against a fixed SHA-256. No admin rights, no system
# changes: delete that folder to undo it all. The card is not touched.
param([string]$Build = "$env:USERPROFILE\Code\ripsaw-build")
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path "$PSScriptRoot\..").Path
if ($Build -match '\s') { throw "the build folder can't contain spaces: $Build (use -Build C:\ripsaw-build)" }
$b = $Build -replace '\\', '/'

function Invoke-Checked([string]$what, [scriptblock]$cmd) {
    & $cmd
    if ($LASTEXITCODE -ne 0) { throw "$what failed (exit code $LASTEXITCODE)" }
}
function Get-Pinned([string]$url, [string]$file, [string]$sha) {
    if (-not (Test-Path $file)) { Invoke-Checked "download of $url" { curl.exe -fsSL -o $file $url } }
    $got = (Get-FileHash $file -Algorithm SHA256).Hash
    if ($got -ne $sha) { throw "$file is not the expected file (SHA-256 $got)" }
}
foreach ($d in 'dl', 'tools', 'libusb', 'libusb\lib', 'libusb\pc') { New-Item -ItemType Directory -Force "$Build\$d" | Out-Null }

Write-Host '== compiler (w64devkit 2.12.1) and libusb 1.0.30'
$tar = "$env:SystemRoot\System32\tar.exe"
Get-Pinned 'https://github.com/skeeto/w64devkit/releases/download/v2.12.1/w64devkit-x64-2.12.1.7z.exe' "$Build\dl\w64devkit.7z.exe" `
    '4b83a2d99084cd47a63d7845cfcf6cb21423a2b941ef59f7b17d152d82e3333a'
Get-Pinned 'https://github.com/libusb/libusb/releases/download/v1.0.30/libusb-1.0.30.7z' "$Build\dl\libusb-1.0.30.7z" `
    '7fb1dfec805b97983763d7d0ae244320da12add1003d4249c96cc4d586398c79'
if (-not (Test-Path "$Build\tools\w64devkit\bin\gcc.exe")) { Invoke-Checked 'unpacking the compiler' { & $tar -xf "$Build\dl\w64devkit.7z.exe" -C "$Build\tools" } }
if (-not (Test-Path "$Build\libusb\MinGW64\static\libusb-1.0.a")) { Invoke-Checked 'unpacking libusb' { & $tar -xf "$Build\dl\libusb-1.0.30.7z" -C "$Build\libusb" } }
Copy-Item "$Build\libusb\MinGW64\static\libusb-1.0.a" "$Build\libusb\lib\" -Force
[IO.File]::WriteAllText("$Build\libusb\pc\libusb-1.0.pc",
    "Name: libusb-1.0`nDescription: libusb`nVersion: 1.0.30`nCflags: -I$b/libusb/include`nLibs: -L$b/libusb/lib -lusb-1.0`n")

Write-Host '== OBS 33.0.1 headers and SIMDe 0.8.2 headers'
if (-not (Test-Path "$Build\obs-studio\frontend-api\obs-frontend-api.h")) {
    if (-not (Test-Path "$Build\obs-studio")) {
        Invoke-Checked 'download of the OBS headers' { git -c advice.detachedHead=false clone -q --depth 1 --branch 33.0.1 --filter=blob:none --sparse https://github.com/obsproject/obs-studio.git "$Build\obs-studio" }
    }
    Invoke-Checked 'checkout of the OBS headers' { git -C "$Build\obs-studio" sparse-checkout set libobs frontend/api }
    New-Item -ItemType Directory -Force "$Build\obs-studio\frontend-api" | Out-Null
    Copy-Item "$Build\obs-studio\frontend\api\obs-frontend-api.h" "$Build\obs-studio\frontend-api\"
}
if ((git -C "$Build\obs-studio" rev-parse HEAD) -ne '65c320b46e1af5c7a555161aea6182cdf7a8c524') { throw 'the OBS headers are not the expected version' }
if (-not (Test-Path "$Build\simde\simde")) {
    Invoke-Checked 'download of SIMDe' { git -c advice.detachedHead=false clone -q --depth 1 --branch v0.8.2 https://github.com/simd-everywhere/simde.git "$Build\simde" }
}
if ((git -C "$Build\simde" rev-parse HEAD) -ne '71fd833d9666141edcd1d3c109a80e228303d8d7') { throw 'the SIMDe headers are not the expected version' }

Write-Host '== build'
$env:PATH = "$Build\tools\w64devkit\bin;$env:PATH"
$env:PKG_CONFIG_LIBDIR = "$b/libusb/pc"
$bin = "$b/tools/w64devkit/bin"
$common = '-G', 'Ninja', '-DCMAKE_BUILD_TYPE=Release', "-DCMAKE_C_COMPILER=$bin/gcc.exe", "-DCMAKE_MAKE_PROGRAM=$bin/ninja.exe", "-DPKG_CONFIG_EXECUTABLE=$bin/pkg-config.exe"
Invoke-Checked 'configure (tools and tests)' { cmake -S $root -B "$b/windows" @common | Out-Null }
Invoke-Checked 'build (tools and tests)' { cmake --build "$b/windows" }
Invoke-Checked 'configure (OBS plugin)' { cmake -S "$root/plugins/obs-ripsaw" -B "$b/obs-plugin" @common "-DOBS_SRC=$b/obs-studio" "-DSIMDE_DIR=$b/simde" | Out-Null }
Invoke-Checked 'build (OBS plugin)' { cmake --build "$b/obs-plugin" }

Write-Host '== tests'
Invoke-Checked 'tests' { ctest --test-dir "$b/windows" -j 6 --output-on-failure --timeout 90 }
New-Item -ItemType Directory -Force "$Build\screens" | Out-Null
Invoke-Checked 'status screen check' { & "$Build\obs-plugin\render-screens.exe" "$b/screens" }
Write-Host "done. Install the plugin with scripts\install-obs-plugin.ps1 (close OBS first)."
