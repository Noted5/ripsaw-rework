# install-obs-plugin.ps1: installs (or with -Uninstall removes) the built OBS plugin on Windows.
#   powershell -ExecutionPolicy Bypass -File scripts\install-obs-plugin.ps1
# Copies it to C:\ProgramData\obs-studio\plugins\obs-ripsaw, the folder where OBS 33 looks for
# third-party plugins (Steam and normal installs alike). No admin rights, OBS's own files stay as they are.
param([string]$Build = "$env:USERPROFILE\Code\ripsaw-build", [switch]$Uninstall)
$ErrorActionPreference = 'Stop'
$src = "$Build\obs-plugin\package\obs-ripsaw"
$dest = "$env:ProgramData\obs-studio\plugins\obs-ripsaw"
if (Get-Process obs64 -ErrorAction SilentlyContinue) { throw 'OBS is running: close it first, then run this again.' }
if (-not $Uninstall -and -not (Test-Path "$src\obs-ripsaw.dll")) { throw "not built yet: run scripts\setup-windows.ps1 ($src is missing)" }
if (Test-Path $dest) {
    Remove-Item -Recurse -Force $dest
    Write-Host "removed: $dest"
}
if ($Uninstall) { return }
New-Item -ItemType Directory -Force (Split-Path $dest) | Out-Null
Copy-Item -Recurse $src $dest
Write-Host "installed: $dest"
Write-Host "Start OBS and add a source: + > Razer Ripsaw. USB transcripts: $env:LOCALAPPDATA\obs-ripsaw\logs"
Write-Host "While OBS uses the card, ripsawctl can't open it (one program at a time)."
