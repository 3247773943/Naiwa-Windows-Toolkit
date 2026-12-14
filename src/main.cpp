// 备忘：main 只做启动装配、单实例、自检和截图参数；页面逻辑在 WorkbenchWindow。
#include "core/autostart.h"
#include "core/boost.h"
#include "core/clean_exec.h"
#include "core/clean_rules.h"
#include "core/clip_hotkey.h"
#include "core/clip_import.h"
#include "core/clip_store.h"
#include "core/config.h"
#include "core/cursor_theme.h"
#include "core/cursor_update.h"
#include "core/deep_boost.h"
#include "core/log.h"
#include "core/memory_monitor.h"
#include "core/meminfo.h"
#include "core/paths.h"
#include "core/projector_paths.h"
#include "core/backup.h"
#include "core/service_host.h"
#include "core/storage_scan.h"
#include "core/theme.h"
#include "core/update_checker.h"
#include "core/update_install.h"
#include "core/version.h"
#include "services/boost_gateway.h"
#include "services/convert/archive_engine.h"
#include "services/convert/capability_scanner.h"
#include "services/convert/ffmpeg_engine.h"
#include "services/convert/format_registry.h"
#include "services/convert/image_engine.h"
#include "services/convert/output_naming.h"
#include "services/convert/pdf_engine.h"
#include "services/convert/pdf_render.h"
#include "services/convert/presets.h"
#include "services/deep_client.h"
#include "services/junkscan.h"
#include "services/projector/adb_client.h"
#include "services/projector/projector_types.h"
#include "services/projector/scrcpy_engine.h"
#include "ui/brand.h"
#include "ui/no_wheel_filter.h"
#include "ui/workbench_window.h"

#include <QApplication>
#include <QCoreApplication>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QFont>
#include <QImage>
#include <QImageReader>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QLocalServer>
#include <QLocalSocket>
#include <QPainter>
#include <QCryptographicHash>
#include <QProcess>
#include <QPushButton>
#include <QStringList>
#include <QSystemTrayIcon>
#include <QTemporaryDir>
#include <QThread>
#include <QTimer>

#include <atomic>
#include <cstdio>
#include <thread>

#include <windows.h>
#include <shellapi.h>

namespace {

// 提醒（Qt）：SCM 传进来的命令行是 ANSI，中文路径会乱码，统一从 GetCommandLineW 重新取。
QStringList wideArguments() {
    int count = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &count);
    QStringList args;
    if (argv == nullptr) {
        return args;
    }
    for (int i = 0; i < count; ++i) {
        args << QString::fromWCharArray(argv[i]);
    }
    LocalFree(argv);
    return args;
}

int runServiceSelfTest() {
    QStringList report;
    int failed = 0;
    auto check = [&report, &failed](bool ok, const QString& name, const QString& detail) {
        report << (ok ? QStringLiteral("PASS ") : QStringLiteral("FAIL ")) + name +
                      (detail.isEmpty() ? QString() : QStringLiteral("  ") + detail);
        if (!ok) {
            ++failed;
        }
    };

    using namespace deep_boost;
    const auto gentle = planFor(QStringLiteral("gentle"));
    const auto standard = planFor(QStringLiteral("standard"));
    const auto full = planFor(QStringLiteral("full"));
    check(gentle.size() == 2 && standard.size() == 2 && full.size() == 4,
          QStringLiteral("力度方案数量"),
          QStringLiteral("gentle=%1 standard=%2 full=%3").arg(gentle.size()).arg(standard.size()).arg(full.size()));
    check(defaultStrength() == QStringLiteral("standard"), QStringLiteral("默认力度"), defaultStrength());
    check(statusText(0).contains(QStringLiteral("成功")), QStringLiteral("状态文案成功"), statusText(0));
    check(statusText(0xC0000061).contains(QStringLiteral("权限")), QStringLiteral("状态文案权限"),
          statusText(0xC0000061));
    const int cacheMB = systemCacheMB();
    check(cacheMB >= 0, QStringLiteral("系统缓存估算"), QStringLiteral("%1 MB").arg(cacheMB));

    DeepBoostResult sample;
    sample.elevated = true;
    sample.availBeforeMB = 1000;
    sample.availAfterMB = 1400;
    sample.percentBefore = 80;
    sample.percentAfter = 75;
    sample.cacheBeforeMB = 900;
    sample.cacheAfterMB = 700;
    sample.strength = QStringLiteral("standard");
    sample.costMs = 1234;
    sample.steps.append({QStringLiteral("清已修改页列表"), QStringLiteral("成功"), true});
    const DeepBoostResult back = DeepBoostResult::fromJson(sample.toJson());
    check(back.availAfterMB == 1400 && back.freedMB() == 400 && back.cacheFreedMB() == 200 &&
              back.steps.size() == 1 && back.steps.first().ok && back.strength == QStringLiteral("standard"),
          QStringLiteral("深度结果 JSON 往返"),
          QStringLiteral("freed=%1 cache=%2 steps=%3").arg(back.freedMB()).arg(back.cacheFreedMB()).arg(back.steps.size()));

    check(deep_client::expectedServicePath().endsWith(QStringLiteral(" --service")),
          QStringLiteral("服务路径带 --service"), deep_client::expectedServicePath());
    check(deep_client::sameBinaryPath(QStringLiteral("C:/A/B.exe"), QStringLiteral("c:/a/b.exe")),
          QStringLiteral("路径比较忽略大小写"), QString());

    const QString pipe = QStringLiteral(R"(\\.\pipe\NaiwaWorkbenchSelfTest-%1)").arg(GetCurrentProcessId());
    qputenv("NAIWA_DEEP_PIPE", pipe.toUtf8());
    std::atomic_bool stop{false};
    std::thread server([&stop, &pipe]() { service_host::runPipeLoop(&stop, pipe); });

    QJsonObject ping;
    for (int i = 0; i < 40 && ping.isEmpty(); ++i) {
        QThread::msleep(50);
        ping = deep_client::pipeRequest(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("ping")}}, 300);
    }
    check(ping.value(QStringLiteral("ok")).toBool() &&
              ping.value(QStringLiteral("service")).toString() == service_host::serviceName(),
          QStringLiteral("管道 ping"),
          QStringLiteral("service=%1 pid=%2").arg(ping.value(QStringLiteral("service")).toString())
              .arg(ping.value(QStringLiteral("pid")).toInt()));

    const QJsonObject stats = deep_client::pipeRequest(
        QJsonObject{{QStringLiteral("cmd"), QStringLiteral("stats")}}, 1500);
    check(stats.value(QStringLiteral("ok")).toBool() && stats.value(QStringLiteral("avail_mb")).toInt() > 0,
          QStringLiteral("管道 stats"),
          QStringLiteral("avail=%1MB percent=%2%").arg(stats.value(QStringLiteral("avail_mb")).toInt())
              .arg(stats.value(QStringLiteral("percent")).toInt()));

    const QJsonObject unknown = deep_client::pipeRequest(
        QJsonObject{{QStringLiteral("cmd"), QStringLiteral("不存在的命令")}}, 1500);
    check(!unknown.value(QStringLiteral("ok")).toBool() && !unknown.value(QStringLiteral("error")).toString().isEmpty(),
          QStringLiteral("未知命令拒绝"), unknown.value(QStringLiteral("error")).toString());

    stop.store(true);
    service_host::wakePipe(pipe);
    server.join();
    qunsetenv("NAIWA_DEEP_PIPE");
    check(true, QStringLiteral("管道线程退出"), QStringLiteral("wake 后正常 join"));

    QFile file(QDir(paths::dataDir()).filePath(QStringLiteral("service-selftest.txt")));
    if (file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        report << QStringLiteral("----") << QStringLiteral("version=%1").arg(QString::fromLatin1(app::VERSION))
               << QStringLiteral("failed=%1").arg(failed);
        file.write(report.join(QLatin1Char('\n')).toUtf8());
    }
    return failed == 0 ? 0 : 1;
}

int runServiceDeploySelfTest() {
    QTemporaryDir temp;
    QStringList report;
    int failed = 0;
    auto check = [&report, &failed](bool ok, const QString& name, const QString& detail) {
        report << (ok ? QStringLiteral("PASS ") : QStringLiteral("FAIL ")) + name +
                      (detail.isEmpty() ? QString() : QStringLiteral("  ") + detail);
        if (!ok) {
            ++failed;
        }
    };
    if (!temp.isValid()) {
        return 1;
    }
    const QString target = QDir(temp.path()).filePath(QStringLiteral("service"));
    QString message;
    const bool deployed = deep_client::deployServiceFilesTo(target, &message);
    check(deployed, QStringLiteral("部署返回成功"), message);
    check(QFileInfo::exists(QDir(target).filePath(QStringLiteral("NaiwaWorkbenchBoost.exe"))),
          QStringLiteral("服务 exe"), target);
    const QStringList required = {
        QStringLiteral("Qt6Core.dll"), QStringLiteral("Qt6Gui.dll"),
        QStringLiteral("Qt6Widgets.dll"), QStringLiteral("Qt6Network.dll"),
        QStringLiteral("Qt6Sql.dll"),
    };
    QStringList missing;
    for (const QString& dll : required) {
        if (!QFileInfo::exists(QDir(target).filePath(dll))) {
            missing << dll;
        }
    }
    check(missing.isEmpty(), QStringLiteral("五个 Qt DLL"), missing.join(QStringLiteral("、")));
    check(QFileInfo::exists(QDir(target).filePath(QStringLiteral("platforms/qwindows.dll"))),
          QStringLiteral("platforms/qwindows.dll"), QString());
    check(QFileInfo::exists(QDir(target).filePath(QStringLiteral("sqldrivers/qsqlite.dll"))),
          QStringLiteral("sqldrivers/qsqlite.dll"), QString());
    const int qtCount = QDir(target).entryList({QStringLiteral("Qt6*.dll")}, QDir::Files).size();
    check(qtCount >= 5 && qtCount <= 6, QStringLiteral("Qt DLL 数量"), QStringLiteral("%1 个").arg(qtCount));
    check(!QFileInfo::exists(QDir(target).filePath(QStringLiteral("Qt6WebEngineCore.dll"))),
          QStringLiteral("不复制无关 Qt DLL"), QString());
    check(message.contains(QStringLiteral("服务依赖已部署")), QStringLiteral("部署文案"), message);

    QFile file(QDir(paths::dataDir()).filePath(QStringLiteral("service-deploy-selftest.txt")));
    if (file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        report << QStringLiteral("----") << QStringLiteral("version=%1").arg(QString::fromLatin1(app::VERSION))
               << QStringLiteral("failed=%1").arg(failed);
        file.write(report.join(QLatin1Char('\n')).toUtf8());
    }
    return failed == 0 ? 0 : 1;
}

