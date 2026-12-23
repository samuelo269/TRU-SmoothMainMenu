# Builds SmoothMainMenu.asi (32-bit DLL) with Zig.
# Usage: .\build.ps1 [-Zig path\to\zig.exe]
param([string]$Zig = "zig")
$ErrorActionPreference = "Stop"
$out = Join-Path $PSScriptRoot "build"
New-Item -ItemType Directory $out -Force | Out-Null
& $Zig cc -target x86-windows-gnu -O2 -shared -s -Wall `
    -o (Join-Path $out "SmoothMainMenu.asi") (Join-Path $PSScriptRoot "src\SmoothMainMenu.c") `
    (Join-Path $PSScriptRoot "src\LevelSelect.c") -lwinmm
if ($LASTEXITCODE) { exit $LASTEXITCODE }
Copy-Item (Join-Path $PSScriptRoot "src\SmoothMainMenu.ini") $out -Force
Remove-Item (Join-Path $out "*.lib") -ErrorAction SilentlyContinue
Write-Host "Built: $out\SmoothMainMenu.asi"
