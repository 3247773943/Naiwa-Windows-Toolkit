# 奶娃工作台打包

这个目录只放发布用的脚本和安装器源，不参与日常编译。程序本体仍然在工程根目录。

## 0. 发布目录约定

- `dist/Zip`：只放便携版 zip；
- `dist/Setup`：只放安装版 exe；
- `dist/NaiwaWorkbench`：脚本临时打包目录，不是发布物，别往外发。

## 1. 便携版

在工程根目录打开 PowerShell：

```powershell
powershell -ExecutionPolicy Bypass -File packaging/build-portable.ps1
```

脚本会：

1. 用 Visual Studio 2022 x64 构建 Release；
2. 生成 `dist/NaiwaWorkbench`；
3. 复制 exe、`resources`（奶娃皮肤 + 清理规则）和 README；
4. 调 Qt 的 `windeployqt` 补齐 Qt DLL、平台插件、SQLite 驱动和 VC 运行库；
5. 用 `--workbench-selftest`、`--service-deploy-selftest`、`--clip-selftest` 跑一遍便携包自检，确认 Qt 运行库、qsqlite 驱动和服务依赖都在包里；
6. 压缩成 `dist/Zip/NaiwaWorkbench-portable-v1.0.0.2.zip`。

便携版不写系统服务，深度加速会降级为普通加速；需要深度加速时，用加速球页的“安装服务”或安装版。剪贴板默认 2000 条，Ctrl+Alt+V 召唤小剪切板；这些都不影响便携包离线使用。

## 2. 安装版

需要 Inno Setup 6。本机可直接用：

```powershell
& "E:/EXE/Programming/skills-plugins/Runtime-Dependencies/Inno-Setup/ISCC.exe" packaging/NaiwaWorkbench.iss
```

产物：`dist/Setup/NaiwaWorkbench-1.0.0.2-setup.exe`（2026-12-13 编译，v1.0.0.2 自动检查更新版，带 tools 引擎）。

安装器行为：

- 默认安装到 `{autopf}\NaiwaWorkbench`；本机测试用 `/DIR` 装到 `E:\自制实用小工具\安装版本\奶娃工作台`，创建桌面和开始菜单快捷方式；
- 如果检测到旧“加速球”快捷方式，新建同名快捷方式指向 `NaiwaWorkbench.exe`；
- 安装器本身不删旧程序、旧服务和旧开机自启值；旧版已用 `packaging/清理旧加速球.cmd` 清理，脚本保留给以后；
- 旧服务 `AccelBallBoost` 已删除；工作台现在使用 `NaiwaWorkbenchBoost`，安装器默认勾选“安装深度加速服务”，取消勾选则不安装；
- “安装深度加速服务”任务默认勾选，用户可取消；勾选时以管理员权限运行 `NaiwaWorkbench.exe --install-service`；
- 卸载时先运行 `--uninstall-service`，只移除工作台自己的新服务，再删程序文件；
- 用户数据默认保留在 `%LOCALAPPDATA%\NaiwaWorkbench`，卸载不删。

## 3. 已知边界

- 安装器必须请求管理员权限；本机 ISCC 6.7.3 已用 `packaging/ChineseSimplified.isl` 重新编译，2026-12-12 已用 `/SILENT /DIR=... /TASKS="desktopicon,deepservice"` 完成覆盖安装，`NaiwaWorkbenchBoost` 已注册并运行。
- 真实系统服务安装需要 UAC 点确认，自动化环境里不能替用户点。
- 旧版剪贴板导入靠应用首次启动时扫描旧库，安装器不直接改数据库。

## 4. 清理旧加速球

```text
packaging\清理旧加速球.cmd
```

双击后系统会弹 UAC，点“是”。脚本只删除旧程序、旧服务、桌面快捷方式和旧数据；`dist/安装包`、`release/安装包`、`release/zip` 等安装包和 zip 会保留。本次已按这个顺序完成：旧程序/服务已清理，安装时勾选深度服务，`NaiwaWorkbenchBoost` 已注册。
