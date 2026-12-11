# Naiwa Windows Toolkit（奶娃 Windows 全面工具）

版本 **v1.1.0.0** · 书写晴天制作 · Copyright © 2026 书写晴天

奶娃 Windows 全面工具是一个 **C++17 / Qt 6 开发的 Windows 桌面工具箱**。首个模块是「书写晴天·加速球」，使用 C++17、Qt 6.8 Widgets 和 Win32 API 开发，提供桌面加速球、奶娃皮肤、内存/进程加速、C 盘清理与存储分析、剪贴板历史、校园网登录、更新检查、托盘与自启。后续会继续加入文件资源管理器等模块。

构建产物、用户数据、截图和打包文件都不进仓库。

## 特点

- 纯 C++ 实现：C++17 + Qt 6.8 Widgets + Win32 API，安装包约 20.4 MB，安装后约 40 MB。
- 原生桌面体验：透明置顶球体、贴边、托盘、动画与音效都由 Qt/Win32 直接绘制和调度。
- 功能完整：加速、清理、剪贴板、校园网、更新、设置与日志都在一个程序里。
- 自带运行库：安装包内含 Qt 6 与 VC++ 运行库，不需要另装 Qt 或 VC++。

## 功能

- 加速球：置顶透明球体、拖拽贴边、单击加速、右键菜单、托盘常驻。
- 奶娃皮肤：拖拽抛出、回弹、动画帧、开关与音效。
- 深度加速：可选安装 LocalSystem 服务，经命名管道执行深度内存清理；服务不可用时自动降级普通加速。
- C 盘清理：规则分级（绿/黄/红）、隔离区、忽略名单、目录占用统计、按软件/风险分组。
- 剪贴板历史：文字/图片/文件、去重、收藏、置顶、敏感内容标记、搜索筛选。
- 校园网：门户管理、DPAPI 密码、WiFi 连接、外网探测、自动登录。
- 更新：发行版检查、说明展示、下载校验、静默安装、跳过版本。
- 设置、日志、开机自启、单实例。

## 仓库结构

    src/core        路径、配置、日志、加速、清理、剪贴板库、服务宿主等
    src/services    深度服务客户端、更新、校园网、垃圾扫描、剪贴板监听
    src/ui          球体、托盘、设置、清理、剪贴板、校园网、更新弹窗、奶娃
    src/resources   奶娃皮肤帧、图标等运行时资源
    tests           Qt Test 单元测试
    tools           build.ps1 / package.ps1
    installer       Inno Setup 脚本与中文语言文件

## 构建

需要 Windows 10/11 x64、Visual Studio 2022（VC143）、Qt 6.8 MSVC 2022 x64、CMake 3.21+。

推荐用脚本（会自动 configure，新增源文件后也不会漏）：

    powershell -NoProfile -ExecutionPolicy Bypass -File tools\build.ps1 -BuildDir build -Clean

手工等价命令：

    cmake -S . -B build -G "Visual Studio 17 2022" -A x64 -DCMAKE_PREFIX_PATH="C:/Qt/6.8.3/msvc2022_64"
    cmake --build build --config Release --clean-first

注意：新增源文件后必须重新 configure；只 build 会出现「构建成功但功能没变」。关键改动用 --clean-first。

## 测试

    powershell -NoProfile -ExecutionPolicy Bypass -File tools\build.ps1 -BuildDir build-test -Tests

需要把 Qt 的 bin 目录放进 PATH，并设置 QT_PLUGIN_PATH 指向 Qt 的 plugins；否则 Qt6Test.dll 或平台插件会找不到。当前六个用例覆盖球体几何、主题、深度加速、剪贴板、配置、路径。

手工跑 ctest：

    ctest --test-dir build-test -C Release --output-on-failure

## 打包

需要 Inno Setup 6（ISCC.exe）和 Qt 的 windeployqt。安装包只在本机生成，不进仓库：

    powershell -NoProfile -ExecutionPolicy Bypass -File tools\package.ps1 -BuildDir build-test

产物在 dist\安装包：AccelBall-Setup-v1.1.0.0.exe 与 SHA256SUMS.txt。便携 staging 在 build\package，只用于打安装包，不单独发布。安装包默认装到 Program Files，安装时可选择安装深度加速服务（需要管理员）。

## 用户数据

默认优先使用 exe 同级的 userdata 目录（便携模式）；没有可写目录时退回 %APPDATA%\加速球。设置、日志、剪贴板库、图片、隔离区、更新缓存都在这里。卸载程序不会删除 userdata。

测试时可用环境变量 JSQ_DATA_DIR 指定独立数据目录，避免污染日常数据。

## 开源与许可

- GitHub：https://github.com/3247773943/Naiwa-Windows-Toolkit
- 许可证：GPL-3.0，见仓库根目录 LICENSE。
- 问题反馈：QQ 32477739433。
