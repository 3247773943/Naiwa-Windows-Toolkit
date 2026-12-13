# 奶娃工作台 / Naiwa Workbench

奶娃工作台是一个 C++17 / Qt 6 Widgets 的 Windows 桌面工具箱。它把原“加速球”的能力收进一个独立工作台：工作台是主程序，加速球是其中一个模块卡片。

当前版本：v1.0.0.0 · W5.1 + 校园网板块 + V06 细节 + V05 文件转换（壳 + 总览 + 加速球 + 深度加速服务 + 奶娃皮肤/光标 + C 盘清理 + 剪贴板 + 校园网连接 + 文件转换 + 便携包；含 2026-12-11 体验补丁、图标与背景、W5 十项改造、W5.1 界面与服务补强、V06 细节补强、V05 文件转换板块）。
作者：书写晴天。
UI 布局参考：书写晴天 / 交互图鉴；只借鉴信息架构与视觉层级，不复制其 HTML/CSS/JS，也不引入 WebEngine。

## 本地与联网

所有功能都在本机运行；只有“连接校园网”和“检查更新”会联网。校园网账号只提交给你选择的学校门户；配置、日志、加速记录和背景图片都只保存在本机，不上传。

## W1 已有

- 独立主窗口、左侧导航、六类入口和深色 + 奶娃黄主题。
- 总览：真实内存状态、常用功能卡、六类分类入口、最近一次加速结果。
- 加速球页：悬浮球开关、启动方式（手动 / 跟随工作台 / 独立开机自启）、普通加速。
- 原生悬浮球：拖动、单击加速、右键菜单（含打开小剪切板）；W1 为无动画版本，W2.3 已换成奶娃皮肤与动画。
- 设置与关于：开机自启、关闭行为、启动页、数据目录。
- 系统托盘、单实例、--minimized 启动、--workbench-selftest、--shell-selftest、--capture 截图。
- 普通加速走 EnumProcesses + EmptyWorkingSet，只整理工作集，不杀进程。

## W2 新增

- 加速球页接入深度加速：轻度 / 标准 / 全力三档，默认“标准”。
- 新服务 NaiwaWorkbenchBoost：服务端、管道客户端、诊断、安装 / 修复 / 启动入口。
- 管道协议：ping / stats / deep_boost；服务未安装或不可用时，深度加速自动降级为普通加速，并在页面上说明原因。
- 普通加速和深度加速都放到 QtConcurrent 里执行，不阻塞界面；执行期间按钮进入忙碌态。
- 服务名、管道名、日志目录、服务显示名全部改为奶娃工作台；不再使用 AccelBallBoost / JSQ_DEEP_PIPE。
- 悬浮球三档启动方式与开关状态持久化；关闭主界面后悬浮球可独立保留。
- 禁用按钮有独立样式；力度选择、服务状态、结果文案都在加速球页。
- 加速球默认皮肤为奶娃；首版只有这一套皮肤，后续多皮肤在 ball.skin 上扩展。
- 设置 → 外观：默认使用内置奶娃背景，暗度默认 45%；也可选择本地图片，图片复制到数据目录，原图移动也不影响。
- 侧栏和设置页明确提示：功能本地运行，只有连接校园网和检查更新会联网。
- 新增双击启动 bat，自动设置 Qt PATH；带参数运行时保留控制台，方便自检。
- 应用图标：用户提供的奶娃图标统一用于侧栏、窗口、托盘和 exe；资源缺失时代码画兜底。
- 内置背景：assets/naiva-background.jpg 打进 qrc，不选图时自动使用；恢复默认只清自定义图。

## W2.3 新增