int runSelfTest() {
    QTemporaryDir temp;
    if (!temp.isValid()) {
        return 1;
    }

    QStringList report;
    int failed = 0;
    auto check = [&report, &failed](bool ok, const QString& name) {
        report << (ok ? QStringLiteral("PASS ") : QStringLiteral("FAIL ")) + name;
        if (!ok) {
            ++failed;
        }
    };

    Config config(temp.filePath(QStringLiteral("config.json")));
    config.load();
    check(config.getBool(QStringLiteral("workbench.autostart")), QStringLiteral("默认工作台自启"));
    check(config.getBool(QStringLiteral("ball.enabled")), QStringLiteral("默认悬浮球打开"));
    check(config.getString(QStringLiteral("ball.start_mode")) == QStringLiteral("follow"),
          QStringLiteral("默认悬浮球跟随"));
    check(config.getString(QStringLiteral("clipboard.listen_mode")) == QStringLiteral("resident"),
          QStringLiteral("默认剪贴板常驻"));
    check(!config.getBool(QStringLiteral("cursor.enabled")), QStringLiteral("默认光标关闭"));
    check(config.getString(QStringLiteral("workbench.close_action")) == QStringLiteral("destroy_ui"),
          QStringLiteral("默认关闭销毁界面"));

    config.set(QStringLiteral("ball.x"), 321);
    config.save();
    Config reloaded(temp.filePath(QStringLiteral("config.json")));
    reloaded.load();
    check(reloaded.getInt(QStringLiteral("ball.x")) == 321, QStringLiteral("配置保存/读取"));

    const MemInfo mem = readMemInfo();
    check(mem.valid, QStringLiteral("内存状态读取"));
    check(mem.percent >= 0 && mem.percent <= 100, QStringLiteral("内存百分比范围"));

    check(!paths::dataDir().isEmpty(), QStringLiteral("数据目录路径"));
    paths::ensureDirs();
    check(QDir(paths::dataDir()).exists(), QStringLiteral("数据目录创建"));

    report << QStringLiteral("----");
    report << QStringLiteral("version=%1").arg(QString::fromLatin1(app::VERSION));
    report << QStringLiteral("failed=%1").arg(failed);

    QFile file(QDir(paths::dataDir()).filePath(QStringLiteral("workbench-selftest.txt")));
    if (file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        file.write(report.join(QLatin1Char('\n')).toUtf8());
    }
    return failed == 0 ? 0 : 1;
}

} // namespace

