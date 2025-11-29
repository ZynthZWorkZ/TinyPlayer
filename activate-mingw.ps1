# Quick activation script for MinGW-w64 compiler
# This adds MinGW to PATH in your current PowerShell session

Write-Host "Activating MinGW-w64 environment..." -ForegroundColor Cyan

$mingwPath = "C:\msys64\mingw64\bin"

if (-not (Test-Path $mingwPath)) {
    Write-Host "Error: MinGW-w64 not found at expected location" -ForegroundColor Red
    Write-Host "Expected: $mingwPath" -ForegroundColor Yellow
    Write-Host ""
    Write-Host "If MSYS2 is installed elsewhere, edit this script and update the path." -ForegroundColor Yellow
    exit 1
}

# Add MinGW to PATH for this session
$env:Path = "$mingwPath;$env:Path"

Write-Host "✓ MinGW-w64 environment activated!" -ForegroundColor Green
Write-Host ""
Write-Host "Verify by running: gcc --version" -ForegroundColor Cyan
Write-Host "This environment will be active in this PowerShell session only." -ForegroundColor Yellow