- 加速球迁移旧奶娃皮肤：idle / hover、跳舞 / 笑动画、拖动抛掷物理、双击加速、右键动画 / 声音 / 气泡菜单；皮肤资源随构建复制到 exe 旁 resources/skin_naiva。
- 总览四张功能卡只进页面；问候用户名可点击修改，名字带下划线，设置页有同一个改名入口。
- 悬浮球右键“加速球设置”打开 BallSettingsDialog，不再跳工作台设置。
- 服务部署到 C:\ProgramData\NaiwaWorkbenchBoost\service；安装时复制 exe 和 Qt6Core / Qt6Gui / Qt6Widgets / Qt6Network 四个 DLL，开发目录不再缺 DLL。
- 奶娃鼠标：17 个状态预览、一键启用 / 恢复、HKCU 原始值备份、上游 GitHub releases 检查（打开 30 秒自动一次 + 手动检查）。
- 光标素材来自上游 naiwa-cursors；17 个 .cur 和预览图打进 qrc。
- 截图：captures/W2.3/overview.png、ball.png、ball-skin.png、ball-settings.png、cursor.png、settings.png。

## W3 新增

- C 盘清理从旧加速球原样迁入：容量条、占用最大的目录、按软件/风险分组的清理决策清单、隔离区、忽略清单。
- 扫描只在打开 C 盘清理页时启动，切页不重复扫；页内“重新扫描”“深度追查大目录”仍可手动触发。
- 规则文件 resources/清理规则.json 随构建复制；删除走安全通道：TEMP 白名单、System32 拒绝、Program Files 强制隔离，不直接删不可判定的用户文件。
- 清理页表格 / 树改为深色样式，页脚改为奶娃工作台；新增 --clean-selftest（10 项）与 captures/W3 截图。

## W4 新增

- 剪贴板历史从旧加速球迁入：ClipStore（SQLite/WAL）、ClipListener（常驻监听）、ClipWindow（搜索、来源/类型/时间筛选、收藏、置顶、敏感遮罩、删除、清空）。
- 首次启动自动导入旧库 %APPDATA%\加速球\clipboard\剪贴板.db；逐条 INSERT OR IGNORE，不覆盖新库，成功后写 clipboard.legacy_imported，重复启动不重复导入。
- 配置键 clipboard.listen_mode / max_items / capture_images / capture_files / mark_sensitive / legacy_imported；默认常驻、500 条、敏感内容自动标记。
- 侧栏可收起，固定区与“总览、设置与关于”分开；总览卡片可右键固定到侧栏。
- 设置 → 外观增加白天 / 夜间 / 跟随时间；设置页新增“版本更新”，检查 Gitee naiwa-workbench 的 releases/latest，只有点检查时才联网。
- 截图：captures/W4/clipboard.png；新增 --clip-selftest（W4 为 9 项，W5 扩到 15 项）。
- W5 已把旧库导入扩展为多库合并：APPDATA、Qt v1.1.0.0、Python v1.0.5.2 三套旧库共 315 条；W4 当时只导入了 APPDATA 的 1 条。

## W5 新增

- 菜单外框整体圆角（RoundedMenu + 半透明原生窗口），功能页统一“← 返回”并支持 Esc；侧栏改为卡片式导航 + 线稿图标，可折叠为图标栏，固定区仍与“总览、设置与关于”分开。
- 设置页加入“版本更新”，原来的“UI 参考”已删；浅色模式的下拉箭头、数字框上下按钮和菜单/侧栏对比度一并调整。
- 深度加速服务部署改为独立目录：复制 exe + 5 个必需 Qt DLL（Core/Gui/Widgets/Network/Sql）+ 可选 Concurrent + platforms/styles/sqldrivers 插件 + VC 运行库；W5.1 收窄为只带 6 个 Qt DLL，不再复制 Qt SDK bin 全量；新增 --service-deploy-selftest，真实 SCM 安装仍需管理员 UAC。
- 光标大小改为安装时按 32–192px 生成单帧 .cur，保留原热点；未启用也能先调大小；光标页只保留来源说明，不再写“已获作者同意”。
- 剪贴板默认上限 2000 条（100–20000 可改）；召唤快捷键可在剪贴板页明确开启/关闭、改键，关闭后不注册全局热键；召唤方式可选“小剪切板（最近 20 条）”或“工作台剪贴板页”；小剪切板置顶显示，点到别处自动收起。
- 旧剪贴板合并导入：APPDATA、旧 Qt v1.1.0.0、旧 Python v1.0.5.2 三套库，去重后生产库 315 条；不导入 build/Release 的测试库；导入标记为 clipboard.legacy_import_version=2。
- 便携包：packaging/build-portable.ps1、packaging/NaiwaWorkbench.iss、packaging/README.md；便携包内会跑 workbench / service-deploy / clip 三项自检。已生成 dist/Zip/NaiwaWorkbench-portable-v1.0.0.0.zip；解压后 workbench 11/11、service-deploy 8/8、clip 15/15、clean 10/10。
- 发布目录约定：便携 zip 只放 dist/Zip，安装包只放 dist/Setup；dist/NaiwaWorkbench 是临时打包目录，不对外。
- 截图：captures/W5 的 overview、ball、ball-skin、ball-settings、clean、clipboard、cursor、settings、settings-clipboard、clipboard-popup；hotkey-live.png、hotkey-open.png、hotkey-closed.png 是 2560×1600 桌面实测图（弹出与点外收起）。