int runClipSelfTest() {
    QStringList lines;
    int failed = 0;
    const auto check = [&](bool ok, const QString& label, const QString& detail = QString()) {
        lines << (ok ? QStringLiteral("PASS ") : QStringLiteral("FAIL ")) + label
              + (detail.isEmpty() ? QString() : QStringLiteral(" | ") + detail);
        if (!ok) {
            ++failed;
        }
    };

    QTemporaryDir temp;
    check(temp.isValid(), QStringLiteral("临时目录可用"), temp.path());
    const QString dbPath = QDir(temp.path()).filePath(QStringLiteral("剪贴板.db"));
    ClipStore store(dbPath, 50, true);
    check(store.ok(), QStringLiteral("临时剪贴板库可打开"), store.error());

    const QString text = QStringLiteral("奶娃工作台剪贴板自检 Alpha 2026");
    const auto first = store.addText(text, QStringLiteral("self-test"));
    check(first.first, QStringLiteral("写入文本"));
    store.addText(text, QStringLiteral("self-test"));
    check(store.countMatching(QString(), false, false, QString(), QString(), 0) == 1,
          QStringLiteral("重复文本不新增记录"));
    const QVector<ClipItem> found = store.query(QStringLiteral("Alpha"), false, false,
                                                QString(), QString(), 0);
    check(found.size() == 1, QStringLiteral("关键字查询命中"), QString::number(found.size()));

    const auto phone = store.addText(QStringLiteral("联系电话 13800138000"), QStringLiteral("self-test"));
    const QVector<ClipItem> phoneItems = store.query(QStringLiteral("13800138000"), false, false,
                                                     QString(), QString(), 0);
    check(phone.first && phoneItems.size() == 1 && phoneItems.first().sensitive,
          QStringLiteral("手机号自动标记敏感"));

    bool favorite = false;
    check(!found.isEmpty() && store.toggleFavorite(found.first().id, &favorite) && favorite,
          QStringLiteral("收藏切换"));

    Config defaults(QDir(temp.path()).filePath(QStringLiteral("默认配置.json")));
    defaults.load();
    check(defaults.getInt(QStringLiteral("clipboard.max_items"), 0) == 2000,
          QStringLiteral("剪贴板默认上限 2000 条"),
          QString::number(defaults.getInt(QStringLiteral("clipboard.max_items"), 0)));
    check(defaults.getString(QStringLiteral("clipboard.hotkey")) == QStringLiteral("Ctrl+Alt+V"),
          QStringLiteral("默认快捷键 Ctrl+Alt+V"),
          defaults.getString(QStringLiteral("clipboard.hotkey")));
    check(defaults.getBool(QStringLiteral("clipboard.ball_menu"), false),
          QStringLiteral("默认加速球右键剪贴板开启"));
    defaults.set(QStringLiteral("clipboard.hotkey_enabled"), false);
    defaults.save();
    Config hotkeyPersisted(QDir(temp.path()).filePath(QStringLiteral("快捷键持久化.json")));
    hotkeyPersisted.load();
    hotkeyPersisted.set(QStringLiteral("clipboard.hotkey_enabled"), false);
    hotkeyPersisted.save();
    Config hotkeyReloaded(QDir(temp.path()).filePath(QStringLiteral("快捷键持久化.json")));
    hotkeyReloaded.load();
    check(!hotkeyReloaded.getBool(QStringLiteral("clipboard.hotkey_enabled"), true),
          QStringLiteral("关闭快捷键状态可持久化"));

    ClipHotkey hotkey;
    QString hotkeyError;
    check(hotkey.configure(false, QStringLiteral("Ctrl+Alt+V"), &hotkeyError) && !hotkey.registered(),
          QStringLiteral("关闭快捷键时不注册"));
    check(hotkey.configure(true, QStringLiteral("Ctrl+Alt+Shift+F12"), &hotkeyError) && hotkey.registered(),
          QStringLiteral("快捷键可注册并占住组合"), hotkeyError);
    bool hotkeyFired = false;
    QObject::connect(&hotkey, &ClipHotkey::activated, &hotkey, [&hotkeyFired] { hotkeyFired = true; });
    hotkey.triggerForTest();
    QElapsedTimer hotkeyClock;
    hotkeyClock.start();
    while (!hotkeyFired && hotkeyClock.elapsed() < 800) {
        QApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    check(hotkeyFired, QStringLiteral("WM_HOTKEY 能触发小剪切板信号"));
    hotkeyError.clear();
    check(!hotkey.configure(true, QStringLiteral("V"), &hotkeyError) && !hotkey.registered()
              && !hotkeyError.isEmpty(),
          QStringLiteral("无修饰键的快捷键被拒绝"), hotkeyError);

    const QString legacy = clip_import::legacyDbPath();
    if (QFileInfo::exists(legacy)) {
        Config config(QDir(temp.path()).filePath(QStringLiteral("导入配置.json")));
        config.load();
        config.set(QStringLiteral("clipboard.legacy_imported"), false);
        const clip_import::Result once = clip_import::importLegacy(&config, &store, legacy, true);
        check(once.ok, QStringLiteral("旧剪贴板库可导入"), once.message);
        const clip_import::Result twice = clip_import::importLegacy(&config, &store, legacy, true);
        check(twice.ok && twice.imported == 0, QStringLiteral("旧库重复导入不新增"),
              QStringLiteral("首次 %1，再次 %2").arg(once.imported).arg(twice.imported));
    } else {
        lines << QStringLiteral("SKIP 旧剪贴板库不存在 | ") + legacy;
    }

    lines << QStringLiteral("----") << QStringLiteral("version=%1").arg(QString::fromLatin1(app::VERSION))
          << QStringLiteral("failed=%1").arg(failed);
    QFile file(QDir(paths::dataDir()).filePath(QStringLiteral("clip-selftest.txt")));
    if (file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        file.write(lines.join(QLatin1Char('\n')).toUtf8());
    }
    return failed == 0 ? 0 : 1;
}

int runCursorApplySelfTest() {
    QStringList report;
    int failed = 0;
    const auto check = [&report, &failed](bool ok, const QString& name, const QString& detail = QString()) {
        report << QStringLiteral("%1 %2%3").arg(ok ? QStringLiteral("PASS") : QStringLiteral("FAIL"), name,
                                                   detail.isEmpty() ? QString() : QStringLiteral("  ") + detail);
        if (!ok) {
            ++failed;
        }
    };

    QString error;
    const bool installed = cursor_theme::install(&error, cursor_theme::kMaxSize);
    check(installed, QStringLiteral("按 192 px 启用"), error);
    const QString arrow = QDir::fromNativeSeparators(cursor_theme::currentArrowPath());
    check(cursor_theme::isInstalled(), QStringLiteral("注册表指向奶娃光标"), arrow);
    check(arrow.contains(QStringLiteral("NaiwaCursors/192/")), QStringLiteral("使用 192 px 目录"), arrow);
    QFile cur(arrow);
    QByteArray header;
    if (cur.open(QIODevice::ReadOnly)) {
        header = cur.read(8);
    }
    const int width = header.size() >= 8 ? static_cast<unsigned char>(header.at(6)) : 0;
    check(width == cursor_theme::kMaxSize, QStringLiteral("CUR 帧宽度"), QStringLiteral("%1 px").arg(width));

    QStringList missing;
    const QString dir = QDir(cursor_theme::installDir()).filePath(QStringLiteral("192"));
    for (const cursor_theme::Role& role : cursor_theme::roles()) {
        if (!QFileInfo::exists(QDir(dir).filePath(role.file))) {
            missing << role.file;
        }
    }
    check(missing.isEmpty() && cursor_theme::roles().size() == 17, QStringLiteral("17 个状态文件齐全"),
          missing.join(QStringLiteral("、")));

    const bool restored = cursor_theme::restore(&error);
    check(restored, QStringLiteral("还原系统光标"), error);
    check(!cursor_theme::isInstalled(), QStringLiteral("还原后不再指向奶娃光标"));
    check(cursor_theme::size() == 32, QStringLiteral("还原后大小回 32 px"),
          QStringLiteral("%1 px").arg(cursor_theme::size()));

    QFile file(QDir(paths::dataDir()).filePath(QStringLiteral("cursor-apply-selftest.txt")));
    if (file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        report << QStringLiteral("----") << QStringLiteral("version=%1").arg(QString::fromLatin1(app::VERSION))
               << QStringLiteral("failed=%1").arg(failed);
        file.write(report.join(QLatin1Char('\n')).toUtf8());
    }
    return failed == 0 ? 0 : 1;
}

int runCursorUpdateSelfTest() {
    // 提醒（网络）：这里跑和光标页同一条 Qt 网络路径，专门验证系统代理没把 GitHub 拦成 403。
    CursorUpdater updater;
    QString latest;
    QString url;
    QString message;
    bool ok = false;
    bool done = false;
    QEventLoop loop;
    QObject::connect(&updater, &CursorUpdater::finished, &loop,
                     [&](bool success, const QString& remote, const QString& page, const QString& text) {
                         ok = success;
                         latest = remote;
                         url = page;
                         message = text;
                         done = true;
                         loop.quit();
                     });
    QTimer::singleShot(30000, &loop, &QEventLoop::quit);
    updater.check();
    loop.exec();
    if (!done) {
        message = QStringLiteral("30 秒内没有收到结果。");
    }

    QStringList lines;
    lines << QStringLiteral("cursor-update-selftest")
          << (ok ? QStringLiteral("PASS ") : QStringLiteral("FAIL ")) + message
          << QStringLiteral("latest=%1").arg(latest)
          << QStringLiteral("url=%1").arg(url)
          << QStringLiteral("version=%1").arg(QString::fromLatin1(app::VERSION));
    QFile file(QDir(paths::dataDir()).filePath(QStringLiteral("cursor-update-selftest.txt")));
    if (file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        file.write(lines.join(QLatin1Char('\n')).toUtf8());
    }
    std::fprintf(stderr, "%s\n", lines.join(QLatin1Char('\n')).toUtf8().constData());
    return ok ? 0 : 1;
}


int runUpdateSelfTest() {
    UpdateChecker checker;
    UpdateInfo result;
    bool done = false;
    QEventLoop loop;
    QObject::connect(&checker, &UpdateChecker::finished, &loop, [&](const UpdateInfo& info) {
        result = info;
        done = true;
        loop.quit();
    });
    QTimer::singleShot(30000, &loop, &QEventLoop::quit);
    checker.check();
    loop.exec();
    if (!done) {
        result.error = QStringLiteral("30 秒内没有收到结果。");
    }

    const bool ok = done && result.ok && !result.tag.isEmpty();
    QStringList lines;
    lines << QStringLiteral("update-selftest")
          << (ok ? QStringLiteral("PASS ") : QStringLiteral("FAIL "))
                    + (ok ? QStringLiteral("查到最新版本 %1").arg(result.tag) : result.error)
          << QStringLiteral("latest=%1").arg(result.tag)
          << QStringLiteral("newer=%1").arg(result.newer ? QStringLiteral("yes") : QStringLiteral("no"))
          << QStringLiteral("url=%1").arg(result.url)
          << QStringLiteral("version=%1").arg(QString::fromLatin1(app::VERSION));
    QFile file(QDir(paths::dataDir()).filePath(QStringLiteral("update-selftest.txt")));
    if (file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        file.write(lines.join(QLatin1Char('\n')).toUtf8());
    }
    std::fprintf(stderr, "%s\n", lines.join(QLatin1Char('\n')).toUtf8().constData());
    return ok ? 0 : 1;
}

int runCursorSelfTest() {
    QStringList lines;
    int failed = 0;
    const auto check = [&](bool ok, const QString& label) {
        lines << (ok ? QStringLiteral("PASS ") : QStringLiteral("FAIL ")) + label;
        if (!ok) {
            ++failed;
        }
    };

    check(cursor_theme::roles().size() == 17, QStringLiteral("17 个光标角色"));
    for (const cursor_theme::Role& role : cursor_theme::roles()) {
        check(QFile::exists(QStringLiteral(":/cursors/") + role.file),
              QStringLiteral("内置 .cur：%1").arg(role.file));
        QString base = role.file;
        base.chop(4);
        check(QFile::exists(QStringLiteral(":/cursors/preview/") + base + QStringLiteral(".png")),
              QStringLiteral("预览图：%1").arg(base + QStringLiteral(".png")));
    }

    if (cursor_theme::isInstalled() || QFile::exists(cursor_theme::backupFile())) {
        lines << QStringLiteral("SKIP 注册表写入测试（已有光标备份或已启用）");
    } else {
        const QString before = cursor_theme::currentArrowPath();
        QString error;
        const bool installed = cursor_theme::install(&error);
        check(installed, QStringLiteral("安装奶娃光标") + (error.isEmpty() ? QString() : QStringLiteral("：") + error));
        check(cursor_theme::isInstalled(), QStringLiteral("安装后 Arrow 指向奶娃目录"));
        check(QFile::exists(QDir(cursor_theme::installDir()).filePath(QStringLiteral("normal_select.cur"))),
              QStringLiteral("安装目录含 normal_select.cur"));

        error.clear();
        const bool restored = cursor_theme::restore(&error);
        check(restored, QStringLiteral("还原系统光标") + (error.isEmpty() ? QString() : QStringLiteral("：") + error));
        check(!cursor_theme::isInstalled(), QStringLiteral("还原后不再指向奶娃目录"));
        check(cursor_theme::currentArrowPath() == before, QStringLiteral("还原后 Arrow 与原值一致"));
    }

    lines << QStringLiteral("----")
          << QStringLiteral("version=%1").arg(QString::fromLatin1(app::VERSION))
          << QStringLiteral("failed=%1").arg(failed);
    QFile file(QDir(paths::dataDir()).filePath(QStringLiteral("cursor-selftest.txt")));
    if (file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        file.write(lines.join(QLatin1Char('\n')).toUtf8());
    }
    return failed == 0 ? 0 : 1;
}

int runCleanSelfTest() {
    QStringList lines;
    int failed = 0;
    const auto check = [&](bool ok, const QString& label, const QString& detail = QString()) {
        lines << (ok ? QStringLiteral("PASS ") : QStringLiteral("FAIL ")) + label +
                     (detail.isEmpty() ? QString() : QStringLiteral("  ") + detail);
        if (!ok) {
            ++failed;
        }
    };

    QString error;
    const QVector<clean_rules::RuleGroup> groups =
        clean_rules::loadRules(clean_rules::defaultRulesPath(), &error);
    int itemCount = 0;
    for (const auto& group : groups) {
        itemCount += group.items.size();
    }
    check(!groups.isEmpty() && itemCount > 0, QStringLiteral("清理规则加载"),
          QStringLiteral("groups=%1 items=%2 %3").arg(groups.size()).arg(itemCount).arg(error));
    check(QFileInfo::exists(clean_rules::defaultRulesPath()), QStringLiteral("规则文件存在"),
          clean_rules::defaultRulesPath());

    QTemporaryDir temp;
    check(temp.isValid(), QStringLiteral("临时目录可用"), temp.path());
    const QString tempRoot = temp.path();
    check(clean_rules::isDeletablePath(tempRoot), QStringLiteral("TEMP 在永久删除白名单"), tempRoot);

    const QString systemRoot = qEnvironmentVariable("SystemRoot", QStringLiteral("C:/Windows"));
    const QString system32 = QDir(systemRoot).filePath(QStringLiteral("System32"));
    check(clean_rules::isForbiddenPath(system32), QStringLiteral("System32 被拦截"), system32);

    const QString programFiles = qEnvironmentVariable("ProgramFiles", QStringLiteral("C:/Program Files"));
    clean_rules::RuleItem rule;
    rule.id = QStringLiteral("selftest");
    rule.name = QStringLiteral("自检");
    rule.risk = clean_rules::RISK_GREEN;
    rule.channel = clean_rules::CHANNEL_DELETABLE;
    QString channelError;
    const QString channel = clean_rules::resolveChannel(programFiles, rule, &channelError);
    check(channel == clean_rules::CHANNEL_QUARANTINE, QStringLiteral("Program Files 强制隔离"),
          QStringLiteral("channel=%1 %2").arg(channel, channelError));

    const QString wechat = QStringLiteral("C:/Users/Public/Documents/WeChat Files/Alice");
    check(clean_rules::isWechatQqPath(wechat), QStringLiteral("微信 / QQ 路径识别"), wechat);

    const storage_scan::VolumeInfo volume = storage_scan::volumeInfo(QStringLiteral("C:/"));
    check(volume.valid && volume.total > 0, QStringLiteral("C 盘容量读取"),
          QStringLiteral("total=%1 free=%2").arg(volume.total).arg(volume.free));

    const junkscan::JunkReport cancelledJunk =
        junkscan::scan(false, clean_exec::ProgressFn(), []() { return true; });
    check(cancelledJunk.cancelled, QStringLiteral("扫描取消标志能传回界面"),
          QStringLiteral("cancelled=%1").arg(cancelledJunk.cancelled ? 1 : 0));

    const storage_scan::StorageReport storage = storage_scan::analyze(QStringLiteral("C:/"), 12000);
    check(storage.scanned && !storage.topDirs.isEmpty(), QStringLiteral("C 盘顶层目录统计"),
          QStringLiteral("dirs=%1 bytes=%2").arg(storage.topDirs.size()).arg(storage.scannedBytes));

    const QString probe = QDir(tempRoot).filePath(QStringLiteral("probe.txt"));
    QFile probeFile(probe);
    const bool probeWritten = probeFile.open(QIODevice::WriteOnly | QIODevice::Truncate) &&
                              probeFile.write("naiwa") == 5;
    probeFile.close();
    clean_exec::CleanItem item;
    item.ruleId = QStringLiteral("selftest");
    item.name = QStringLiteral("演练文件");
    item.path = probe;
    item.risk = clean_rules::RISK_GREEN;
    item.channel = clean_rules::CHANNEL_DELETABLE;
    QVector<clean_exec::CleanItem> probeItems;
    probeItems.append(item);
    const clean_exec::CleanReport dry =
        clean_exec::run(probeItems, QDir(tempRoot).filePath(QStringLiteral("quarantine")),
                        clean_exec::ProgressFn(), true);
    check(probeWritten && dry.ok == 1 && QFile::exists(probe), QStringLiteral("演练 dry-run 不落地"),
          QStringLiteral("ok=%1 failed=%2 exists=%3").arg(dry.ok).arg(dry.failed).arg(QFile::exists(probe)));

    lines << QStringLiteral("----") << QStringLiteral("version=%1").arg(QString::fromLatin1(app::VERSION))
          << QStringLiteral("failed=%1").arg(failed);
    QFile file(QDir(paths::dataDir()).filePath(QStringLiteral("clean-selftest.txt")));
    if (file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        file.write(lines.join(QLatin1Char('\n')).toUtf8());
    }
    return failed == 0 ? 0 : 1;
}

int runProjectorSelfTest() {
    QStringList lines;
    int failed = 0;
    const auto check = [&](bool ok, const QString& label, const QString& detail = QString()) {
        lines << (ok ? QStringLiteral("PASS ") : QStringLiteral("FAIL ")) + label +
                     (detail.isEmpty() ? QString() : QStringLiteral("  ") + detail);
        if (!ok) {
            ++failed;
        }
    };

    const QString adb = projector_paths::adbPath();
    const QString scrcpy = projector_paths::scrcpyPath();
    check(!adb.isEmpty() && QFileInfo::exists(adb), QStringLiteral("adb.exe 已内置"), adb);
    check(!scrcpy.isEmpty() && QFileInfo::exists(scrcpy), QStringLiteral("scrcpy.exe 已内置"), scrcpy);
    check(projector_paths::toolsReady(), QStringLiteral("投屏运行环境完整"),
          projector_paths::toolsDir());

    const projector::AdbResult version = projector::AdbClient::version();
    check(version.ok && version.output.contains(QStringLiteral("Android Debug Bridge")),
          QStringLiteral("adb version"), version.output.left(80));

    QProcess scrcpyProbe;
    scrcpyProbe.setProgram(scrcpy);
    scrcpyProbe.setArguments({QStringLiteral("--version")});
    scrcpyProbe.setWorkingDirectory(projector_paths::scrcpyDir());
#ifdef Q_OS_WIN
    scrcpyProbe.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments* args) {
        args->flags |= CREATE_NO_WINDOW;
    });
