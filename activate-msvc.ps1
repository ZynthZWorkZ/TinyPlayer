# Quick activation script for MSVC compiler
# This sets up the Visual Studio environment in your current PowerShell session

Write-Host "Activating Visual Studio Build Tools environment..." -ForegroundColor Cyan

$vsPath = "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\Common7\Tools\VsDevCmd.bat"

if (-not (Test-Path $vsPath)) {
    Write-Host "Error: Visual Studio Build Tools not found at expected location" -ForegroundColor Red
    Write-Host "Expected: $vsPath" -ForegroundColor Yellow
    exit 1
}

# Import the VS environment
cmd /c "`"$vsPath`" && set" | ForEach-Object {
    if ($_ -match "^(.+?)=(.*)$") {
        [System.Environment]::SetEnvironmentVariable($matches[1], $matches[2], "Process")
    }
}

Write-Host "✓ MSVC compiler environment activated!" -ForegroundColor Green
Write-Host ""
Write-Host "Verify by running: cl" -ForegroundColor Cyan
Write-Host "This environment will be active in this PowerShell session only." -ForegroundColor Yellow

