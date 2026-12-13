@echo off
chcp 65001 >nul
setlocal
echo 清理旧加速球需要管理员权限，稍后会弹 UAC，请点“是”。
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0cleanup-old-accelball.ps1" -Execute
if errorlevel 1 (
  echo.
  echo 清理没有完成，请查看奶娃工作台 logs 目录里的日志。
) else (
  echo.
  echo 清理完成：旧程序、旧服务、旧数据和桌面快捷方式已删除；安装包和 zip 保留。
)
pause
