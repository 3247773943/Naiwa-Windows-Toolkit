param([string]$BuildDir = 'build', [switch]$Clean, [switch]$Tests)
$ErrorActionPreference = 'Stop'
$Root = Split-Path -Parent $PSScriptRoot
$Build = Join-Path $Root $BuildDir
$Qt = 'E:\EXE\Programming\Qt\6.8.3\msvc2022_64'
$CMake = 'D:\EXE\Programming\mingw64\bin\cmake.exe'

& $CMake -S $Root -B $Build -G 'Visual Studio 17 2022' -A x64 "-DCMAKE_PREFIX_PATH=$Qt"
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

$buildArgs = @('--build', $Build, '--config', 'Release')
if ($Clean) { $buildArgs += '--clean-first' }
& $CMake @buildArgs
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

if ($Tests) {
    $env:PATH = "$Qt\bin;$env:PATH"
    $env:QT_PLUGIN_PATH = "$Qt\plugins"
    $CTest = Join-Path (Split-Path $CMake) 'ctest.exe'
    & $CTest --test-dir $Build -C Release --output-on-failure
    exit $LASTEXITCODE
}