## W5.1 新增

- 固定区右键可“从侧栏移除”，网络与设置也能固定；侧栏收起按钮固定 28×28、圆角 14、无焦点框，折叠前后都是圆形。
- 剪贴板设置整体搬进剪贴板页：历史上限、召唤快捷键（含开启/关闭）、召唤方式、小窗位置、加速球入口集中在一张两列网格里；设置页不再重复放一份。
- 小剪切板标题条可拖动；位置默认跟随鼠标，可切屏幕右下角；仍只加载最近 20 条，点到别处自动收起。
- 深度加速服务依赖收窄为 Core/Gui/Widgets/Network/Sql 五个必需 Qt DLL，加可选 Concurrent，共 6 个；不再把 Qt SDK bin 里的 122 个 DLL 全搬进服务目录。
- 旧版 AccelBallBoost 服务已清理，工作台现在注册并使用自己的 NaiwaWorkbenchBoost 服务；旧版入口和数据不再保留。代码仍保留旧服务探测，只用于兼容还没清理的机器。
- 安装包的深度加速服务任务默认勾选“安装深度加速服务”，用户可取消；取消后仍可从托盘菜单手动安装。本次安装保持默认勾选，服务已注册并随开机启动。
- 总览“常用”改“功能”，删“六类”面板，六张功能卡按 3×2 排列，校园网与设置作为入口；加速球卡片补了悬浮、菜单、气泡、动画和深度加速说明。
- 加速球设置的动画预览补说明：四种预览都在球上播放，不改皮肤和开关；四个按钮都有 tooltip。
- 光标上游检查先走系统代理，代理失败再自动直连重试；设置页检查更新同样先系统代理、失败再直连。不强制 NoProxy，开 VPN 和不开 VPN 都能查。
- 新增 --cursor-apply-selftest：按 192 px 启用、检查注册表指向、CUR 帧宽、17 个状态文件，再完整还原 17 个角色（包括 IBeam/Crosshair/Person/Pin）并确认注册表大小回 32 逻辑 px；150% 缩放下实际按 48 px 装回。
- 滚动条增加 hover / pressed 反馈：深色 handle #343946，悬停 #4B5263，按下 #F5C451；浅色也有对应配色。
- 侧栏版本标签升 W5.1；功能页“← 返回”与 Esc 继续保留。
- 安装版已用 Inno Setup 6.7.3 重新编译并覆盖安装：dist/Setup/NaiwaWorkbench-1.0.0.0-setup.exe，安装到 E:\自制实用小工具\安装版本\奶娃工作台（安装器默认仍是 {autopf}，本机用 /DIR 覆盖）；旧版加速球已用 packaging/清理旧加速球.cmd 清理，安装器默认勾选深度服务，NaiwaWorkbenchBoost 已注册。

## V06 细节新增

- 加速球右键菜单新增“打开小剪切板”，默认开启；剪贴板页可关闭，关闭后菜单项立即消失。
- 召唤快捷键改为行内“开启/关闭”二选一；关闭时输入框、恢复默认、召唤方式置灰，小窗位置保留，重启保持关闭。
- 总览移除“设置与关于”卡片，剩 5 张卡，校园网卡跨两列；设置入口保留在侧栏和托盘。

