param(
    [switch]$Execute
)

$ErrorActionPreference = 'Stop'
$root = 'E:\自制实用小工具'
$qtRelease = Join-Path $root '加速球-QT版\release\v1.1.0.0'
$pyRelease = Join-Path $root '加速球\release\自使用'
$desktopLnk = 'C:\Users\think\Desktop\加速球.lnk'
$publicDesktopLnk = 'C:\Users\Public\Desktop\加速球.lnk'
$userStartLnk = Join-Path $env:APPDATA 'Microsoft\Windows\Start Menu\Programs\加速球.lnk'
$commonStartLnk = Join-Path $env:ProgramData 'Microsoft\Windows\Start Menu\Programs\加速球.lnk'
$userStartDir = Join-Path $env:APPDATA 'Microsoft\Windows\Start Menu\Programs\加速球'
$commonStartDir = Join-Path $env:ProgramData 'Microsoft\Windows\Start Menu\Programs\加速球'
$launcher = Join-Path $root '启动加速球.bat'
$service = 'AccelBallBoost'
$logDir = Join-Path $root '奶娃工作台\logs'
$dataDirs = @(
    (Join-Path $env:APPDATA '加速球'),
    (Join-Path $env:LOCALAPPDATA '加速球'),
    (Join-Path $env:APPDATA 'AccelBall'),
    (Join-Path $env:LOCALAPPDATA 'AccelBall')
)

New-Item -ItemType Directory -Force -Path $logDir | Out-Null
$script:LogPath = Join-Path $logDir ('cleanup-old-accelball-' + (Get-Date -Format 'yyyyMMdd-HHmmss') + '.log')
$donePath = Join-Path $logDir 'cleanup-old-accelball.done'

function Write-Log([string]$text) {
    $line = (Get-Date -Format 'HH:mm:ss') + ' ' + $text
    Add-Content -LiteralPath $script:LogPath -Value $line -Encoding UTF8
    Write-Host $line
}

trap {
    Write-Log ('ERROR ' + ($_ | Out-String))
    exit 1
}

function Test-Admin {
    $identity = [Security.Principal.WindowsIdentity]::GetCurrent()
    $principal = New-Object Security.Principal.WindowsPrincipal($identity)
    return $principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
}

function Remove-Known([string]$path) {
    if ([string]::IsNullOrWhiteSpace($path)) { return }
    $full = [IO.Path]::GetFullPath($path)
    $allowed = @($root, $env:USERPROFILE, 'C:\Users\Public', $env:ProgramData)
    $ok = $false
    foreach ($base in $allowed) {
        if ($full.StartsWith($base, [StringComparison]::OrdinalIgnoreCase)) { $ok = $true; break }
    }
    if (-not $ok) { throw ('拒绝删除不在允许范围的路径：' + $full) }
    if (-not (Test-Path -LiteralPath $full)) {
        Write-Log ('SKIP 不存在：' + $full)
        return
    }
    Write-Log ('DELETE ' + $full)
    Remove-Item -LiteralPath $full -Recurse -Force
}

$isAdmin = Test-Admin
if (-not $isAdmin) {
    if (-not $Execute) {
        Write-Host '需要管理员权限。请运行 清理旧加速球.cmd，或加 -Execute 让脚本自己请求 UAC。'
        exit 1
    }
    Write-Host '正在请求管理员权限，请在 UAC 窗口点“是”…'
    $argLine = '-NoProfile -ExecutionPolicy Bypass -File "' + $PSCommandPath + '" -Execute'
    try {
        $proc = Start-Process -FilePath 'powershell.exe' -Verb RunAs -ArgumentList $argLine -PassThru -Wait
        exit $proc.ExitCode
    } catch {
        Write-Host ('没有拿到管理员权限：' + $_.Exception.Message)
        exit 1
    }
    exit 0
}

if (-not $Execute) {
    Write-Host '当前是预演，不会删除。要执行请加 -Execute，或双击 清理旧加速球.cmd。'
    Write-Host ('旧 Qt 程序/数据：' + $qtRelease)
    Write-Host ('旧 Python 程序/数据：' + $pyRelease)
    Write-Host ('桌面快捷方式：' + $desktopLnk)
    Write-Host ('旧服务：' + $service)
    exit 0
}

Write-Log '===== 清理旧加速球开始 ====='
Write-Log ('日志：' + $script:LogPath)

# 只允许删除旧加速球自己的服务；如果服务路径被改到别处，立即停下。
$svcInfo = Get-CimInstance Win32_Service -Filter "Name='AccelBallBoost'" -ErrorAction SilentlyContinue
if ($svcInfo -and $svcInfo.PathName -and $svcInfo.PathName -notmatch '加速球-QT版') {
    throw ('AccelBallBoost 的服务路径不是旧加速球，停止清理：' + $svcInfo.PathName)
}

Write-Log ('停止旧服务 ' + $service)
& sc.exe stop $service 2>&1 | Out-Null
for ($i = 0; $i -lt 20; $i++) {
    Start-Sleep -Milliseconds 500
    $query = & sc.exe query $service 2>&1
    if ($LASTEXITCODE -ne 0 -or (($query -join [Environment]::NewLine) -match 'STOPPED')) { break }
}
& sc.exe delete $service 2>&1 | Out-Null
Start-Sleep -Seconds 2
& sc.exe query $service 2>&1 | Out-Null
if ($LASTEXITCODE -eq 0) {
    throw '旧服务 AccelBallBoost 还在，停止/删除失败，请确认有管理员权限。'
}
Write-Log '旧服务已删除'

Get-Process -Name 'AccelBallQt','加速球' -ErrorAction SilentlyContinue | ForEach-Object {
    Write-Log ('KILL ' + $_.ProcessName + ' pid=' + $_.Id)
    Stop-Process -Id $_.Id -Force -ErrorAction SilentlyContinue
}
Start-Sleep -Milliseconds 500

Remove-Known $desktopLnk
Remove-Known $publicDesktopLnk
Remove-Known $userStartLnk
Remove-Known $commonStartLnk
Remove-Known $userStartDir
Remove-Known $commonStartDir
foreach ($dir in $dataDirs) { Remove-Known $dir }

if (Test-Path -LiteralPath $launcher) {
    $body = Get-Content -LiteralPath $launcher -Raw -ErrorAction SilentlyContinue
    if ($body -match 'AccelBallQt|加速球-QT版|release\\v1\.1\.0\.0') {
        Remove-Known $launcher
    }
}

Remove-Known $qtRelease
Remove-Known $pyRelease

foreach ($path in @($qtRelease, $pyRelease, $desktopLnk)) {
    if (Test-Path -LiteralPath $path) { throw ('删除后仍然存在：' + $path) }
}

Set-Content -LiteralPath $donePath -Value (Get-Date -Format 'o') -Encoding UTF8
Write-Log '===== 清理完成：旧程序、旧服务、旧数据和桌面快捷方式已移除；安装包和 zip 未动 ====='