#endif
    scrcpyProbe.start();
    bool scrcpyStarted = scrcpyProbe.waitForStarted(5000);
    if (scrcpyStarted) {
        scrcpyProbe.waitForFinished(8000);
    }
    const QString scrcpyOut = QString::fromUtf8(scrcpyProbe.readAllStandardOutput()).trimmed();
    check(scrcpyStarted && scrcpyProbe.exitStatus() == QProcess::NormalExit &&
              scrcpyProbe.exitCode() == 0 && !scrcpyOut.isEmpty(),
          QStringLiteral("scrcpy --version"), scrcpyOut.left(80));

    projector::Params params;
    params.fps = 144;
    params.bitrate = 8000000;
    params.maxSize = 1920;
    params.turnScreenOff = true;
    params.osdFps = true;
    const QStringList base = projector::ScrcpyEngine::buildArgs(
        QStringLiteral("SERIAL"), params, QStringLiteral("奶娃投屏 - 自检"), scrcpy);
    const auto hasPair = [](const QStringList& list, const QString& key, const QString& value) {
        for (int i = 0; i + 1 < list.size(); ++i) {
            if (list.at(i) == key && list.at(i + 1) == value) return true;
        }
        return false;
    };
    check(base.value(0) == scrcpy && hasPair(base, QStringLiteral("-s"), QStringLiteral("SERIAL")) &&
              hasPair(base, QStringLiteral("--max-fps"), QStringLiteral("144")) &&
              hasPair(base, QStringLiteral("--video-bit-rate"), QStringLiteral("8000000")) &&
              hasPair(base, QStringLiteral("--max-size"), QStringLiteral("1920")),
          QStringLiteral("投屏参数帧率/码率/分辨率"));
    check(base.contains(QStringLiteral("--audio-source=output")) &&
              base.contains(QStringLiteral("--keyboard=disabled")) &&
              base.contains(QStringLiteral("--no-clipboard-autosync")) &&
              base.contains(QStringLiteral("--print-fps")) && base.contains(QStringLiteral("-S")),
          QStringLiteral("仅电脑声音 / 键盘禁用 / OSD / 熄屏"));

    projector::Params phone = params;
    phone.audio = projector::AudioMode::PhoneOnly;
    const QStringList phoneArgs = projector::ScrcpyEngine::buildArgs(
        QStringLiteral("SERIAL"), phone, QString(), scrcpy);
    check(phoneArgs.contains(QStringLiteral("--no-audio")),
          QStringLiteral("仅手机声音使用 --no-audio"));

    projector::Params both = params;
    both.audio = projector::AudioMode::Both;
    const QStringList bothArgs = projector::ScrcpyEngine::buildArgs(
        QStringLiteral("SERIAL"), both, QString(), scrcpy);
    check(bothArgs.contains(QStringLiteral("--audio-source=playback")) &&
              bothArgs.contains(QStringLiteral("--audio-dup")),
          QStringLiteral("电脑+手机使用 audio-dup"));

    const QJsonObject defaults = Config::defaults().value(QStringLiteral("projector")).toObject();
    check(defaults.value(QStringLiteral("audio_mode")).toString() == QStringLiteral("pc_only") &&
              defaults.value(QStringLiteral("window_mode")).toString() == QStringLiteral("embedded") &&
              defaults.value(QStringLiteral("fps")).toInt() == 60,
          QStringLiteral("投屏器默认配置"));

    lines << QStringLiteral("----") << QStringLiteral("version=%1").arg(QString::fromLatin1(app::VERSION))
          << QStringLiteral("failed=%1").arg(failed);
    QFile file(QDir(paths::dataDir()).filePath(QStringLiteral("projector-selftest.txt")));
    if (file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        file.write(lines.join(QLatin1Char('\n')).toUtf8());
    }
    return failed == 0 ? 0 : 1;
}

