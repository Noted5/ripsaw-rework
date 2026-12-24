# make-installer.ps1: builds the Windows installer "Ripsaw for OBS" on a Windows PC.
#   powershell -ExecutionPolicy Bypass -File scripts\make-installer.ps1
# Runs setup-windows.ps1 first (build and all tests), then packs the plugin, LED helper, driver tool and
# ripsawctl with the NSIS that comes with w64devkit. Output: <build folder>\dist. Installs nothing.
param([string]$Build = "$env:USERPROFILE\Code\ripsaw-build")
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path "$PSScriptRoot\..").Path
& "$PSScriptRoot\setup-windows.ps1" -Build $Build

Write-Host '== installer'
$pay = "$Build\dist\payload"
if (Test-Path $pay) { Remove-Item -Recurse -Force $pay }
New-Item -ItemType Directory -Force $pay | Out-Null
Copy-Item -Recurse "$Build\obs-plugin\package\obs-ripsaw" "$pay\obs-ripsaw"
foreach ($f in 'ripsaw-led-agent.exe', 'ripsaw-driver.exe', 'ripsawctl.exe') { Copy-Item "$Build\windows\$f" $pay }
Copy-Item "$root\installer\windows\Read me.txt" $pay
Copy-Item "$root\NOTICE" "$pay\NOTICE.txt"
# no Razer data: only these files, and never an EDID image
if (Get-ChildItem -Recurse $pay -Include *.bin, *.sys, *.ax) { throw 'unexpected file in the package' }

$rev = git -C $root rev-parse --short HEAD
if (git -C $root status --porcelain) { $rev += '-changed' }
$version = "$(Get-Date -Format yyyy.MM.dd)-$rev"
$out = "$Build\dist\Ripsaw-for-OBS-$version.exe"
& "$Build\tools\w64devkit\bin\makensis.exe" -V2 -WX "-DVERSION=$version" "-DPAYLOAD=$pay" "-DOUT=$out" "$root\installer\windows\ripsaw.nsi"
if ($LASTEXITCODE -ne 0) { throw 'makensis failed' }
Write-Host "installer: $out"
Write-Host "sha256:    $((Get-FileHash $out -Algorithm SHA256).Hash)"
