param([string]$BuildDir = 'build', [string]$Version = '1.1.0.0')
$ErrorActionPreference = 'Stop'
$Root = Split-Path -Parent $PSScriptRoot
$Build = Join-Path $Root $BuildDir
$Dist = Join-Path $Root 'dist'
$Out = Join-Path $Dist '安装包'
$Stage = Join-Path $Root 'build\package'
$Exe = Join-Path $Build 'Release\AccelBallQt.exe'
$Qt = 'E:\EXE\Programming\Qt\6.8.3\msvc2022_64'
$Inno = Join-Path $env:LOCALAPPDATA 'Programs\Inno Setup 6\ISCC.exe'

if (!(Test-Path $Exe)) { throw "找不到 $Exe，请先运行 tools\build.ps1" }
if (!(Test-Path $Inno)) { throw "找不到 Inno Setup 6 的 ISCC.exe" }
if (Test-Path $Stage) { Remove-Item $Stage -Recurse -Force }
New-Item -ItemType Directory -Path $Stage | Out-Null
New-Item -ItemType Directory -Path $Out -Force | Out-Null
Copy-Item $Exe $Stage
Copy-Item (Join-Path $Build 'Release\resources') $Stage -Recurse
Copy-Item (Join-Path $Root 'installer\使用说明.txt') $Stage

& (Join-Path $Qt 'bin\windeployqt.exe') --release --no-translations --no-system-d3d-compiler --no-opengl-sw --no-quick-import (Join-Path $Stage 'AccelBallQt.exe')
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

$vcRoot = 'E:\EXE\Programming\Visual Studio\VC\Redist\MSVC'
$vcCrt = Get-ChildItem $vcRoot -Directory | Sort-Object Name -Descending | Select-Object -First 1 | ForEach-Object { Join-Path $_.FullName 'x64\Microsoft.VC143.CRT' }
if (Test-Path $vcCrt) {
    Copy-Item (Join-Path $vcCrt '*.dll') $Stage
} else {
    Write-Warning "没有找到 VC 运行库：$vcCrt"
}

if (Test-Path (Join-Path $Stage 'userdata')) { Remove-Item (Join-Path $Stage 'userdata') -Recurse -Force }
& $Inno (Join-Path $Root 'installer\AccelBall.iss')
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
$setup = Join-Path $Out "AccelBall-Setup-v$Version.exe"

$sum = Join-Path $Out 'SHA256SUMS.txt'
$lines = @()
foreach ($f in @($setup)) {
    $h = (Get-FileHash $f -Algorithm SHA256).Hash.ToLower()
    $lines += "$h  $([IO.Path]::GetFileName($f))"
}
Set-Content -Path $sum -Value $lines -Encoding ASCII
Get-Content $sum
