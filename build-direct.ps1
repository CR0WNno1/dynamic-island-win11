param(
    [string]$Config = "Release"
)

$cmakePaths = @(
    "C:/Program Files (x86)/Microsoft Visual Studio/18/BuildTools/Common7/IDE/CommonExtensions/Microsoft/CMake/CMake/bin/cmake.exe",
    "C:/Program Files/Microsoft Visual Studio/2022/Community/Common7/IDE/CommonExtensions/Microsoft/CMake/CMake/bin/cmake.exe",
    (Get-Command cmake -ErrorAction SilentlyContinue).Source
)

$cmake = $cmakePaths | Where-Object { $_ -and (Test-Path $_) } | Select-Object -First 1
if (-not $cmake) {
    Write-Error "cmake.exe not found"
    exit 1
}

$buildDir = "build-dbg"
if (-not (Test-Path $buildDir)) {
    Write-Error "Build directory $buildDir not found. Run cmake -B $buildDir first."
    exit 1
}

& $cmake --build $buildDir --config $Config
exit $LASTEXITCODE