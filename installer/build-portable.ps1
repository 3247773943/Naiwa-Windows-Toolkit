param(
    [string]$QtDir = "E:/EXE/Programming/Qt/6.8.3/msvc2022_64",
    [string]$CMake = "D:/EXE/Programming/mingw64/bin/cmake.exe",
    [string]$Configuration = "Release"
)

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$build = Join-Path $root "build"
$dist = Join-Path $root "dist"
$out = Join-Path $dist "NaiwaWorkbench"
$zipDir = Join-Path $dist "Zip"
$setupDir = Join-Path $dist "Setup"
if (-not (Test-Path $zipDir)) { New-Item -ItemType Directory -Force -Path $zipDir | Out-Null }
if (-not (Test-Path $setupDir)) { New-Item -ItemType Directory -Force -Path $setupDir | Out-Null }
$versionFile = Join-Path $root "src/core/version.h"
$version = (Select-String -Path $versionFile -Pattern 'VERSION\s*=\s*"([^"]+)"').Matches[0].Groups[1].Value
$zip = Join-Path $zipDir ("NaiwaWorkbench-portable-v" + $version + ".zip")

if (-not (Test-Path (Join-Path $build "CMakeCache.txt"))) {
    & $CMake -S $root -B $build -G "Visual Studio 17 2022" -A x64 "-DCMAKE_PREFIX_PATH=$QtDir"
    if ($LASTEXITCODE -ne 0) { throw "CMake 配置失败" }
}

& $CMake --build $build --config $Configuration --parallel 8
if ($LASTEXITCODE -ne 0) { throw "编译失败" }

$exe = Join-Path $build "$Configuration/NaiwaWorkbench.exe"
if (-not (Test-Path $exe)) { throw "找不到编译产物：$exe" }
if (Test-Path $out) { Remove-Item -Recurse -Force $out }
New-Item -ItemType Directory -Force -Path $out | Out-Null

Copy-Item $exe (Join-Path $out "NaiwaWorkbench.exe")
Copy-Item (Join-Path $build "$Configuration/resources") (Join-Path $out "resources") -Recurse
Copy-Item (Join-Path $root "README.md") (Join-Path $out "README.md")
# 便携版标记：有它，数据放 exe 旁边的 data，不碰本机 LocalAppData。
New-Item -ItemType File -Force -Path (Join-Path $out "portable.flag") | Out-Null
# 文件转换靠 tools/ffmpeg，投屏器靠 tools/adb + tools/scrcpy；以前没带，包里这两个板块是残的。
Copy-Item (Join-Path $build "$Configuration/tools") (Join-Path $out "tools") -Recurse

$windeployqt = Join-Path $QtDir "bin/windeployqt.exe"
if (-not (Test-Path $windeployqt)) { throw "找不到 windeployqt：$windeployqt" }
$env:Path = (Join-Path $QtDir "bin") + ";" + $env:Path
& $windeployqt --release --compiler-runtime --no-translations --dir $out (Join-Path $out "NaiwaWorkbench.exe")
if ($LASTEXITCODE -ne 0) { throw "windeployqt 失败" }

# windeployqt 在没装 VS 开发环境的机器上找不到 VCINSTALLDIR，运行库从系统目录补。
# System32 里的运行库偶尔被安全软件扫着锁住，单个文件失败只报告不中断，最后统一检查缺哪几个。
$runtimes = @("msvcp140.dll", "msvcp140_1.dll", "vcruntime140.dll", "vcruntime140_1.dll", "concrt140.dll")
foreach ($name in $runtimes) {
    try { [System.IO.File]::Copy((Join-Path "C:/Windows/System32" $name), (Join-Path $out $name), $true) }
    catch { Write-Host ("运行库 " + $name + " 复制失败：" + $_.Exception.Message) }
}
$missing = @($runtimes | Where-Object { -not (Test-Path (Join-Path $out $_)) })
if ($missing.Count -gt 0) { throw ("运行库缺失：" + ($missing -join ", ")) }

$test = Start-Process -FilePath (Join-Path $out "NaiwaWorkbench.exe") -ArgumentList "--workbench-selftest" -Wait -PassThru
if ($test.ExitCode -ne 0) { throw ("便携包自检失败，退出码 " + $test.ExitCode) }

# 备忘：便携包最容易漏的是 qsqlite 插件和深度加速服务的 Qt DLL，必须各跑一次。
$deployTest = Start-Process -FilePath (Join-Path $out "NaiwaWorkbench.exe") -ArgumentList "--service-deploy-selftest" -Wait -PassThru
if ($deployTest.ExitCode -ne 0) { throw ("便携包服务依赖自检失败，退出码 " + $deployTest.ExitCode) }

$clipTest = Start-Process -FilePath (Join-Path $out "NaiwaWorkbench.exe") -ArgumentList "--clip-selftest" -Wait -PassThru
if ($clipTest.ExitCode -ne 0) { throw ("便携包剪贴板自检失败，退出码 " + $clipTest.ExitCode) }

# 自检会在便携目录写 data（配置、日志、自检报告），不能带进压缩包或安装包。
$dataDir = Join-Path $out "data"
if (Test-Path $dataDir) { Remove-Item -Recurse -Force $dataDir }

if (Test-Path $zip) { Remove-Item -Force $zip }
Compress-Archive -Path (Join-Path $out "*") -DestinationPath $zip -CompressionLevel Optimal
Write-Host ("便携包完成：" + $out)
Write-Host ("压缩包：" + $zip)