int runConvertSelfTest() {
    QStringList lines;
    int failed = 0;
    const auto check = [&](bool ok, const QString& label, const QString& detail = QString()) {
        lines << (ok ? QStringLiteral("PASS ") : QStringLiteral("FAIL ")) + label +
                     (detail.isEmpty() ? QString() : QStringLiteral("  ") + detail);
        if (!ok) {
            ++failed;
        }
    };

    check(convert::FormatRegistry::categoryForPath(QStringLiteral("a.JPG")) == convert::Category::Image,
          QStringLiteral("JPG 识别为图片"));
    check(convert::FormatRegistry::categoryForPath(QStringLiteral("a.mp4")) == convert::Category::Video,
          QStringLiteral("MP4 识别为视频"));
    check(convert::FormatRegistry::categoryForPath(QStringLiteral("a.pdf")) == convert::Category::Pdf,
          QStringLiteral("PDF 单独分类"));
    check(convert::FormatRegistry::categoryForPath(QStringLiteral("a.zip")) == convert::Category::Archive,
          QStringLiteral("ZIP 识别为压缩包"));
    check(convert::FormatRegistry::categoryForPath(QStringLiteral("a.xyz")) == convert::Category::Unsupported,
          QStringLiteral("未知扩展名标不支持"));
    const QStringList imageTargets = convert::FormatRegistry::supportedTargets(convert::Category::Image);
    check(imageTargets.contains(QStringLiteral("jpg")) && imageTargets.contains(QStringLiteral("png")) &&
              imageTargets.contains(QStringLiteral("webp")),
          QStringLiteral("图片目标格式 JPG/PNG/WEBP"));
    check(convert::ImageEngine::supports(QStringLiteral("jpg")) &&
              !convert::ImageEngine::supports(QStringLiteral("mp4")),
          QStringLiteral("图片引擎能力边界"));

    QTemporaryDir dir;
    check(dir.isValid(), QStringLiteral("临时目录可写"), dir.path());
    QImage image(40, 30, QImage::Format_ARGB32);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    painter.fillRect(QRect(0, 0, 20, 30), QColor(QStringLiteral("#7FB4E8")));
    painter.end();
    const QString input = dir.filePath(QStringLiteral("alpha.png"));
    check(image.save(input, "PNG"), QStringLiteral("自检源图保存"), input);

    convert::ConversionJob job;
    job.id = QStringLiteral("selftest");
    job.inputPath = input;
    job.categoryType = convert::Category::Image;
    job.options.targetFormat = QStringLiteral("jpg");
    job.options.quality = 88;
    job.options.maxDimension = 0;
    job.options.stripMetadata = true;
    job.options.backgroundColor = QStringLiteral("#FFFFFF");
    job.options.outputDir = dir.path();
    const convert::ConversionResult result = convert::ImageEngine::convert(job);
    check(result.ok && QFile::exists(result.outputPath), QStringLiteral("PNG 转 JPG 落地"),
          result.ok ? result.outputPath : result.errorMessage);
    if (result.ok) {
        QImageReader reader(result.outputPath);
        check(reader.canRead() && reader.size() == QSize(40, 30),
              QStringLiteral("输出尺寸保持"), QStringLiteral("%1x%2").arg(reader.size().width()).arg(reader.size().height()));
        check(reader.format().toLower() == QByteArray("jpeg"), QStringLiteral("输出为 JPEG"),
              QString::fromLatin1(reader.format()));
        check(QFileInfo(result.outputPath).size() > 0, QStringLiteral("输出文件非空"));
    } else {
        check(false, QStringLiteral("输出尺寸保持"));
        check(false, QStringLiteral("输出为 JPEG"));
        check(false, QStringLiteral("输出文件非空"));
    }

    {
        const QString notePath = dir.filePath(QStringLiteral("note.txt"));
        QFile note(notePath);
        const bool noteWritten = note.open(QIODevice::WriteOnly) &&
                                 note.write("Naiwa PDF merge selftest\n") > 0;
        note.close();
        const convert::ConversionResult notePdf =
            noteWritten ? convert::PdfEngine::textToPdf(notePath, dir.filePath(QStringLiteral("note.pdf")))
                        : convert::ConversionResult();
        check(noteWritten && notePdf.ok && QFileInfo(notePdf.outputPath).size() > 0,
              QStringLiteral("文本转出单页 PDF"),
              notePdf.ok ? notePdf.outputPath : notePdf.errorMessage);
        if (notePdf.ok) {
            // WinRT 的 PDF 渲染用的是异步 .get()，在主线程 STA 上会卡住；
            // 放到工作线程里，和真正转换时的调用方式一致。
            convert::ConversionResult merged;
            int pages = -1;
            QString renderError;
            std::thread mergeThread([&]() {
                convert::ConversionJob mergeJob;
                mergeJob.id = QStringLiteral("merge-selftest");
                mergeJob.inputPaths << input << notePdf.outputPath;
                mergeJob.options.outputDir = dir.path();
                mergeJob.options.targetFormat = QStringLiteral("pdf");
                mergeJob.operation = convert::Operation::MergePdf;
                mergeJob.outputPath = dir.filePath(QStringLiteral("merged.pdf"));
                merged = convert::PdfEngine::mergeToPdf(mergeJob);
                if (merged.ok) {
                    pages = convert::PdfRender::pageCount(merged.outputPath, &renderError);
                }
            });
            mergeThread.join();
            check(merged.ok && QFileInfo(merged.outputPath).size() > 0,
                  QStringLiteral("图片 + PDF 合成一个 PDF"),
                  merged.ok ? merged.outputPath : merged.errorMessage);
            if (merged.ok) {
                check(pages == 2, QStringLiteral("合并 PDF 页数为 2"),
                      pages >= 0 ? QStringLiteral("%1 页").arg(pages) : renderError);
            } else {
                check(false, QStringLiteral("合并 PDF 页数为 2"));
            }
        } else {
            check(false, QStringLiteral("图片 + PDF 合成一个 PDF"));
            check(false, QStringLiteral("合并 PDF 页数为 2"));
        }
    }

    {
        const QString packSource = dir.filePath(QStringLiteral("pack-src"));
        QDir().mkpath(packSource);
        QFile packNote(QDir(packSource).filePath(QStringLiteral("pack-note.txt")));
        const bool packNoteWritten = packNote.open(QIODevice::WriteOnly) && packNote.write("zip selftest\n") > 0;
        packNote.close();
        const bool copiedImage = QFile::copy(input, QDir(packSource).filePath(QStringLiteral("alpha.png")));
        const convert::ConversionResult zipped = packNoteWritten && copiedImage
            ? convert::ArchiveEngine::createFromDirectory(packSource, QStringLiteral("zip"),
                                                          dir.filePath(QStringLiteral("frames.zip")))
            : convert::ConversionResult();
        check(zipped.ok && QFileInfo(zipped.outputPath).size() > 0,
              QStringLiteral("逐帧包 ZIP 落地"), zipped.ok ? zipped.outputPath : zipped.errorMessage);
        QStringList entries;
        QString listError;
        const bool listed = zipped.ok && convert::ArchiveEngine::listEntries(zipped.outputPath, &entries, &listError);
        check(listed && entries.contains(QStringLiteral("alpha.png")) &&
                  entries.contains(QStringLiteral("pack-note.txt")),
              QStringLiteral("ZIP 列表能读出内部文件"), listed ? entries.join(QStringLiteral(", ")) : listError);
        const convert::ConversionResult sevenZipped = packNoteWritten && copiedImage
            ? convert::ArchiveEngine::createFromDirectory(packSource, QStringLiteral("7z"),
                                                          dir.filePath(QStringLiteral("frames.7z")))
            : convert::ConversionResult();
        check(sevenZipped.ok && QFileInfo(sevenZipped.outputPath).size() > 0,
              QStringLiteral("逐帧包 7Z 落地"), sevenZipped.ok ? sevenZipped.outputPath : sevenZipped.errorMessage);
    }

    const QString first = convert::OutputNaming::outputPath(dir.filePath(QStringLiteral("same.jpg")),
                                                             QStringLiteral("png"), dir.path());
    QFile marker(first);
    const bool marked = marker.open(QIODevice::WriteOnly);
    if (marked) {
        marker.write("x");
        marker.close();
    }
    const QString second = convert::OutputNaming::outputPath(dir.filePath(QStringLiteral("same.jpg")),
                                                              QStringLiteral("png"), dir.path());
    check(marked && second != first && second.contains(QStringLiteral("(1)")),
          QStringLiteral("重名自动加 (1)，不覆盖"), second);

    {
        QVector<int> pages;
        QString rangeError;
        QString rangeWarning;
        check(convert::PdfEngine::parsePageRanges(QStringLiteral("1-3,5"), 5, &pages, &rangeError, &rangeWarning) &&
                  pages == QVector<int>({1, 2, 3, 5}),
              QStringLiteral("PDF 页码范围解析"), rangeError);
        pages.clear();
        rangeWarning.clear();
        check(convert::PdfEngine::parsePageRanges(QStringLiteral("5-3"), 5, &pages, &rangeError, &rangeWarning) &&
                  pages == QVector<int>({3, 4, 5}) && !rangeWarning.isEmpty(),
              QStringLiteral("PDF 倒序页码自动纠正"), rangeWarning);
        pages.clear();
        check(!convert::PdfEngine::parsePageRanges(QStringLiteral("9"), 5, &pages, &rangeError) &&
                  rangeError.contains(QStringLiteral("只有 5 页")),
              QStringLiteral("PDF 页码超出提示"), rangeError);
    }
    {
        bool hasStandard = false;
        bool hasHigh = false;
        for (const convert::Preset& preset : convert::presetsFor(convert::Category::Document)) {
            hasStandard = hasStandard || preset.id == QStringLiteral("standard");
            hasHigh = hasHigh || preset.id == QStringLiteral("high");
        }
        check(hasStandard && hasHigh, QStringLiteral("Office 文档预设包含标准/高清"));
        bool has100mb = false;
        qint64 videoTarget = 0;
        for (const convert::Preset& preset : convert::presetsFor(convert::Category::Video)) {
            if (preset.id == QStringLiteral("video-100mb")) {
                has100mb = true;
                videoTarget = preset.videoTargetBytes;
            }
        }
        check(has100mb && videoTarget == 100LL * 1024 * 1024, QStringLiteral("视频压到 100 MB 预设"));
    }
    check(convert::OutputNaming::outputName(QStringLiteral("{name}-{target}-{index}"), QStringLiteral("照片"),
                                            QStringLiteral("jpg"), 2, 3) == QStringLiteral("照片-jpg-02"),
          QStringLiteral("命名模板替换 name/target/index"));
    check(convert::OutputNaming::outputName(QStringLiteral("a:b*c"), QStringLiteral("x"),
                                            QStringLiteral("png")) == QStringLiteral("a_b_c"),
          QStringLiteral("命名模板过滤非法字符"));
    {
        QImage big(640, 480, QImage::Format_RGB32);
        for (int y = 0; y < big.height(); ++y) {
            for (int x = 0; x < big.width(); ++x) {
                big.setPixelColor(x, y, QColor((x * 7 + y * 13) % 256, (x * 17 + y * 3) % 256,
                                               (x * 5 + y * 19) % 256));
            }
        }
        const QString bigPath = dir.filePath(QStringLiteral("big.png"));
        check(big.save(bigPath, "PNG"), QStringLiteral("体积测试源图保存"));
        convert::ConversionJob shrinkJob;
        shrinkJob.id = QStringLiteral("size-selftest");
        shrinkJob.inputPath = bigPath;
        shrinkJob.categoryType = convert::Category::Image;
        shrinkJob.options.targetFormat = QStringLiteral("jpg");
        shrinkJob.options.quality = 92;
        shrinkJob.options.maxDimension = 0;
        shrinkJob.options.outputDir = dir.path();
        shrinkJob.options.targetBytes = 30 * 1024;
        const convert::ConversionResult shrink = convert::ImageEngine::convert(shrinkJob);
        check(shrink.ok && QFileInfo(shrink.outputPath).size() <= 30 * 1024,
              QStringLiteral("图片压到指定大小 30 KB"),
              shrink.ok ? QStringLiteral("%1 字节").arg(QFileInfo(shrink.outputPath).size())
                        : shrink.errorMessage);
    }

    if (convert::FfmpegEngine::available()) {
        const QString sourceVideo = dir.filePath(QStringLiteral("video-selftest.mp4"));
        QProcess maker;
        maker.setProgram(convert::FfmpegEngine::executablePath());
        maker.setArguments({QStringLiteral("-hide_banner"), QStringLiteral("-loglevel"), QStringLiteral("error"),
                            QStringLiteral("-y"), QStringLiteral("-f"), QStringLiteral("lavfi"),
                            QStringLiteral("-i"), QStringLiteral("testsrc=size=640x480:rate=30:duration=2"),
                            QStringLiteral("-f"), QStringLiteral("lavfi"), QStringLiteral("-i"),
                            QStringLiteral("sine=frequency=440:duration=2"), QStringLiteral("-shortest"),
                            QStringLiteral("-c:v"), QStringLiteral("libx264"), QStringLiteral("-pix_fmt"),
                            QStringLiteral("yuv420p"), sourceVideo});
        maker.start();
        maker.waitForFinished(60000);
        check(maker.exitCode() == 0 && QFileInfo(sourceVideo).size() > 0,
              QStringLiteral("生成视频压缩测试源"), maker.readAllStandardError().left(300));
        convert::ConversionJob videoJob;
        videoJob.id = QStringLiteral("video-selftest");
        videoJob.inputPath = sourceVideo;
        videoJob.categoryType = convert::Category::Video;
        videoJob.options.targetFormat = QStringLiteral("mp4");
        videoJob.options.outputDir = dir.path();
        videoJob.options.videoMaxHeight = 240;
        videoJob.options.videoCrf = 30;
        videoJob.outputPath = dir.filePath(QStringLiteral("video-240p.mp4"));
        const convert::ConversionResult videoResult = convert::FfmpegEngine::transcode(videoJob);
        check(videoResult.ok && QFileInfo(videoResult.outputPath).size() > 0 &&
                  videoResult.note.contains(QStringLiteral("240p")),
              QStringLiteral("视频按最长边 240p 压缩"),
              videoResult.ok ? QStringLiteral("%1 字节 · %2").arg(QFileInfo(videoResult.outputPath).size()).arg(videoResult.note)
                             : videoResult.errorMessage);
    } else {
        lines << QStringLiteral("SKIP 没有 FFmpeg，跳过视频压缩");
    }

    const QJsonObject defaults = Config::defaults().value(QStringLiteral("convert")).toObject();
    check(defaults.value(QStringLiteral("preset")).toString() == QStringLiteral("balanced") &&
              defaults.value(QStringLiteral("options")).toObject()
                  .value(QStringLiteral("image")).toObject()
                  .value(QStringLiteral("quality")).toInt() == 85,
          QStringLiteral("文件转换默认配置"));

    lines << QStringLiteral("----") << QStringLiteral("version=%1").arg(QString::fromLatin1(app::VERSION))
          << QStringLiteral("failed=%1").arg(failed);
    QFile file(QDir(paths::dataDir()).filePath(QStringLiteral("convert-selftest.txt")));
    if (file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        file.write(lines.join(QLatin1Char('\n')).toUtf8());
    }
    return failed == 0 ? 0 : 1;
}

