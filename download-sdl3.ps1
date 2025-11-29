# Script to download SDL3 development package
# Usage: .\download-sdl3.ps1 [mingw|msvc]

param(
    [string]$Compiler = "mingw"
)

$ErrorActionPreference = "Stop"

$SDL3_VERSION = "3.2.26"
$SDL3_ROOT = "SDL3-3.2.26-win32-x64"
$RELEASE_URL = "https://github.com/libsdl-org/SDL/releases/download/release-${SDL3_VERSION}"

if ($Compiler -eq "mingw") {
    $ZIP_FILE = "SDL3-devel-${SDL3_VERSION}-mingw.zip"
    $LIB_FILE = "libSDL3.dll.a"
} elseif ($Compiler -eq "msvc") {
    $ZIP_FILE = "SDL3-devel-${SDL3_VERSION}-VC.zip"
    $LIB_FILE = "SDL3.lib"
} else {
    Write-Host "Error: Unknown compiler '$Compiler'" -ForegroundColor Red
    Write-Host "Use 'mingw' or 'msvc'" -ForegroundColor Yellow
    exit 1
}

$DOWNLOAD_URL = "${RELEASE_URL}/${ZIP_FILE}"
$TEMP_ZIP = "$env:TEMP\${ZIP_FILE}"

Write-Host "Downloading SDL3 development package for $Compiler..." -ForegroundColor Cyan
Write-Host "URL: $DOWNLOAD_URL" -ForegroundColor Yellow
Write-Host ""

# Check if directory exists
if (-not (Test-Path $SDL3_ROOT)) {
    Write-Host "Creating directory: $SDL3_ROOT" -ForegroundColor Yellow
    New-Item -ItemType Directory -Path $SDL3_ROOT | Out-Null
}

# Download the file
try {
    Write-Host "Downloading..." -ForegroundColor Cyan
    Invoke-WebRequest -Uri $DOWNLOAD_URL -OutFile $TEMP_ZIP -UseBasicParsing
    Write-Host "Download complete!" -ForegroundColor Green
} catch {
    Write-Host "Error downloading SDL3:" -ForegroundColor Red
    Write-Host $_.Exception.Message -ForegroundColor Red
    Write-Host ""
    Write-Host "Please download manually from:" -ForegroundColor Yellow
    Write-Host $DOWNLOAD_URL -ForegroundColor Cyan
    exit 1
}

# Extract the zip file to a temp directory first
$TEMP_EXTRACT = "$env:TEMP\SDL3-extract-temp"
Write-Host "Extracting..." -ForegroundColor Cyan

try {
    # Use .NET to extract (works better than Expand-Archive sometimes)
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    if (Test-Path $TEMP_EXTRACT) {
        Remove-Item $TEMP_EXTRACT -Recurse -Force
    }
    [System.IO.Compression.ZipFile]::ExtractToDirectory($TEMP_ZIP, $TEMP_EXTRACT)
    Write-Host "Extraction complete!" -ForegroundColor Green
} catch {
    Write-Host "Error extracting zip:" -ForegroundColor Red
    Write-Host $_.Exception.Message -ForegroundColor Red
    Write-Host ""
    Write-Host "Trying alternative extraction method..." -ForegroundColor Yellow
    try {
        if (Test-Path $TEMP_EXTRACT) {
            Remove-Item $TEMP_EXTRACT -Recurse -Force
        }
        Expand-Archive -Path $TEMP_ZIP -DestinationPath $TEMP_EXTRACT -Force
        Write-Host "Extraction complete!" -ForegroundColor Green
    } catch {
        Write-Host "Both extraction methods failed!" -ForegroundColor Red
        Write-Host "Please extract manually:" -ForegroundColor Yellow
        Write-Host "  $TEMP_ZIP -> $SDL3_ROOT" -ForegroundColor Cyan
        exit 1
    }
}

# Handle nested directory structure (zip might have a root folder)
$EXTRACTED_ROOT = $TEMP_EXTRACT
$ROOT_CONTENTS = Get-ChildItem -Path $TEMP_EXTRACT
if ($ROOT_CONTENTS.Count -eq 1 -and $ROOT_CONTENTS[0].PSIsContainer) {
    # Zip has a single root folder, use that
    $EXTRACTED_ROOT = $ROOT_CONTENTS[0].FullName
    Write-Host "Found nested directory structure, using: $($ROOT_CONTENTS[0].Name)" -ForegroundColor Yellow
}

# Copy files to final location
Write-Host "Installing to $SDL3_ROOT..." -ForegroundColor Cyan
if (Test-Path "$EXTRACTED_ROOT\include") {
    Copy-Item -Path "$EXTRACTED_ROOT\include" -Destination $SDL3_ROOT -Recurse -Force
}
if (Test-Path "$EXTRACTED_ROOT\lib") {
    Copy-Item -Path "$EXTRACTED_ROOT\lib" -Destination $SDL3_ROOT -Recurse -Force
}
# Copy any other top-level files/directories (like cmake, bin, etc.)
Get-ChildItem -Path $EXTRACTED_ROOT | Where-Object { 
    $_.Name -ne "include" -and $_.Name -ne "lib" 
} | ForEach-Object {
    Copy-Item -Path $_.FullName -Destination $SDL3_ROOT -Recurse -Force
}

# Clean up temp files
Remove-Item $TEMP_EXTRACT -Recurse -Force -ErrorAction SilentlyContinue
Remove-Item $TEMP_ZIP -ErrorAction SilentlyContinue

# Verify extraction
$HEADER_FILE = Join-Path $SDL3_ROOT "include\SDL3\SDL.h"
$LIB_PATH = Join-Path $SDL3_ROOT "lib\$LIB_FILE"

if (Test-Path $HEADER_FILE) {
    Write-Host ""
    Write-Host "✓ SDL3 development package installed successfully!" -ForegroundColor Green
    Write-Host "  Header: $HEADER_FILE" -ForegroundColor Cyan
    if (Test-Path $LIB_PATH) {
        Write-Host "  Library: $LIB_PATH" -ForegroundColor Cyan
    } else {
        Write-Host "  Warning: Library file not found at expected location" -ForegroundColor Yellow
        Write-Host "    Expected: $LIB_PATH" -ForegroundColor Yellow
        Write-Host "    Checking for alternative library files..." -ForegroundColor Yellow
        Get-ChildItem -Path "$SDL3_ROOT\lib" -ErrorAction SilentlyContinue | ForEach-Object {
            Write-Host "      Found: $($_.Name)" -ForegroundColor Cyan
        }
    }
    Write-Host ""
    Write-Host "You can now build the project!" -ForegroundColor Green
} else {
    Write-Host ""
    Write-Host "Error: Header file not found after extraction!" -ForegroundColor Red
    Write-Host "Expected: $HEADER_FILE" -ForegroundColor Yellow
    Write-Host ""
    Write-Host "Contents of extracted directory:" -ForegroundColor Yellow
    Get-ChildItem -Path $SDL3_ROOT -Recurse -Depth 2 | ForEach-Object {
        Write-Host "  $($_.FullName)" -ForegroundColor Cyan
    }
    exit 1
}