## V05 文件转换板块

- 左侧新增“文件转换”入口：一批文件丢进去，自动识别真实类型，整批选一个目标就能转，全程本机完成，不上传文件。
- 支持图片（JPG/PNG/WEBP/BMP）、音视频（内置 FFmpeg：转码、抽音轨、逐帧导出）、PDF（合并、图片转 PDF、渲染预览）、Office 文档（走本机 WPS/Office COM，缺了回退 LibreOffice 便携插件）、压缩包（tar/zip/7z 解包与打包）。
- 空状态只有一个大拖放区，投喂之后才长出队列、设置和输出面板；缺插件在点“开始转换”那一步才提示，插件能在应用内下载、取消、删除，默认便携装到软件目录下的 plugins。
- 启动 30 秒后后台检测本机 Office/WPS、FFmpeg、Windows tar、qpdf 能力；所有下拉框禁滚轮改值。
- qpdf 负责 PDF 无损合并（合并后页内文字仍可选中）；没装时按图片栅格合并，文字不可选。插件下载框里写明：qpdf 偶尔会卡在安装那一步，卡住超过 3 分钟退出工作台重开再装一次，多试几次一般都能装上。
- 本版修掉一处旧问题：加速球设置页（QDialog 当页面用）在工作台显示时会自己冒出来，在文件转换页右下角露出一条 560×30 的黑杠；现在外面套一层普通 QWidget 当页面，可见性交回 QStackedWidget 管。
- 自检：--convert-selftest 21 项全 PASS，--workbench-selftest 11 项全 PASS。

## 校园网板块（开发版新增）

- 侧栏固定项和总览入口都叫“连接校园网”，页面内嵌在工作台里，不再打开旧版 CampusWindow。
- 状态卡显示当前 WiFi、认证状态、上次尝试和最近日志；一键连接会切到指定校园 WiFi、探测门户并提交认证，最后再探一次外网确认。
- 支持多门户：内置“四川水利职业技术学院”，可添加、编辑、删除自定义门户；账号、WiFi 名称按门户保存。
- 密码可明文或 DPAPI 加密（CryptProtectData，仅本机当前用户可解），默认引导加密；日志只记门户和结果，不记密码。
- 开机自动登录沿用 campus.auto_login：启动 9 秒后若已有账号密码，后台尝试一次，不阻塞工作台启动。
- 页面强调色使用奶娃黄（深色 #F5C451 / 浅色 #A96300）；本轮先用 启动奶娃工作台.bat 验收，用户确认后才重新打包和更新安装版。

## 打开与调试

双击 `启动奶娃工作台.bat` 即可打开；它会自动把 Qt 6.8.3 的 bin 目录加进 PATH。

- 找不到 exe 或 Qt DLL 时，窗口会停住并给出路径，不会一闪而过。
- 带参数运行会保留控制台，方便看自检结果：`启动奶娃工作台.bat --workbench-selftest`
- 已有 `run-workbench.cmd` 仍然可用，适合脚本调用。

## 运行

构建目录：build。

    # 配置（只需一次；按本机 Qt 路径调整）
    D:/EXE/Programming/mingw64/bin/cmake.exe -S . -B build -G "Visual Studio 17 2022" -A x64 -DCMAKE_PREFIX_PATH=E:/EXE/Programming/Qt/6.8.3/msvc2022_64

    # 构建
    D:/EXE/Programming/mingw64/bin/cmake.exe --build build --config Release --parallel 8

    # 改了带 Q_OBJECT 的头文件后，若出现 LNK2019，先全量重建
    D:/EXE/Programming/mingw64/bin/cmake.exe --build build --config Release --clean-first --parallel 8

运行前让 Qt 的 bin 目录在 PATH 中，或把 Qt DLL 部署到 exe 旁：

    $env:PATH = "E:\EXE\Programming\Qt\6.8.3\msvc2022_64\bin;" + $env:PATH
    .\build\Release\NaiwaWorkbench.exe

