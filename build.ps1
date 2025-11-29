# Build script for Video Player
# Usage: .\build.ps1 [mingw|msvc] [release|debug]

param(
    [string]$Compiler = "mingw",
    [string]$BuildType = "release"
)

Write-Host "Building Video Player..." -ForegroundColor Cyan
Write-Host "Compiler: $Compiler" -ForegroundColor Yellow
Write-Host "Build Type: $BuildType" -ForegroundColor Yellow
Write-Host ""

$ErrorActionPreference = "Stop"

# Create build directory
if (-not (Test-Path "build")) {
    New-Item -ItemType Directory -Path "build" | Out-Null
}

Push-Location build

try {
    if ($Compiler -eq "mingw") {
        # Activate MinGW environment
        $mingwPath = "C:\msys64\mingw64\bin"
        if (-not (Test-Path $mingwPath)) {
            Write-Host "Error: MinGW-w64 not found at $mingwPath" -ForegroundColor Red
            Write-Host "Please edit this script or install MSYS2/MinGW-w64" -ForegroundColor Yellow
            exit 1
        }
        $env:Path = "$mingwPath;$env:Path"
        
        # Configure with CMake
        cmake .. -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=$BuildType
        if ($LASTEXITCODE -ne 0) {
            Write-Host "CMake configuration failed!" -ForegroundColor Red
            exit 1
        }
        
        # Build
        mingw32-make
        if ($LASTEXITCODE -ne 0) {
            Write-Host "Build failed!" -ForegroundColor Red
            exit 1
        }
        
        Write-Host "`nBuild successful!" -ForegroundColor Green
        Write-Host "Executable: build\VideoPlayer.exe" -ForegroundColor Cyan
        
    } elseif ($Compiler -eq "msvc") {
        # Activate MSVC environment
        $vsPath = "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\Common7\Tools\VsDevCmd.bat"
        if (-not (Test-Path $vsPath)) {
            # Try alternative paths
            $vsPath = "C:\Program Files\Microsoft Visual Studio\2022\Community\Common7\Tools\VsDevCmd.bat"
            if (-not (Test-Path $vsPath)) {
                Write-Host "Error: Visual Studio not found" -ForegroundColor Red
                Write-Host "Please install Visual Studio or edit this script" -ForegroundColor Yellow
                exit 1
            }
        }
        
        # Import VS environment
        cmd /c "`"$vsPath`" && set" | ForEach-Object {
            if ($_ -match "^(.+?)=(.*)$") {
                [System.Environment]::SetEnvironmentVariable($matches[1], $matches[2], "Process")
            }
        }
        
        # Configure with CMake
        if ($BuildType -eq "debug") {
            cmake .. -G "Visual Studio 17 2022" -A x64 -DCMAKE_BUILD_TYPE=Debug
        } else {
            cmake .. -G "Visual Studio 17 2022" -A x64 -DCMAKE_BUILD_TYPE=Release
        }
        
        if ($LASTEXITCODE -ne 0) {
            Write-Host "CMake configuration failed!" -ForegroundColor Red
            exit 1
        }
        
        # Build
        cmake --build . --config $BuildType
        if ($LASTEXITCODE -ne 0) {
            Write-Host "Build failed!" -ForegroundColor Red
            exit 1
        }
        
        Write-Host "`nBuild successful!" -ForegroundColor Green
        Write-Host "Executable: build\$BuildType\VideoPlayer.exe" -ForegroundColor Cyan
        
    } else {
        Write-Host "Error: Unknown compiler '$Compiler'" -ForegroundColor Red
        Write-Host "Use 'mingw' or 'msvc'" -ForegroundColor Yellow
        exit 1
    }
} finally {
    Pop-Location
}

