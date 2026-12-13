$root = "E:/自制实用小工具/奶娃工作台"
$out = Join-Path $root "dist/NaiwaWorkbench"
Write-Host ("OUT=" + $out)
Write-Host ("DIR=" + (Test-Path $out))
$dst = Join-Path $out "msvcp140.dll"
Write-Host ("DST=" + $dst)
[System.IO.File]::Copy("C:/Windows/System32/msvcp140.dll", $dst, $true)
Write-Host ("AFTER=" + (Test-Path $dst))