int runMemoryPolicySelfTest() {
    QStringList lines;
    int failed = 0;
    const auto check = [&](bool ok, const QString& label) {
        lines << (ok ? QStringLiteral("PASS ") : QStringLiteral("FAIL ")) + label;
        if (!ok) ++failed;
    };
    const qint64 now = 1700000000000LL;
    check(!memory_policy::shouldAutoBoost(60, 0, now, false, 85, 300, false), QStringLiteral("低于阈值不触发"));
    check(memory_policy::shouldAutoBoost(90, 0, now, false, 85, 300, false), QStringLiteral("达到阈值首次触发"));
    check(!memory_policy::shouldAutoBoost(90, now - 100000, now, false, 85, 300, false), QStringLiteral("冷却中不重复触发"));
    check(memory_policy::shouldAutoBoost(90, now - 301000, now, false, 85, 300, false), QStringLiteral("冷却结束可以再触发"));
    check(!memory_policy::shouldAutoBoost(90, 0, now, true, 85, 300, false), QStringLiteral("系统忙不触发"));
    check(!memory_policy::shouldAutoBoost(90, 0, now, false, 85, 300, true), QStringLiteral("全屏或演示不触发"));

    MemoryMonitor monitor;
    monitor.start(50);
    QEventLoop loop;
    QTimer::singleShot(300, &loop, &QEventLoop::quit);
    loop.exec();
    monitor.stop();
    check(monitor.currentPercent() > 0 && monitor.currentPercent() <= 100, QStringLiteral("内存采样在 0-100 之间"));
    check(!monitor.percentHistory().isEmpty(), QStringLiteral("内存趋势有历史点"));

    lines << QStringLiteral("----") << QStringLiteral("version=%1").arg(QString::fromLatin1(app::VERSION))
          << QStringLiteral("failed=%1").arg(failed);
    QFile file(QDir(paths::dataDir()).filePath(QStringLiteral("memory-policy-selftest.txt")));
    if (file.open(QIODevice::WriteOnly | QIODevice::Truncate)) file.write(lines.join(QLatin1Char('\n')).toUtf8());
    return failed == 0 ? 0 : 1;
}

int runPathsSelfTest() {
    QStringList lines;
    int failed = 0;
    const auto check = [&](bool ok, const QString& label, const QString& detail = QString()) {
        lines << (ok ? QStringLiteral("PASS ") : QStringLiteral("FAIL ")) + label +
                     (detail.isEmpty() ? QString() : QStringLiteral("  ") + detail);
        if (!ok) ++failed;
    };
    check(!paths::dataDir().isEmpty() && QDir(paths::dataDir()).exists(), QStringLiteral("数据目录可用"), paths::dataDir());
    check(paths::configFile().endsWith(QStringLiteral("config/配置.json")), QStringLiteral("配置文件路径"), paths::configFile());
    check(paths::portable() == QFileInfo::exists(paths::portableFlagFile()), QStringLiteral("便携标记与数据目录一致"),
          QStringLiteral("portable=%1 flag=%2").arg(paths::portable()).arg(paths::portableFlagFile()));
    check(!backup::defaultFileName().isEmpty(), QStringLiteral("备份默认文件名"), backup::defaultFileName());
    check(QDir(paths::configDir()).exists() && QDir(paths::clipboardDir()).exists(), QStringLiteral("配置与剪贴板目录存在"));

    QTemporaryDir backupDir;
    const QString zip = QDir(backupDir.path()).filePath(QStringLiteral("backup.zip"));
    const backup::Result exported = backup::exportData(zip, false);
    check(exported.ok && QFileInfo(zip).size() > 0, QStringLiteral("配置备份导出"), exported.message);
    QString backupError;
    check(backup::validate(zip, &backupError), QStringLiteral("备份包校验"), backupError);
    const QString junk = QDir(backupDir.path()).filePath(QStringLiteral("junk.zip"));
    QFile junkFile(junk);
    if (junkFile.open(QIODevice::WriteOnly | QIODevice::Truncate)) junkFile.write("not a zip");
    junkFile.close();
    check(!backup::validate(junk, &backupError), QStringLiteral("坏备份被拒绝"), backupError);

    lines << QStringLiteral("----") << QStringLiteral("version=%1").arg(QString::fromLatin1(app::VERSION))
          << QStringLiteral("failed=%1").arg(failed);
    QFile file(QDir(paths::dataDir()).filePath(QStringLiteral("paths-selftest.txt")));
    if (file.open(QIODevice::WriteOnly | QIODevice::Truncate)) file.write(lines.join(QLatin1Char('\n')).toUtf8());
    return failed == 0 ? 0 : 1;
}

int runStorageScanSelfTest() {
    QStringList lines;
    int failed = 0;
    const auto check = [&](bool ok, const QString& label, const QString& detail = QString()) {
        lines << (ok ? QStringLiteral("PASS ") : QStringLiteral("FAIL ")) + label +
                     (detail.isEmpty() ? QString() : QStringLiteral("  ") + detail);
        if (!ok) ++failed;
    };
    QTemporaryDir temp;
    check(temp.isValid(), QStringLiteral("临时目录可用"));
    if (temp.isValid()) {
        const QString big = QDir(temp.path()).filePath(QStringLiteral("big.bin"));
        QFile file(big);
        if (file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            file.write(QByteArray(2 * 1024 * 1024, 'N'));
        }
        file.close();
        const storage_scan::LargeFileReport report =
            storage_scan::scanLargeFiles(temp.path(), 1024 * 1024, 10, 5000);
        check(report.files.size() == 1 && report.files.first().path.endsWith(QStringLiteral("big.bin")),
              QStringLiteral("找到大文件"), QStringLiteral("files=%1 scanned=%2").arg(report.files.size()).arg(report.scanned));
        check(report.scanned && report.elapsedMs >= 0, QStringLiteral("扫描正常结束"));
        const storage_scan::LargeFileReport cancelled =
            storage_scan::scanLargeFiles(temp.path(), 1024 * 1024, 10, 5000, [] { return true; });
        check(cancelled.cancelled || cancelled.files.isEmpty(), QStringLiteral("取消后不继续扫描"));
    }
    lines << QStringLiteral("----") << QStringLiteral("version=%1").arg(QString::fromLatin1(app::VERSION))
          << QStringLiteral("failed=%1").arg(failed);
    QFile file(QDir(paths::dataDir()).filePath(QStringLiteral("storage-scan-selftest.txt")));
    if (file.open(QIODevice::WriteOnly | QIODevice::Truncate)) file.write(lines.join(QLatin1Char('\n')).toUtf8());
    return failed == 0 ? 0 : 1;
}

int runUpdateAssetsSelfTest() {
    QStringList lines;
    int failed = 0;
    const auto check = [&](bool ok, const QString& label, const QString& detail = QString()) {
        lines << (ok ? QStringLiteral("PASS ") : QStringLiteral("FAIL ")) + label +
                     (detail.isEmpty() ? QString() : QStringLiteral("  ") + detail);
        if (!ok) ++failed;
    };
    QTemporaryDir temp;
    const QString probe = QDir(temp.path()).filePath(QStringLiteral("payload.bin"));
    QFile file(probe);
    if (file.open(QIODevice::WriteOnly | QIODevice::Truncate)) file.write("abc");
    file.close();
    const QString hash = QString::fromLatin1(QCryptographicHash::hash("abc", QCryptographicHash::Sha256).toHex());

    UpdateInfo info;
    UpdateAsset setup;
    setup.name = QStringLiteral("NaiwaWorkbench-1.0.0.5-setup.exe");
    setup.size = 3;
    setup.url = QStringLiteral("https://github.com/SXQT-KING/Naiwa-Windows-Toolkit/releases/download/v1.0.0.5/setup.exe");
    setup.digest = QStringLiteral("sha256:") + hash;
    UpdateAsset portable = setup;
    portable.name = QStringLiteral("NaiwaWorkbench-portable-v1.0.0.5.zip");
    info.assets = {setup, portable};
    check(update_install::chooseAsset(info, false) != nullptr &&
              update_install::chooseAsset(info, false)->name == setup.name, QStringLiteral("安装版选择 setup"));
    check(update_install::chooseAsset(info, true) != nullptr &&
              update_install::chooseAsset(info, true)->name == portable.name, QStringLiteral("便携版选择 zip"));
    check(update_install::digestHex(setup.digest).size() == 64, QStringLiteral("digest 解析"));
    check(update_install::allowedUrl(setup.url), QStringLiteral("GitHub 地址允许"));
    check(!update_install::allowedUrl(QStringLiteral("http://github.com/a")), QStringLiteral("http 地址拒绝"));
    check(!update_install::allowedUrl(QStringLiteral("https://example.com/a")), QStringLiteral("陌生域名拒绝"));
    check(update_install::verifyFile(probe, setup, nullptr), QStringLiteral("文件哈希校验通过"));
    setup.size = 4;
    check(!update_install::verifyFile(probe, setup, nullptr), QStringLiteral("大小不符拒绝"));
    setup.size = 3;
    setup.digest = QStringLiteral("sha256:") + QString(64, QLatin1Char('0'));
    check(!update_install::verifyFile(probe, setup, nullptr), QStringLiteral("哈希不符拒绝"));

    lines << QStringLiteral("----") << QStringLiteral("version=%1").arg(QString::fromLatin1(app::VERSION))
          << QStringLiteral("failed=%1").arg(failed);
    QFile out(QDir(paths::dataDir()).filePath(QStringLiteral("update-assets-selftest.txt")));
    if (out.open(QIODevice::WriteOnly | QIODevice::Truncate)) out.write(lines.join(QLatin1Char('\n')).toUtf8());
    return failed == 0 ? 0 : 1;
}

