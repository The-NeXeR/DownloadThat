param(
    [ValidateSet("Debug", "RelWithDebInfo", "Release")]
    [string]$Config = "RelWithDebInfo",
    [switch]$Test,
    [switch]$Asan,
    [switch]$Clean
)

$ErrorActionPreference = "Stop"

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
if (-not (Test-Path $vswhere)) {
    throw "vswhere.exe not found. Please install Visual Studio Build Tools or Visual Studio."
}

$vsPath = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $vsPath) {
    throw "Visual Studio C++ x64 build tools not found."
}

$vcvars = Join-Path $vsPath "VC\Auxiliary\Build\vcvars64.bat"
if (-not $vcvars -or -not (Test-Path $vcvars)) {
    throw "vcvars64.bat not found at $vcvars"
}

$buildDir = if ($Asan) { "build-asan" } else { "build" }
$asanFlag = if ($Asan) { "-DDT_ENABLE_ASAN=ON" } else { "-DDT_ENABLE_ASAN=OFF" }
$effectiveConfig = if ($Asan) { "RelWithDebInfo" } else { $Config }

if ($Clean -and (Test-Path $buildDir)) {
    Write-Host "Cleaning $buildDir/..." -ForegroundColor Yellow
    Remove-Item -Recurse -Force $buildDir
}

Write-Host "Configuring & building DownloadThat ($effectiveConfig, ASan=$Asan) in $buildDir/..." -ForegroundColor Cyan

$cmdLine = "`"$vcvars`" >nul 2>&1 && cmake -G Ninja -B $buildDir -DCMAKE_BUILD_TYPE=$effectiveConfig $asanFlag && cmake --build $buildDir --target dt_engine DownloadThat mock_ytdlp dt_tests"
cmd.exe /c $cmdLine
if ($LASTEXITCODE -ne 0) {
    throw "Build failed with exit code $LASTEXITCODE"
}

if ($Asan) {
    $asanDll = Get-ChildItem (Join-Path $vsPath "VC\Tools\MSVC") -Recurse -Filter "clang_rt.asan_dynamic-x86_64.dll" -ErrorAction SilentlyContinue | Select-Object -First 1
    if ($asanDll) {
        Copy-Item $asanDll.FullName (Join-Path $buildDir "clang_rt.asan_dynamic-x86_64.dll") -Force
    }
}

Write-Host "Build succeeded!" -ForegroundColor Green

if ($Test) {
    $testExe = Join-Path $buildDir "dt_tests.exe"
    Write-Host "Running $testExe..." -ForegroundColor Cyan
    & $testExe
    if ($LASTEXITCODE -ne 0) {
        throw "Tests failed with exit code $LASTEXITCODE"
    }
    Write-Host "All tests passed!" -ForegroundColor Green
}