无 GUI 自检：

    .\build\Release\NaiwaWorkbench.exe --workbench-selftest
    # 结果：%LOCALAPPDATA%\NaiwaWorkbench\workbench-selftest.txt

    .\build\Release\NaiwaWorkbench.exe --service-selftest
    # 结果：%LOCALAPPDATA%\NaiwaWorkbench\service-selftest.txt

    .\build\Release\NaiwaWorkbench.exe --deep-selftest
    # 结果：%LOCALAPPDATA%\NaiwaWorkbench\deep-selftest.txt

普通加速自检（会调整其他进程工作集，可能短暂卡顿）：

    .\build\Release\NaiwaWorkbench.exe --boost-selftest
    # 结果：%LOCALAPPDATA%\NaiwaWorkbench\boost-selftest.txt

关闭销毁 / 托盘重建自检：

    .\build\Release\NaiwaWorkbench.exe --shell-selftest
    # 结果：%LOCALAPPDATA%\NaiwaWorkbench\shell-selftest.txt（3 项）

光标安装 / 还原自检（会临时改 HKCU，结束自动还原）：

    .\build\Release\NaiwaWorkbench.exe --cursor-selftest
    # 结果：%LOCALAPPDATA%\NaiwaWorkbench\cursor-selftest.txt（41 项）

C 盘清理规则 / 安全通道自检（dry-run，不动真实文件）：

    .\build\Release\NaiwaWorkbench.exe --clean-selftest
    # 结果：%LOCALAPPDATA%\NaiwaWorkbench\clean-selftest.txt（10 项）

剪贴板库 / 旧库导入自检（临时库，不动生产数据）：

    .\build\Release\NaiwaWorkbench.exe --clip-selftest
    # 结果：%LOCALAPPDATA%\NaiwaWorkbench\clip-selftest.txt（15 项）

便携包服务依赖自检（部署到临时目录，不写 SCM）：

    .\build\Release\NaiwaWorkbench.exe --service-deploy-selftest
    # 结果：%LOCALAPPDATA%\NaiwaWorkbench\service-deploy-selftest.txt（8 项）

光标启用 / 还原自检（按 64 px 生成，结束还原系统光标）：

    .\build\Release\NaiwaWorkbench.exe --cursor-apply-selftest
    # 结果：%LOCALAPPDATA%\NaiwaWorkbench\cursor-apply-selftest.txt（8 项）

光标上游检查（只连 GitHub，失败会回退 releases 页面）：

    .\build\Release\NaiwaWorkbench.exe --cursor-update-selftest
    # 结果：%LOCALAPPDATA%\NaiwaWorkbench\cursor-update-selftest.txt

截图（会创建目录）：

    .\build\Release\NaiwaWorkbench.exe --capture "captures/W5.1"

## 截图

- [总览](captures/W5.1/overview.png)
- [加速球](captures/W5.1/ball.png)
- [悬浮球奶娃皮肤](captures/W5.1/ball-skin.png)
- [加速球设置](captures/W5.1/ball-settings.png)
- [C 盘清理](captures/W5.1/clean.png)
- [剪贴板历史](captures/W5.1/clipboard.png)
- [奶娃鼠标](captures/W5.1/cursor.png)
- [设置与关于](captures/W5.1/settings.png)
- [剪贴板设置（已搬到剪贴板页）](captures/W5.1/settings-clipboard.png)
- [小剪切板](captures/W5.1/clipboard-popup.png)
- [全局快捷键实测（桌面 2560×1600）](captures/W5/hotkey-live.png)

## 目录

    src/
      core/      配置、路径、日志、主题、内存、普通加速、深度加速、服务宿主、自启、剪贴板库/旧库导入
      services/  服务客户端、加速网关、WAV 播放、剪贴板监听
      ui/        工作台壳、背景、总览、加速球页、悬浮球、naiva 皮肤/动画、加速球设置、C 盘清理、剪贴板、光标页、设置、占位页
      main.cpp
    src/resources/skin_naiva/  奶娃皮肤与动画帧（构建后复制到 exe 旁）
    assets/      奶娃图标（PNG/ICO）、内置背景、图标源文件、17 个光标与预览
    resources.qrc、app.rc
    docs/任务工程文档/任务文档V01-奶娃工作台.md
    packaging/  便携包脚本、Inno Setup 源、打包说明
    CMakeLists.txt