int runProjectorRecordSelfTest() {
    QStringList lines;
    int failed = 0;
    const auto check = [&](bool ok, const QString& label, const QString& detail = QString()) {
        lines << (ok ? QStringLiteral("PASS ") : QStringLiteral("FAIL ")) + label +
                     (detail.isEmpty() ? QString() : QStringLiteral("  ") + detail);
        if (!ok) ++failed;
    };
    projector::Params params;
    params.recordPath = QStringLiteral("C:/Users/Public/投屏 测试.mp4");
    const QStringList args = projector::ScrcpyEngine::buildArgs(
        QStringLiteral("SERIAL"), params, QStringLiteral("投屏"), QStringLiteral("scrcpy.exe"));
    const int recordAt = args.indexOf(QStringLiteral("--record"));
    check(recordAt >= 0 && recordAt + 1 < args.size() && args.at(recordAt + 1) == params.recordPath,
          QStringLiteral("录屏参数带路径"));
    check(args.contains(QStringLiteral("--record-format")) &&
              args.at(args.indexOf(QStringLiteral("--record-format")) + 1) == QStringLiteral("mp4"),
          QStringLiteral("录屏格式 mp4"));
    projector::Params none;
    const QStringList plain = projector::ScrcpyEngine::buildArgs(
        QStringLiteral("SERIAL"), none, QStringLiteral("投屏"), QStringLiteral("scrcpy.exe"));
    check(!plain.contains(QStringLiteral("--record")), QStringLiteral("未勾选时不录屏"));
    lines << QStringLiteral("----") << QStringLiteral("version=%1").arg(QString::fromLatin1(app::VERSION))
          << QStringLiteral("failed=%1").arg(failed) << QStringLiteral("device=skipped");
    QFile out(QDir(paths::dataDir()).filePath(QStringLiteral("projector-record-selftest.txt")));
    if (out.open(QIODevice::WriteOnly | QIODevice::Truncate)) out.write(lines.join(QLatin1Char('\n')).toUtf8());
    return failed == 0 ? 0 : 1;
}