## 数据

默认数据目录：%LOCALAPPDATA%\NaiwaWorkbench。

- config/配置.json
- logs/晴-YYYYMMDD.log
- cache/
- background/
- cursor/NaiwaCursors/<px>/（按光标大小生成的 .cur）、cursor/backup/previous.json（原始 17 个值）
- clipboard/剪贴板.db、clipboard/images/（导入后）、clean/、quarantine/

剪贴板已在 W4 接入，W5 默认上限改为 2000 条并加全局快捷键；库文件是 clipboard/剪贴板.db；首次启动会合并导入旧加速球库，完成后写 clipboard.legacy_imported=true、clipboard.legacy_import_version=2。快捷键和召唤方式在 clipboard.hotkey_enabled / hotkey / hotkey_target，只注册一个全局热键，不做常驻轮询。C 盘清理的缓存和隔离区也都在本地。奶娃鼠标已在 W2.3 接入。

W5.1 自检：workbench 11/11、shell 3/3、service 12/12、cursor 41/41（SKIP 注册表写入，已有备份）、cursor-apply 8/8、cursor-update PASS、clean 10/10、clip 15/15、service-deploy 8/8。剪贴板生产库 316 条；安装版 --service-selftest 管道 ping service=NaiwaWorkbenchBoost pid=7896、stats avail=4684MB / 70%；--deep-selftest 得到 service_installed=1 running=1 healthy=1 path_ok=1、source=deep、released_mb=2427、cost_ms=3709。旧 AccelBallBoost 已删除。服务部署只带 6 个 Qt DLL，自检确认没有 Qt6WebEngineCore.dll。光标按 64 px 启用后注册表指向 NaiwaCursors/64/normal_select.cur，CUR 帧宽 64，还原后注册表回 32 逻辑 px，150% 缩放下系统光标为 48 px。上游检查先走系统代理，系统代理对 GitHub API 403 后自动直连成功，返回 v1.0.0。

## W5.1 边界

- 系统服务已在本机注册 SCM 并运行；安装/卸载仍需管理员 UAC。
- Inno Setup 6.7.3 已编译出 dist/Setup/NaiwaWorkbench-1.0.0.0-setup.exe；便携 zip 为 dist/Zip/NaiwaWorkbench-portable-v1.0.0.0.zip。安装版已在管理员会话安装到 E:\自制实用小工具\安装版本\奶娃工作台，服务已注册；便携包仍不写系统服务。
- 剪贴板已导入 315 条，但没有做长时间常驻监听 / 大图片 / 大文件压力测试；C 盘清理没有在真实用户文件上删除或还原。
- 设置页“检查更新”仍接 Gitee naiwa-workbench；仓库未发版时 404 显示检查失败，不谎报最新。
- 旧加速球程序/数据/旧服务已删除，安装包和 zip 保留：加速球-QT版/dist/安装包/AccelBall-Setup-v1.1.0.0.exe、加速球/release/安装包、加速球/release/zip。
- 17 个光标素材的授权记录保留在发布说明；工作台鼠标页不再重复写“已获作者同意”。
- 深度加速走新服务 NaiwaWorkbenchBoost；旧服务已删除，不再依赖旧版。
- 小剪切板默认在鼠标位置，屏幕右下角模式在 150% 缩放下已按 availableGeometry 留 24 px，但多显示器负坐标场景还需实机补测。
- GitHub / Gitee 上传暂缓；L-4 美化暂停；深色模式后置项已由主题替换。

## 备注

- 普通加速会调整其他进程的工作集，可能造成短暂卡顿；不结束进程、不改启动项。
- 深度加速会清系统缓存；没有管理员服务时只做普通加速，不假装成功。
- 关闭行为默认“关闭到托盘并销毁界面”；从托盘重开时重建。设置里可改为隐藏保留界面，或直接退出。
- 单实例名称：NaiwaWorkbench-single。