int main(int argc, char* argv[]) {
    // 提醒（Qt）：--service 必须在 QApplication 之前；服务是 LocalSystem 的 windowed exe，不能碰 GUI。
    const QStringList rawArgs = wideArguments();
    if (rawArgs.contains(QStringLiteral("--service"))) {
        service_host::runAsService();
        return 0;
    }
    if (rawArgs.contains(QStringLiteral("--install-service")) ||
        rawArgs.contains(QStringLiteral("--uninstall-service"))) {
        QCoreApplication app(argc, argv);
        QCoreApplication::setApplicationName(QStringLiteral("NaiwaWorkbench"));
        QCoreApplication::setApplicationVersion(QString::fromLatin1(app::VERSION));
        QCoreApplication::setOrganizationName(QStringLiteral("书写晴天"));
        paths::ensureDirs();
        applog::init();
        const QString action = rawArgs.contains(QStringLiteral("--install-service"))
                                   ? QStringLiteral("install")
                                   : QStringLiteral("uninstall");
        const QJsonObject result = deep_client::runAndReport(action);
        return result.value(QStringLiteral("ok")).toBool() ? 0 : 1;
    }

    QApplication app(argc, argv);
    // 所有下拉框只允许点开再选；滚轮经过时不能顺手改值。
    app.installEventFilter(new NoWheelFilter(&app));
    QApplication::setQuitOnLastWindowClosed(false);
    QApplication::setApplicationName(QStringLiteral("NaiwaWorkbench"));
    QApplication::setApplicationVersion(QString::fromLatin1(app::VERSION));
    QApplication::setOrganizationName(QStringLiteral("书写晴天"));

    QFont font(QStringLiteral("Microsoft YaHei UI"));
    font.setPointSize(10);
    app.setFont(font);

    const QStringList args = QCoreApplication::arguments();
    const bool selftest = args.contains(QStringLiteral("--workbench-selftest"));
    const bool minimized = args.contains(QStringLiteral("--minimized"));
    const bool capture = args.contains(QStringLiteral("--capture"));

    paths::ensureDirs();
    applog::init();

    if (selftest) {
        return runSelfTest();
    }
    if (args.contains(QStringLiteral("--boost-selftest"))) {
        const BoostResult result = runBoost();
        QStringList report;
        report << QStringLiteral("ok=%1").arg(result.ok() ? 1 : 0)
               << QStringLiteral("processes=%1").arg(result.processes)
               << QStringLiteral("skipped=%1").arg(result.skipped)
               << QStringLiteral("freed_bytes=%1").arg(result.freedBytes)
               << QStringLiteral("before_percent=%1").arg(result.beforePercent)
               << QStringLiteral("after_percent=%1").arg(result.afterPercent)
               << QStringLiteral("elapsed_ms=%1").arg(result.elapsedMs);
        if (!result.error.isEmpty()) {
            report << QStringLiteral("error=%1").arg(result.error);
        }
        QFile file(QDir(paths::dataDir()).filePath(QStringLiteral("boost-selftest.txt")));
        if (file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            file.write(report.join(QLatin1Char('\n')).toUtf8());
        }
        return result.ok() ? 0 : 1;
    }
    if (args.contains(QStringLiteral("--deep-selftest"))) {
        const deep_client::ServiceDiagnosis service = deep_client::diagnose();
        const BoostOutcome outcome = boost_gateway::run(QStringLiteral("standard"));
        QStringList report;
        report << QStringLiteral("service_installed=%1 running=%2 healthy=%3 path_ok=%4")
                      .arg(service.installed ? 1 : 0)
                      .arg(service.running ? 1 : 0)
                      .arg(service.healthy ? 1 : 0)
                      .arg(service.pathOk ? 1 : 0);
        report << QStringLiteral("source=%1 ok=%2 released_mb=%3 cache_mb=%4 cost_ms=%5 deep=%6")
                      .arg(outcome.source)
                      .arg(outcome.ok ? 1 : 0)
                      .arg(outcome.releasedMB)
                      .arg(outcome.cacheFreedMB)
                      .arg(outcome.costMs)
                      .arg(outcome.isDeep() ? 1 : 0);
        report << QStringLiteral("processes=%1 skipped=%2 failed=%3")
                      .arg(outcome.processes)
                      .arg(outcome.skipped)
                      .arg(outcome.failed);
        report << QStringLiteral("note=%1").arg(outcome.note);
        report << QStringLiteral("deep_steps=%1").arg(outcome.deep.steps.size());
        report << QStringLiteral("version=%1").arg(QString::fromLatin1(app::VERSION));
        QFile file(QDir(paths::dataDir()).filePath(QStringLiteral("deep-selftest.txt")));
        if (file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            file.write(report.join(QLatin1Char('\n')).toUtf8());
        }
        return outcome.ok ? 0 : 1;
    }
    if (args.contains(QStringLiteral("--shell-selftest"))) {
        QTemporaryDir temp;
        if (!temp.isValid()) {
            return 1;
        }
        Config config(temp.filePath(QStringLiteral("config.json")));
        config.load();
        config.set(QStringLiteral("workbench.close_action"), QStringLiteral("destroy_ui"));
        config.save();

        WorkbenchWindow window(&config);
        window.show();
        QApplication::processEvents();
        const bool built = window.centralWidget() != nullptr;
        window.close();
        QApplication::processEvents();
        const bool destroyed = window.centralWidget() == nullptr;
        window.showFromTray();
        QApplication::processEvents();
        const bool rebuilt = window.centralWidget() != nullptr;

        QStringList report;
        report << (built ? QStringLiteral("PASS ") : QStringLiteral("FAIL ")) + QStringLiteral("壳初始创建")
               << (destroyed ? QStringLiteral("PASS ") : QStringLiteral("FAIL ")) + QStringLiteral("关闭销毁界面")
               << (rebuilt ? QStringLiteral("PASS ") : QStringLiteral("FAIL ")) + QStringLiteral("托盘重开重建界面");
        const int failed = (built ? 0 : 1) + (destroyed ? 0 : 1) + (rebuilt ? 0 : 1);
        report << QStringLiteral("----") << QStringLiteral("version=%1").arg(QString::fromLatin1(app::VERSION))
               << QStringLiteral("failed=%1").arg(failed);
        QFile file(QDir(paths::dataDir()).filePath(QStringLiteral("shell-selftest.txt")));
        if (file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            file.write(report.join(QLatin1Char('\n')).toUtf8());
        }
        return failed == 0 ? 0 : 1;
    }
    if (args.contains(QStringLiteral("--memory-policy-selftest"))) {
        return runMemoryPolicySelfTest();
    }
    if (args.contains(QStringLiteral("--paths-selftest"))) {
        return runPathsSelfTest();
    }
    if (args.contains(QStringLiteral("--storage-scan-selftest"))) {
        return runStorageScanSelfTest();
    }
    if (args.contains(QStringLiteral("--update-assets-selftest"))) {
        return runUpdateAssetsSelfTest();
    }
    if (args.contains(QStringLiteral("--projector-record-selftest"))) {
        return runProjectorRecordSelfTest();
    }
    if (args.contains(QStringLiteral("--clean-selftest"))) {
        return runCleanSelfTest();
    }
    if (args.contains(QStringLiteral("--clip-selftest"))) {
        return runClipSelfTest();
    }
    if (args.contains(QStringLiteral("--cursor-selftest"))) {
        return runCursorSelfTest();
    }
    if (args.contains(QStringLiteral("--cursor-update-selftest"))) {
        return runCursorUpdateSelfTest();
    }
    if (args.contains(QStringLiteral("--update-selftest"))) {
        return runUpdateSelfTest();
    }
    if (args.contains(QStringLiteral("--cursor-apply-selftest"))) {
        return runCursorApplySelfTest();
    }
    if (args.contains(QStringLiteral("--projector-selftest"))) {
        return runProjectorSelfTest();
    }
    if (args.contains(QStringLiteral("--convert-selftest"))) {
        return runConvertSelfTest();
    }
    if (args.contains(QStringLiteral("--service-selftest"))) {
        return runServiceSelfTest();
    }
    if (args.contains(QStringLiteral("--service-deploy-selftest"))) {
        return runServiceDeploySelfTest();
    }

    const int convertIndex = args.indexOf(QStringLiteral("--convert"));
    const bool convertMode = convertIndex >= 0;
    QStringList convertFiles;
    if (convertMode) {
        for (int index = convertIndex + 1; index < args.size(); ++index) {
            const QString value = args.at(index);
            if (value == QStringLiteral("--minimized") || value == QStringLiteral("--capture") ||
                value == QStringLiteral("--convert")) {
                continue;
            }
            if (!value.isEmpty()) convertFiles.append(QFileInfo(value).absoluteFilePath());
        }
    }

    QJsonObject request;
    request.insert(QStringLiteral("action"), convertMode ? QStringLiteral("convert") : QStringLiteral("show"));
    QJsonArray requestFiles;
    for (const QString& path : convertFiles) requestFiles.append(path);
    request.insert(QStringLiteral("files"), requestFiles);
    const QByteArray requestBytes = QJsonDocument(request).toJson(QJsonDocument::Compact) + '\n';

    const QString serverName = QStringLiteral("NaiwaWorkbench-single");
    QLocalSocket probe;
    // 提醒（单实例）：开机自启时服务端可能还没开始监听，--convert 多等一会儿，别误开第二个实例。
    const int connectAttempts = convertMode ? 20 : 1;
    for (int attempt = 0; attempt < connectAttempts; ++attempt) {
        probe.connectToServer(serverName);
        if (probe.waitForConnected(convertMode ? 150 : 500)) break;
        probe.abort();
        if (attempt + 1 < connectAttempts) QThread::msleep(100);
    }
    if (probe.state() == QLocalSocket::ConnectedState) {
        probe.write(requestBytes);
        probe.waitForBytesWritten(500);
        return 0;
    }

    QLocalServer::removeServer(serverName);
    QLocalServer server;
    if (!server.listen(serverName)) {
        applog::warn(QStringLiteral("单实例服务启动失败：%1").arg(server.errorString()));
    }

    Config config;
    config.load();
    if (!QFile::exists(config.filePath())) {
        config.save();
    }
    // 启动 30 秒后后台检测本机 Office/WPS 和已装插件，结果写进配置供转换复用。
    convert::CapabilityScanner::instance()->start(&config, 30000);

    if (!capture && config.getBool(QStringLiteral("workbench.autostart")) && !autostart::isEnabled()) {
        autostart::setEnabled(true);
    }

    theme::setMode(config.getString(QStringLiteral("workbench.theme"), QStringLiteral("dark")));
    app.setStyleSheet(theme::styleSheet());

    WorkbenchWindow window(&config);
    QObject::connect(&server, &QLocalServer::newConnection, &window, [&server, &window] {
        while (server.hasPendingConnections()) {
            QLocalSocket* socket = server.nextPendingConnection();
            if (socket == nullptr) continue;
            // 提醒（单实例）：newConnection 时数据经常还没到，读到换行或等满 1.5 秒再解析。
            QByteArray payload;
            QElapsedTimer readClock;
            readClock.start();
            while (readClock.elapsed() < 1500) {
                payload += socket->readAll();
                if (payload.contains('\n')) break;
                if (!socket->waitForReadyRead(100) && socket->state() != QLocalSocket::ConnectedState &&
                    socket->state() != QLocalSocket::ClosingState) {
                    break;
                }
            }
            payload = payload.trimmed();
            socket->disconnectFromServer();
            socket->deleteLater();

            QJsonParseError parseError;
            const QJsonDocument document = QJsonDocument::fromJson(payload, &parseError);
            const QJsonObject message = document.isObject() ? document.object() : QJsonObject();
            const QString action = message.value(QStringLiteral("action")).toString();
            if (parseError.error == QJsonParseError::NoError && action == QStringLiteral("convert")) {
                QStringList files;
                for (const QJsonValue& value : message.value(QStringLiteral("files")).toArray()) {
                    if (value.isString() && !value.toString().isEmpty()) files.append(value.toString());
                }
                window.openConverter(files);
            } else {
                window.showFromTray();
            }
        }
    });

    int captureIndex = args.indexOf(QStringLiteral("--capture"));
    if (captureIndex >= 0 && captureIndex + 1 < args.size()) {
        const QString dir = QDir(args.at(captureIndex + 1)).absolutePath();
        QDir().mkpath(dir);
        window.resize(1280, 820);
        window.show();
        window.showPage(QStringLiteral("overview"));
        QApplication::processEvents();
        QTimer::singleShot(450, &window, [&window, &app, &config, dir] {
            window.grab().save(QDir(dir).filePath(QStringLiteral("overview.png")));
            window.showPage(QStringLiteral("ball"));
            QApplication::processEvents();
            window.grab().save(QDir(dir).filePath(QStringLiteral("ball.png")));
            window.previewBallAnimation(QStringLiteral("dance1"));
            QEventLoop loop;
            QTimer::singleShot(700, &loop, &QEventLoop::quit);
            loop.exec();
            window.captureBallImage(QDir(dir).filePath(QStringLiteral("ball-skin.png")));
            window.setBallVisible(false, false);
            window.openBallSettings();
            QApplication::processEvents();
            window.captureBallSettings(QDir(dir).filePath(QStringLiteral("ball-settings.png")));
            window.closeBallSettings();
            window.showPage(QStringLiteral("clean"));
            QApplication::processEvents();
            {
                // 页面淡入 120ms，等它结束再抓未扫描状态。
                QEventLoop settle;
                QTimer::singleShot(240, &settle, &QEventLoop::quit);
                settle.exec();
            }
            window.grab().save(QDir(dir).filePath(QStringLiteral("clean-unscanned.png")));
            auto* scanCta = window.findChild<QPushButton*>(QStringLiteral("ScanCta"));
            if (scanCta != nullptr) {
                scanCta->click();
                QElapsedTimer cleanClock;
                cleanClock.start();
                while (!window.cleanBusy() && cleanClock.elapsed() < 3000) {
                    QEventLoop startWait;
                    QTimer::singleShot(50, &startWait, &QEventLoop::quit);
                    startWait.exec();
                }
                {
                    QEventLoop scanSettle;
                    QTimer::singleShot(280, &scanSettle, &QEventLoop::quit);
                    scanSettle.exec();
                }
                QApplication::processEvents();
                window.grab().save(QDir(dir).filePath(QStringLiteral("clean-scanning.png")));
                bool scanPaused = false;
                if (window.cleanBusy()) {
                    // 同一个按钮点第二下：暂停当前扫描，保留已扫到的内容。
                    scanCta->click();
                    scanPaused = true;
                    while (window.cleanBusy() && cleanClock.elapsed() < 120000) {
                        QEventLoop pauseWait;
                        QTimer::singleShot(100, &pauseWait, &QEventLoop::quit);
                        pauseWait.exec();
                    }
                    QApplication::processEvents();
                    window.grab().save(QDir(dir).filePath(QStringLiteral("clean-paused.png")));
                }
                if (scanPaused) {
                    scanCta->click();
                }
                while (window.cleanBusy() && cleanClock.elapsed() < 120000) {
                    QEventLoop cleanWait;
                    QTimer::singleShot(150, &cleanWait, &QEventLoop::quit);
                    cleanWait.exec();
                }
                QApplication::processEvents();
                window.grab().save(QDir(dir).filePath(QStringLiteral("clean.png")));
            } else {
                window.startCleanScan();
                QElapsedTimer cleanClock;
                cleanClock.start();
                while (!window.cleanBusy() && cleanClock.elapsed() < 3000) {
                    QEventLoop startWait;
                    QTimer::singleShot(100, &startWait, &QEventLoop::quit);
                    startWait.exec();
                }
                while (window.cleanBusy() && cleanClock.elapsed() < 120000) {
                    QEventLoop cleanWait;
                    QTimer::singleShot(150, &cleanWait, &QEventLoop::quit);
                    cleanWait.exec();
                }
                QApplication::processEvents();
                window.grab().save(QDir(dir).filePath(QStringLiteral("clean.png")));
            }
            window.showPage(QStringLiteral("cursor"));
            QApplication::processEvents();
            window.grab().save(QDir(dir).filePath(QStringLiteral("cursor.png")));
            window.showPage(QStringLiteral("clipboard"));
            QApplication::processEvents();
            {
                QEventLoop settle;
                QTimer::singleShot(260, &settle, &QEventLoop::quit);
                settle.exec();
            }
            window.grab().save(QDir(dir).filePath(QStringLiteral("clipboard.png")));
            window.showPage(QStringLiteral("settings"));
            QApplication::processEvents();
            window.grab().save(QDir(dir).filePath(QStringLiteral("settings.png")));
            window.captureSettingsClipboard(QDir(dir).filePath(QStringLiteral("settings-clipboard.png")));
            window.captureClipboardPopup(QDir(dir).filePath(QStringLiteral("clipboard-popup.png")));
            window.showPage(QStringLiteral("projector"));
            QApplication::processEvents();
            {
                QEventLoop settle;
                QTimer::singleShot(1400, &settle, &QEventLoop::quit);
                settle.exec();
            }
            window.grab().save(QDir(dir).filePath(QStringLiteral("projector.png")));
            window.showPage(QStringLiteral("converter"));
            QApplication::processEvents();
            {
                QEventLoop settle;
                QTimer::singleShot(350, &settle, &QEventLoop::quit);
                settle.exec();
            }
            window.grab().save(QDir(dir).filePath(QStringLiteral("converter.png")));
            // 备忘：截图模式只跑一次；某些托盘/窗口组合下 quit() 会卡住，这里直接收尾。
            config.save();
            std::exit(0);
        });
    } else if (convertMode) {
        window.openConverter(convertFiles);
    } else {
        if (!minimized || !QSystemTrayIcon::isSystemTrayAvailable()) {
            window.show();
        } else {
            window.hide();
        }
    }

    QObject::connect(&app, &QApplication::aboutToQuit, &app, [&config] { config.save(); });
    return app.exec();
}
