// 备忘：程序入口就在这，装配顺序别乱（Config → BallWindow → Tray）。
// 提醒（Qt）：单实例用 QLocalServer，它归 QtNetwork 管，CMake 里少链接 Network 就 C1083。--selftest / --capture 也走这个入口。
#include "core/boost.h"
#include "core/clip_store.h"
#include "core/service_host.h"
#include "core/config.h"
#include "core/deep_boost.h"
#include "core/log.h"
#include "core/meminfo.h"
#include "core/clean_exec.h"
#include "core/clean_rules.h"
#include "core/ignore_list.h"
#include "core/paths.h"
#include "core/storage_scan.h"
#include "core/version.h"
#include "services/clip_listener.h"
#include "services/deep_client.h"
#include "services/junkscan.h"
#include "services/campus.h"
#include "services/updater.h"
#include "ui/ball.h"
#include "ui/brand.h"
#include "ui/campus_window.h"
#include "ui/clean_window.h"
#include "ui/clip_window.h"
#include "ui/settings_window.h"
#include "ui/tray.h"
#include "ui/update_dialog.h"

#include <QApplication>
#include <QBuffer>
#include <QCoreApplication>
#include <QCheckBox>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QImage>
#include <QScrollArea>
#include <QScrollBar>
#include <memory>
#include <QComboBox>
#include <QDateTime>
#include <QLocalServer>
#include <QLocalSocket>
#include <QTextStream>
#include <QThread>
#include <QtConcurrent>
#include <QTimer>

#include <atomic>
#include <thread>

#include <windows.h>
#include <shellapi.h>

namespace {

// 提醒（Qt）：SCM 传进来的路径可能带中文，argc/argv 是 ANSI，会乱码；统一从 GetCommandLineW 重新取一遍。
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

int runSelfTest(Config* config) {
    QStringList report;
    int failures = 0;
    const auto check = [&report, &failures](const QString& name, bool ok, const QString& detail) {
        report << QStringLiteral("%1 %2  %3").arg(ok ? "PASS" : "FAIL", name, detail);
        if (!ok) {
            ++failures;
        }
    };

    const MemInfo mem = sampleMem();
    check("内存采样可用", mem.valid, QStringLiteral("total=%1MB avail=%2MB percent=%3%")
                                       .arg(mem.totalMB).arg(mem.availMB).arg(mem.percent));
    check("内存百分比范围", mem.percent >= 0 && mem.percent <= 100, QStringLiteral("%1").arg(mem.percent));

    const QRect area(0, 0, 1920, 1080);
    const QPoint c1 = BallWindow::clampPosition(QPoint(-100, -100), QSize(88, 88), area);
    check("clamp 左上", c1 == QPoint(0, 0), QStringLiteral("(%1,%2)").arg(c1.x()).arg(c1.y()));
    const QPoint c2 = BallWindow::clampPosition(QPoint(5000, 5000), QSize(88, 88), area);
    check("clamp 右下", c2 == QPoint(1832, 992), QStringLiteral("(%1,%2)").arg(c2.x()).arg(c2.y()));

    const QPoint f1 = BallWindow::flushPosition(QPoint(1000, 500), QSize(88, 88), area, 2);
    check("贴右边", f1 == QPoint(1832, 456), QStringLiteral("(%1,%2)").arg(f1.x()).arg(f1.y()));
    const QPoint f2 = BallWindow::flushPosition(QPoint(1000, 500), QSize(24, 88), area, 1);
    check("贴左边条形", f2 == QPoint(0, 456), QStringLiteral("(%1,%2) size=%3x%4").arg(f2.x()).arg(f2.y()).arg(24).arg(88));

    int sizeLo = 64, sizeHi = 160;
    const int ballSize = config->getInt("ball.size");
    const bool sizeRangeOk = config->intRange("ball.size", &sizeLo, &sizeHi) && ballSize >= sizeLo && ballSize <= sizeHi;
    check("配置球径在允许范围", sizeRangeOk, QStringLiteral("%1（%2~%3）").arg(ballSize).arg(sizeLo).arg(sizeHi));
    check("配置默认吸附阈值", config->getInt("snap.threshold") == 20, QStringLiteral("%1").arg(config->getInt("snap.threshold")));

    BoostResult result;
    BoostTask task;
    QObject::connect(&task, &BoostTask::finished, &task, [&result](const BoostResult& r) { result = r; },
                     Qt::DirectConnection);
    task.run();
    check("加速引擎执行", result.ok, QStringLiteral("处理 %1 进程，跳过 %2，耗时 %3 ms")
                                    .arg(result.processes).arg(result.skipped).arg(result.elapsedMs));
    check("加速前后有采样", result.beforeMB > 0 && result.afterMB > 0,
          QStringLiteral("%1MB -> %2MB，释放 %3MB").arg(result.beforeMB).arg(result.afterMB).arg(result.freedMB));

    QFile out(paths::dataRoot() + "/selftest.txt");
    if (out.open(QIODevice::WriteOnly | QIODevice::Text)) {
        QTextStream ts(&out);
        ts.setEncoding(QStringConverter::Utf8);
        ts << "加速球 Qt 版自检  v" << app::VERSION << "\n";
        for (const QString& line : report) {
            ts << line << '\n';
        }
        ts << QStringLiteral("结果：%1 失败").arg(failures) << '\n';
    }
    logger::info("selftest", QStringLiteral("自检结束，失败 %1 项").arg(failures));
    return failures;
}

int runCleanSelfTest(Config* config) {
    Q_UNUSED(config)
    QStringList report;
    int failures = 0;
    const auto flushReport = [&report, &failures]() {
        QFile out(paths::dataRoot() + "/clean-selftest.txt");
        if (out.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
            QTextStream ts(&out);
            ts.setEncoding(QStringConverter::Utf8);
            ts << "清理与存储自检 v" << app::VERSION << "\n";
            for (const QString& line : report) {
                ts << line << '\n';
            }
            ts << QStringLiteral("结果：%1 失败").arg(failures) << '\n';
        }
    };
    // 每一段开始前落一条日志：自检卡在哪里，看日志最后一行即可。
    const auto stage = [](const char* name) { logger::info("selftest", QString::fromLatin1(name)); };
    const auto check = [&report, &failures, &flushReport](const QString& name, bool ok, const QString& detail) {
        report << QStringLiteral("%1 %2  %3").arg(ok ? QStringLiteral("PASS") : QStringLiteral("FAIL"), name, detail);
        if (!ok) {
            ++failures;
        }
        flushReport();
    };

    stage("清理自检：读取规则");
    QString error;
    const QVector<clean_rules::RuleGroup> groups = clean_rules::loadRules(clean_rules::defaultRulesPath(), &error);
    int ruleCount = 0;
    for (const clean_rules::RuleGroup& group : groups) {
        ruleCount += group.items.size();
    }
    check(QStringLiteral("清理规则加载"), !groups.isEmpty() && ruleCount > 0,
          QStringLiteral("%1 组 / %2 项 · %3%4")
              .arg(groups.size())
              .arg(ruleCount)
              .arg(clean_rules::defaultRulesPath())
              .arg(error.isEmpty() ? QString() : QStringLiteral("，错误：") + error));

    stage("清理自检：归一 TEMP");
    const QString temp = clean_rules::normalizePath(QStringLiteral("%TEMP%"));
    check(QStringLiteral("TEMP 归一"), QFileInfo::exists(temp), temp);

    clean_rules::RuleItem probe;
    probe.id = QStringLiteral("selftest");
    probe.name = QStringLiteral("自检");
    probe.risk = clean_rules::RISK_GREEN;
    probe.channel = clean_rules::CHANNEL_DELETABLE;

    QString reason;
    QString channel = clean_rules::resolveChannel(temp, probe, &reason);
    check(QStringLiteral("TEMP 走永久删除"), channel == clean_rules::CHANNEL_DELETABLE, channel + reason);

    const QString system32 = clean_rules::systemRoot() + QStringLiteral("/System32");
    reason.clear();
    channel = clean_rules::resolveChannel(system32, probe, &reason);
    check(QStringLiteral("系统目录被拦下"), channel.isEmpty() && !reason.isEmpty(), reason);

    const QString programPath = clean_rules::programFilesRoots().value(0) + QStringLiteral("/Steam/appcache");
    reason.clear();
    channel = clean_rules::resolveChannel(programPath, probe, &reason);
    check(QStringLiteral("程序目录强制隔离"), channel == clean_rules::CHANNEL_QUARANTINE, channel);

    check(QStringLiteral("微信/QQ 目录识别"),
          clean_rules::isWechatQqPath(QStringLiteral("C:/Users/demo/Documents/WeChat Files/abc")), QString());

    stage("清理自检：读取卷容量");
    const storage_scan::VolumeInfo volume = storage_scan::volumeInfo(QStringLiteral("C:/"));
    check(QStringLiteral("卷容量读取"), volume.valid && volume.total > 0,
          QStringLiteral("%1 / %2（%3%）")
              .arg(storage_scan::humanSize(volume.used), storage_scan::humanSize(volume.total))
              .arg(volume.usedPercent));

    stage("清理自检：统计 C 盘顶层目录");
    const storage_scan::StorageReport storage = storage_scan::analyze(QStringLiteral("C:/"), 1200);
    check(QStringLiteral("顶层目录统计"), storage.scanned && !storage.topDirs.isEmpty(),
          QStringLiteral("%1 个目录，用时 %2 ms%3")
              .arg(storage.topDirs.size())
              .arg(storage.elapsedMs)
              .arg(storage.truncated ? QStringLiteral("，达到时间上限") : QString()));

    stage("清理自检：扫描清理清单");
    QElapsedTimer timer;
    timer.start();
    const junkscan::JunkReport scanReport = junkscan::scan(false);
    check(QStringLiteral("清理清单扫描"), scanReport.count() > 0,
          QStringLiteral("绿 %1 / 黄 %2 / 红 %3，用时 %4 ms")
              .arg(scanReport.greenCount)
              .arg(scanReport.yellowCount)
              .arg(scanReport.redCount)
              .arg(timer.elapsed()));

    stage("清理自检：生成本地清单映射");
    QVector<clean_exec::CleanItem> items;
    for (const junkscan::JunkItem& junk : scanReport.items) {
        clean_exec::CleanItem item;
        item.ruleId = junk.key.section(QLatin1Char('|'), 0, 0);
        item.name = junk.name;
        item.path = junk.path;
        item.risk = junk.tier;
        item.channel = junk.channel;
        item.isDir = junk.isDir;
        item.size = junk.size;
        item.files = junk.files;
        items << item;
    }
    stage("清理自检：演练清理");
    const clean_exec::CleanReport dry = clean_exec::run(items, paths::quarantineDir(), clean_exec::ProgressFn(), true);
    check(QStringLiteral("演练不落地"), dry.ok + dry.failed == items.size(),
          QStringLiteral("成功 %1，失败 %2，预计可释放 %3")
              .arg(dry.ok)
              .arg(dry.failed)
              .arg(storage_scan::humanSize(dry.freed())));

    stage("清理自检：忽略名单读写");
    const QString ignoreKey = QStringLiteral("selftest|ignored");
    ignore_list::add(ignoreKey, QStringLiteral("C:/Temp/accelball-selftest"), QStringLiteral("自检"));
    check(QStringLiteral("忽略名单写入"),
          ignore_list::isIgnored(ignoreKey, QStringLiteral("C:/Temp/accelball-selftest")), ignore_list::fileName());
    ignore_list::removeMatching(ignoreKey, QStringLiteral("C:/Temp/accelball-selftest"));
    check(QStringLiteral("忽略名单移除"),
          !ignore_list::isIgnored(ignoreKey, QStringLiteral("C:/Temp/accelball-selftest")), QString());

    stage("清理自检：完成");
    flushReport();
    logger::info("selftest", QStringLiteral("清理自检结束，失败 %1 项").arg(failures));
    return failures;
}

int runClipSelfTest(Config* config) {
    Q_UNUSED(config);
    QStringList report;
    int failures = 0;
    const auto check = [&](const QString& name, bool ok, const QString& detail = QString()) {
        report << QStringLiteral("%1 %2%3").arg(ok ? QStringLiteral("PASS") : QStringLiteral("FAIL"), name,
                                                detail.isEmpty() ? QString() : QStringLiteral("：") + detail);
        if (!ok) {
            ++failures;
        }
    };
    const auto flush = [&]() {
        QFile out(paths::dataRoot() + QStringLiteral("/clip-selftest.txt"));
        if (out.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
            QTextStream stream(&out);
            stream << QStringLiteral("加速球 Qt 版剪贴板自检 v%1\n").arg(QString::fromLatin1(app::VERSION));
            for (const QString& line : report) {
                stream << line << '\n';
            }
            stream << QStringLiteral("结果：%1 失败\n").arg(failures);
        }
    };
    const QString db = paths::clipboardDir() + QStringLiteral("/clip-selftest.db");
    for (const QString& suffix : {QString(), QStringLiteral("-wal"), QStringLiteral("-shm")}) {
        QFile::remove(db + suffix);
    }
    ClipStore store(db, 4, true);
    check(QStringLiteral("剪贴板库打开"), store.ok(), store.ok() ? store.dbPath() : store.error());

    check(QStringLiteral("敏感识别：身份证"), detectSensitive(QStringLiteral("11010119900307123X")));
    check(QStringLiteral("敏感识别：手机号"), detectSensitive(QStringLiteral("13800138000")));
    check(QStringLiteral("敏感识别：密码关键词"), detectSensitive(QStringLiteral("账号密码：P@ssw0rd!2026")));
    check(QStringLiteral("敏感识别：普通文本不误报"), !detectSensitive(QStringLiteral("今天下午三点开会，记得带笔记本")));

    store.addText(QStringLiteral("第一条普通文本：加速球剪贴板自检"), QStringLiteral("自检"));
    store.addText(QStringLiteral("账号密码：P@ssw0rd!2026"), QStringLiteral("自检"));
    const auto duplicate = store.addText(QStringLiteral("第一条普通文本：加速球剪贴板自检"), QStringLiteral("自检2"));
    QVector<ClipItem> items = store.query(QString(), false, false, QString(), QString(), 0);
    check(QStringLiteral("重复文本只刷新时间、不新增"), !duplicate.first && items.size() == 2,
          QStringLiteral("现有 %1 条，返回「%2」").arg(items.size()).arg(duplicate.second));

    bool sensitiveMarked = false;
    qint64 favoriteId = 0;
    for (const ClipItem& item : items) {
        if (item.sensitive) {
            sensitiveMarked = true;
        }
        if (item.content.startsWith(QStringLiteral("第一条"))) {
            favoriteId = item.id;
        }
    }
    check(QStringLiteral("密码文本被标敏感"), sensitiveMarked);
    check(QStringLiteral("普通文本未标敏感"), !store.query(QStringLiteral("第一条"), false, false, QString(), QString(), 0)
                                                .value(0).sensitive);

    QImage image(96, 64, QImage::Format_ARGB32);
    image.fill(QColor(QStringLiteral("#3DDC84")));
    QByteArray png;
    QBuffer buffer(&png);
    buffer.open(QIODevice::WriteOnly);
    image.save(&buffer, "PNG");
    const auto imageResult = store.addImage(png, image.width(), image.height(), QStringLiteral("自检"));
    const QVector<ClipItem> images = store.query(QString(), false, false, QStringLiteral("自检"),
                                                 QStringLiteral("image"), 0);
    check(QStringLiteral("图片入库"), imageResult.first && images.size() == 1,
          QStringLiteral("kind=%1").arg(images.isEmpty() ? QStringLiteral("?") : images.first().kind));
    check(QStringLiteral("图片文件落盘"), !images.isEmpty() && QFile::exists(images.first().imagePath));

    const auto filesResult = store.addFiles({paths::dataRoot() + QStringLiteral("/selftest.txt")},
                                            QStringLiteral("自检"));
    const QVector<ClipItem> files = store.query(QString(), false, false, QString(), QStringLiteral("files"), 0);
    check(QStringLiteral("文件清单入库"), filesResult.first && !files.isEmpty() && files.first().files().size() == 1);

    bool favorite = false;
    store.toggleFavorite(favoriteId, &favorite);
    check(QStringLiteral("收藏生效"), favorite && store.query(QString(), true, false, QString(), QString(), 0).size() == 1);

    // 上限最低 50（和 clip.max_items 的 schema 一致），所以按 50 来验淘汰
    store.setLimits(50, true);
    for (int i = 0; i < 52; ++i) {
        store.addText(QStringLiteral("剪贴板上限自检第 %1 条").arg(i), QStringLiteral("自检"));
    }
    check(QStringLiteral("超上限自动淘汰"), store.stats().value(QStringLiteral("total")) <= 50,
          QStringLiteral("剩 %1 条（上限 50）").arg(store.stats().value(QStringLiteral("total"))));
    check(QStringLiteral("收藏项不被淘汰"), store.query(QString(), true, false, QString(), QString(), 0).size() == 1);

    items = store.query(QString(), false, false, QString(), QString(), 0);
    QVector<qint64> doomed;
    for (const ClipItem& item : items) {
        if (!item.favorite) {
            doomed << item.id;
        }
    }
    const int removed = store.deleteMany(doomed);
    check(QStringLiteral("批量删除"), removed == doomed.size(), QStringLiteral("删了 %1 条").arg(removed));

    store.clearAll(false, false);
    check(QStringLiteral("清空时保留收藏"), store.stats().value(QStringLiteral("total")) == 1);
    store.clearAll(true, true);
    check(QStringLiteral("全量清空"), store.stats().value(QStringLiteral("total")) == 0);

    flush();
    logger::info("selftest", QStringLiteral("剪贴板自检结束，失败 %1 项").arg(failures));
    return failures;
}

int runServiceSelfTest() {
    QStringList report;
    int failures = 0;
    const auto check = [&report, &failures](const QString& name, bool ok, const QString& detail) {
        report << QStringLiteral("%1 %2  %3").arg(ok ? "PASS" : "FAIL", name, detail);
        if (!ok) {
            ++failures;
        }
    };

    using namespace deep_boost;
    const auto gentle = planFor(QStringLiteral("gentle"));
    const auto standard = planFor(QStringLiteral("standard"));
    const auto full = planFor(QStringLiteral("full"));
    check(QStringLiteral("力度方案数量"), gentle.size() == 2 && standard.size() == 2 && full.size() == 4,
          QStringLiteral("gentle=%1 standard=%2 full=%3").arg(gentle.size()).arg(standard.size()).arg(full.size()));
    check(QStringLiteral("默认力度"), defaultStrength() == QLatin1String("standard"), defaultStrength());
    check(QStringLiteral("状态文案成功"), statusText(0).contains(QStringLiteral("成功")), statusText(0));
    check(QStringLiteral("状态文案权限"), statusText(0xC0000061).contains(QStringLiteral("权限")), statusText(0xC0000061));
    const int cacheMB = systemCacheMB();
    check(QStringLiteral("系统缓存估算"), cacheMB >= 0, QStringLiteral("%1 MB").arg(cacheMB));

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
    check(QStringLiteral("深度结果 JSON 往返"),
          back.availAfterMB == 1400 && back.freedMB() == 400 && back.cacheFreedMB() == 200 &&
              back.steps.size() == 1 && back.steps.first().ok && back.strength == QLatin1String("standard"),
          QStringLiteral("freed=%1 cache=%2 steps=%3").arg(back.freedMB()).arg(back.cacheFreedMB()).arg(back.steps.size()));

    check(QStringLiteral("服务路径带 --service"), deep_client::expectedServicePath().endsWith(QStringLiteral(" --service")),
          deep_client::expectedServicePath());
    check(QStringLiteral("路径比较忽略大小写"),
          deep_client::sameBinaryPath(QStringLiteral("C:/A/B.exe"), QStringLiteral("c:/a/b.exe")),
          QStringLiteral("C:/A/B.exe vs c:/a/b.exe"));

    const QString pipe = QStringLiteral("\\\\.\\pipe\\AccelBallQtSelfTest-%1").arg(GetCurrentProcessId());
    qputenv("JSQ_DEEP_PIPE", pipe.toUtf8());
    std::atomic_bool stop{false};
    std::thread server([&stop, &pipe]() { service_host::runPipeLoop(&stop, pipe); });

    QJsonObject ping;
    for (int i = 0; i < 40 && ping.isEmpty(); ++i) {
        QThread::msleep(50);
        ping = deep_client::pipeRequest(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("ping")}}, 300);
    }
    check(QStringLiteral("管道 ping"), ping.value(QStringLiteral("ok")).toBool() &&
                                             ping.value(QStringLiteral("service")).toString() == QLatin1String("AccelBallBoost"),
          QStringLiteral("service=%1 pid=%2").arg(ping.value(QStringLiteral("service")).toString())
              .arg(ping.value(QStringLiteral("pid")).toInt()));

    const QJsonObject stats = deep_client::pipeRequest(
        QJsonObject{{QStringLiteral("cmd"), QStringLiteral("stats")}}, 1500);
    check(QStringLiteral("管道 stats"), stats.value(QStringLiteral("ok")).toBool() &&
                                             stats.value(QStringLiteral("avail_mb")).toInt() > 0,
          QStringLiteral("avail=%1MB percent=%2%").arg(stats.value(QStringLiteral("avail_mb")).toInt())
              .arg(stats.value(QStringLiteral("percent")).toInt()));

    const QJsonObject unknown = deep_client::pipeRequest(
        QJsonObject{{QStringLiteral("cmd"), QStringLiteral("不存在的命令")}}, 1500);
    check(QStringLiteral("未知命令拒绝"), !unknown.value(QStringLiteral("ok")).toBool() &&
                                               !unknown.value(QStringLiteral("error")).toString().isEmpty(),
          unknown.value(QStringLiteral("error")).toString());

    stop.store(true);
    service_host::wakePipe(pipe);
    server.join();
    qunsetenv("JSQ_DEEP_PIPE");
    check(QStringLiteral("管道线程退出"), true, QStringLiteral("wake 后正常 join"));

    QFile out(paths::dataRoot() + QStringLiteral("/service-selftest.txt"));
    if (out.open(QIODevice::WriteOnly | QIODevice::Text)) {
        QTextStream ts(&out);
        ts.setEncoding(QStringConverter::Utf8);
        ts << "加速球 Qt 版深度加速服务自检  v" << app::VERSION << "\n";
        for (const QString& line : report) {
            ts << line << '\n';
        }
        ts << "结果：" << failures << " 失败\n";
    }
    logger::info("selftest", QStringLiteral("服务自检结束，失败 %1 项").arg(failures));
    return failures;
}

int runUpdateSelfTest() {
    logger::info("selftest", QStringLiteral("更新自检开始"));
    QStringList report;
    int failures = 0;
    const auto check = [&report, &failures](const QString& name, bool ok, const QString& detail) {
        report << QStringLiteral("%1 %2  %3").arg(ok ? "PASS" : "FAIL", name, detail);
        if (!ok) ++failures;
    };

    logger::info("selftest", QStringLiteral("更新自检：版本检查"));
    check(QStringLiteral("版本解析"), updater::parseVersion(QStringLiteral("v1.2.3-beta")) == QStringLiteral("1.2.3"),
          updater::parseVersion(QStringLiteral("v1.2.3-beta")));
    check(QStringLiteral("版本比较 新"), updater::compareVersions(QStringLiteral("1.10.0"), QStringLiteral("1.9.9")) > 0,
          QStringLiteral("1.10.0 > 1.9.9"));
    check(QStringLiteral("版本比较 补零"), updater::compareVersions(QStringLiteral("1.2"), QStringLiteral("1.2.0")) == 0,
          QStringLiteral("1.2 == 1.2.0"));
    check(QStringLiteral("版本比较 旧"), updater::compareVersions(QStringLiteral("1.0.9"), QStringLiteral("1.1.0")) < 0,
          QStringLiteral("1.0.9 < 1.1.0"));

    logger::info("selftest", QStringLiteral("更新自检：说明与命令"));
    const QString notes = updater::cleanNotes(QStringLiteral("# 更新\n- 修复 **闪烁**\n\n") + QChar(96) +
                                              QStringLiteral("测试") + QChar(96));
    check(QStringLiteral("更新说明清洗"), notes.contains(QStringLiteral("· 修复 闪烁")) &&
                                               !notes.contains(QStringLiteral("**")) &&
                                               !notes.contains(QChar(96)),
          notes);
    check(QStringLiteral("更新说明限行"), updater::cleanNotes(QStringLiteral("a\nb\nc"), 2).count(QLatin1Char('\n')) == 1,
          QStringLiteral("maxLines=2"));

    const QString command = updater::installCommand(QStringLiteral("C:/tmp/加速球.exe"));
    check(QStringLiteral("安装命令静默"), command.contains(QStringLiteral("/VERYSILENT")) &&
                                               command.contains(QStringLiteral("start /wait")),
          command.left(80));

    logger::info("selftest", QStringLiteral("更新自检：SHA"));
    const QString temp = QDir::tempPath() + QStringLiteral("/jsq-update-selftest.txt");
    QFile file(temp);
    if (file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        file.write("abc");
        file.close();
    }
    const QString sha = updater::sha256File(temp);
    QFile::remove(temp);
    check(QStringLiteral("SHA256 计算"), sha == QStringLiteral("ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"), sha);

    qunsetenv("JSQ_UPDATE_DELAY_MS");
    check(QStringLiteral("自动检查延迟"), updater::autoCheckDelayMs() == 25000, QStringLiteral("%1 ms").arg(updater::autoCheckDelayMs()));

    logger::info("selftest", QStringLiteral("更新自检：配置"));
    Config* config = new Config();
    const QString originalSkip = updater::skippedVersion(*config);
    updater::UpdateInfo info;
    info.status = QStringLiteral("newer");
    info.latest = QStringLiteral("9.9.9");
    updater::markSkipped(config, info);
    check(QStringLiteral("跳过版本记录"), updater::skippedVersion(*config) == QStringLiteral("9.9.9") &&
                                                !updater::shouldPrompt(*config, info),
          updater::skippedVersion(*config));
    updater::clearSkipped(config);
    check(QStringLiteral("恢复跳过版本"), updater::skippedVersion(*config).isEmpty() && updater::shouldPrompt(*config, info),
          QStringLiteral("empty"));
    if (!originalSkip.isEmpty()) {
        updater::UpdateInfo restore;
        restore.status = QStringLiteral("newer");
        restore.latest = originalSkip;
        updater::markSkipped(config, restore);
    }
    delete config;

    logger::info("selftest", QStringLiteral("更新自检：写报告"));
    QFile out(paths::dataRoot() + QStringLiteral("/update-selftest.txt"));
    if (out.open(QIODevice::WriteOnly | QIODevice::Text)) {
        QTextStream ts(&out);
        ts.setEncoding(QStringConverter::Utf8);
        ts << "加速球 Qt 版更新自检  v" << app::VERSION << "\n";
        for (const QString& line : report) ts << line << '\n';
        ts << "结果：" << failures << " 失败\n";
    }
    logger::info("selftest", QStringLiteral("更新自检结束，失败 %1 项").arg(failures));
    return failures;
}

int runCampusSelfTest() {
    QStringList report;
    int failures = 0;
    const auto check = [&report, &failures](const QString& name, bool ok, const QString& detail) {
        report << QStringLiteral("%1 %2  %3").arg(ok ? "PASS" : "FAIL", name, detail);
        if (!ok) ++failures;
    };

    const QVector<campus::Portal> portals = campus::defaultPortals();
    check(QStringLiteral("内置门户"), portals.size() == 1 && portals.first().id == QLatin1String("swcvc") &&
                                           portals.first().baseUrl == QLatin1String("https://sfrz.swcvc.edu.cn"),
          portals.isEmpty() ? QStringLiteral("empty") : portals.first().name);
    check(QStringLiteral("内置门户无凭据"), !campus::credentialReady(portals.first()), QStringLiteral("account/password empty"));

    campus::Portal portal = portals.first();
    portal.account = QStringLiteral("20260001");
    portal.password = QStringLiteral("temp-pass");
    check(QStringLiteral("凭据齐全判断"), campus::credentialReady(portal), portal.account);

    portal.password = QStringLiteral("plain-pass");
    portal.encrypted = false;
    check(QStringLiteral("明文密码读取"), campus::getPassword(portal) == QStringLiteral("plain-pass"), QStringLiteral("plain"));

    QString error;
    const bool encryptedOk = campus::setPassword(&portal, QStringLiteral("p@ss-中文"), true, &error);
    const QString decrypted = campus::getPassword(portal, &error);
    check(QStringLiteral("DPAPI 加密往返"), encryptedOk && portal.encrypted &&
                                                portal.password.startsWith(QStringLiteral("dpapi:")) &&
                                                decrypted == QStringLiteral("p@ss-中文"),
          encryptedOk ? decrypted : error);

    const campus::WifiStatus wifi = campus::parseWifiOutput(
        QStringLiteral("    SSID                   : Campus-WiFi\n    物理地址               : AA-BB-CC-DD-EE-FF\n"));
    check(QStringLiteral("WiFi 输出解析"), wifi.connected && wifi.ssid == QStringLiteral("Campus-WiFi") &&
                                               wifi.mac == QStringLiteral("aa:bb:cc:dd:ee:ff"),
          wifi.ssid + QStringLiteral(" / ") + wifi.mac);

    const QString xml = campus::openProfileXml(QStringLiteral("A&B<测试>"));
    check(QStringLiteral("开放配置 XML"), xml.contains(QStringLiteral("<authentication>open</authentication>")) &&
                                               xml.contains(QStringLiteral("A&amp;B&lt;测试&gt;")),
          QStringLiteral("escaped"));

    check(QStringLiteral("日志路径"), !campus::logPath().isEmpty() && campus::logPath().endsWith(QStringLiteral("campus_net.log")),
          campus::logPath());

    QFile out(paths::dataRoot() + QStringLiteral("/campus-selftest.txt"));
    if (out.open(QIODevice::WriteOnly | QIODevice::Text)) {
        QTextStream ts(&out);
        ts.setEncoding(QStringConverter::Utf8);
        ts << "加速球 Qt 版校园网自检  v" << app::VERSION << "\n";
        for (const QString& line : report) ts << line << '\n';
        ts << "结果：" << failures << " 失败\n";
    }
    logger::info("selftest", QStringLiteral("校园网自检结束，失败 %1 项").arg(failures));
    return failures;
}

// 备忘：启动后的两个后台动作都延迟执行，别和球体首帧/托盘抢资源；失败只记日志或轻提示，不弹窗纠缠。
void scheduleStartupTasks(Config* config, BallWindow* ball) {
    if (config->getBool(QStringLiteral("update.auto_check"))) {
        QTimer::singleShot(updater::autoCheckDelayMs(), ball, [config, ball] {
            auto* watcher = new QFutureWatcher<updater::UpdateInfo>(ball);
            QObject::connect(watcher, &QFutureWatcher<updater::UpdateInfo>::finished, ball, [config, ball, watcher] {
                const updater::UpdateInfo info = watcher->result();
                watcher->deleteLater();
                config->set(QStringLiteral("update.last_check"), QDateTime::currentDateTime().toString(Qt::ISODate));
                if (info.hasNewer() && updater::shouldPrompt(*config, info)) {
                    auto* dialog = new UpdateDialog(config, info);
                    dialog->setAttribute(Qt::WA_DeleteOnClose, true);
                    dialog->show();
                    dialog->raise();
                    dialog->activateWindow();
                } else if (!info.hasNewer()) {
                    logger::info("updater", QStringLiteral("启动检查更新：%1 %2").arg(info.status, info.message));
                }
            });
            watcher->setFuture(QtConcurrent::run([] { return updater::fetchLatest(); }));
        });
    }

    if (config->getBool(QStringLiteral("campus.auto_login")) && campus::autoLoginReady(*config)) {
        QTimer::singleShot(9000, ball, [config, ball] {
            auto* watcher = new QFutureWatcher<campus::LoginResult>(ball);
            QObject::connect(watcher, &QFutureWatcher<campus::LoginResult>::finished, ball, [ball, watcher] {
                const campus::LoginResult result = watcher->result();
                watcher->deleteLater();
                ball->showToast(result.ok ? QStringLiteral("校园网已连接") : QStringLiteral("校园网自动登录没成功"),
                                result.message, false);
            });
            watcher->setFuture(QtConcurrent::run([config] { return campus::runOnce(config, false); }));
        });
    }
}

}  // namespace

int main(int argc, char* argv[]) {
    // 备忘：--service 必须在 QApplication 之前；服务是 LocalSystem 的 windowed exe，进来不能碰 Qt GUI。
    const QStringList rawArgs = wideArguments();
    if (rawArgs.contains(QStringLiteral("--service"))) {
        service_host::runAsService();
        return 0;
    }
    if (rawArgs.contains(QStringLiteral("--install-service")) ||
        rawArgs.contains(QStringLiteral("--uninstall-service"))) {
        QCoreApplication app(argc, argv);
        QCoreApplication::setApplicationName(QStringLiteral("加速球"));
        QCoreApplication::setApplicationVersion(QString::fromLatin1(app::VERSION));
        QCoreApplication::setOrganizationName(QStringLiteral("书写晴天"));
        logger::setup();
        const QString action = rawArgs.contains(QStringLiteral("--install-service"))
                                   ? QStringLiteral("install")
                                   : QStringLiteral("uninstall");
        const QJsonObject result = deep_client::runAndReport(action);
        return result.value(QStringLiteral("ok")).toBool() ? 0 : 1;
    }

    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("加速球"));
    QApplication::setApplicationVersion(QString::fromLatin1(app::VERSION));
    QApplication::setOrganizationName(QStringLiteral("书写晴天"));
    QApplication::setQuitOnLastWindowClosed(false);

    logger::setup();
    Config config;

    const QStringList args = app.arguments();
    if (args.contains(QStringLiteral("--service-selftest"))) {
        return runServiceSelfTest();
    }
    if (args.contains(QStringLiteral("--update-selftest"))) {
        return runUpdateSelfTest();
    }
    if (args.contains(QStringLiteral("--campus-selftest"))) {
        return runCampusSelfTest();
    }
    if (args.contains(QStringLiteral("--clip-selftest"))) {
        return runClipSelfTest(&config);
    }
    if (args.contains(QStringLiteral("--clean-selftest"))) {
        return runCleanSelfTest(&config);
    }
    if (args.contains(QStringLiteral("--selftest"))) {
        return runSelfTest(&config);
    }

    app.setWindowIcon(brand::ballIcon());

    // 备忘：加速页的服务状态是异步检查的，单独给一个延时截图入口，别和普通设置截图抢时间。
    const int serviceCapture = args.indexOf(QStringLiteral("--capture-service"));
    if (serviceCapture >= 0 && serviceCapture + 1 < args.size()) {
        const QString outDir = args.at(serviceCapture + 1);
        QDir().mkpath(outDir);
        QTimer::singleShot(500, &app, [&app, &config, outDir]() {
            SettingsWindow* settings = new SettingsWindow(&config);
            settings->show();
            settings->showPage(QStringLiteral("加速"));
            QTimer::singleShot(2600, settings, [&app, settings, outDir]() {
                QCoreApplication::processEvents();
                settings->grab().save(outDir + QStringLiteral("/settings-service.png"));
                settings->hide();
                delete settings;
                app.quit();
            });
        });
        return app.exec();
    }

    // 备忘：更新弹窗和校园网页都要看真实排版，所以各给一个独立截图入口。
    const int updateCapture = args.indexOf(QStringLiteral("--capture-update"));
    if (updateCapture >= 0 && updateCapture + 1 < args.size()) {
        const QString outDir = args.at(updateCapture + 1);
        QDir().mkpath(outDir);
        QTimer::singleShot(500, &app, [&app, &config, outDir]() {
            SettingsWindow* settings = new SettingsWindow(&config);
            settings->show();
            settings->showPage(QStringLiteral("关于作者"));
            QTimer::singleShot(700, settings, [&app, &config, settings, outDir]() {
                if (auto* area = settings->findChild<QScrollArea*>()) {
                    area->verticalScrollBar()->setValue(area->verticalScrollBar()->maximum());
                }
                QCoreApplication::processEvents();
                settings->grab().save(outDir + QStringLiteral("/settings-update.png"));
                settings->hide();
                delete settings;

                updater::UpdateInfo info;
                info.status = QStringLiteral("newer");
                info.latest = QStringLiteral("1.2.0");
                info.pageUrl = QStringLiteral("https://gitee.com/sxqtsxqt/accelerating-ball/releases");
                info.assetUrl = QStringLiteral("https://gitee.com/sxqtsxqt/accelerating-ball/releases/download/v1.2.0/AccelBall-1.2.0.exe");
                info.notes = QStringLiteral("- 剪贴板支持图片和文件，历史条数上限可调。\n- 清理窗口新增按软件分组，扫描时能看到百分比。\n- 修复托盘菜单偶尔点不开的问题。");
                auto* dialog = new UpdateDialog(&config, info);
                dialog->show();
                QTimer::singleShot(600, dialog, [&app, dialog, outDir]() {
                    QCoreApplication::processEvents();
                    dialog->grab().save(outDir + QStringLiteral("/update-dialog.png"));
                    dialog->close();
                    delete dialog;
                    app.quit();
                });
            });
        });
        return app.exec();
    }

    const int campusCapture = args.indexOf(QStringLiteral("--capture-campus"));
    if (campusCapture >= 0 && campusCapture + 1 < args.size()) {
        const QString outDir = args.at(campusCapture + 1);
        QDir().mkpath(outDir);
        QTimer::singleShot(500, &app, [&app, &config, outDir]() {
            CampusWindow* window = new CampusWindow(&config);
            window->show();
            QTimer::singleShot(900, window, [&app, window, outDir]() {
                QCoreApplication::processEvents();
                window->grab().save(outDir + QStringLiteral("/campus-window.png"));
                window->hide();
                delete window;
                app.quit();
            });
        });
        return app.exec();
    }

    // 备忘：截图模式是给自己验界面用的，截完就退，不常驻托盘。
    if (args.contains(QStringLiteral("--capture-settings"))) {
        QTimer::singleShot(700, &app, [&app, &config]() {
            SettingsWindow* settings = new SettingsWindow(&config);
            settings->show();
            QCoreApplication::processEvents();
            const QString outDir = QStringLiteral("captures/设置");
            QDir().mkpath(outDir);
            const QStringList pages = {QStringLiteral("球体与贴边"), QStringLiteral("加速"), QStringLiteral("剪贴板"),
                                       QStringLiteral("存储与清理"), QStringLiteral("数据位置"), QStringLiteral("启动"),
                                       QStringLiteral("关于作者")};
            for (int i = 0; i < pages.size(); ++i) {
                settings->showPage(pages.at(i));
                QCoreApplication::processEvents();
                settings->grab().save(outDir + QStringLiteral("/settings-%1.png").arg(i + 1, 2, 10, QLatin1Char('0')));
            }
            settings->showAdvancedPage();
            QCoreApplication::processEvents();
            settings->grab().save(outDir + QStringLiteral("/settings-08.png"));
            settings->hide();
            delete settings;
            app.quit();
        });
        return app.exec();
    }

    // 备忘：清理窗口的 C 盘分析最长 90 秒，这里先截一张「扫描中」看进度条，再等扫描结束截结果。
    const int cleanCapture = args.indexOf(QStringLiteral("--capture-clean"));
    if (cleanCapture >= 0 && cleanCapture + 1 < args.size()) {
        const QString outDir = args.at(cleanCapture + 1);
        QDir().mkpath(outDir);
        QTimer::singleShot(500, &app, [&app, &config, outDir]() {
            CleanWindow* window = new CleanWindow(&config);
            window->show();
            auto* poll = new QTimer(window);
            poll->setInterval(400);
            auto clock = std::make_shared<QElapsedTimer>();
            clock->start();
            auto progressSaved = std::make_shared<bool>(false);
            QObject::connect(poll, &QTimer::timeout, window, [&app, window, poll, outDir, clock, progressSaved]() {
                const qint64 ms = clock->elapsed();
                if (!*progressSaved && ms > 4000 && window->isBusy()) {
                    *progressSaved = true;
                    QCoreApplication::processEvents();
                    window->grab().save(outDir + QStringLiteral("/clean-00-progress.png"));
                }
                if (window->isBusy() && ms < 300000) {
                    return;
                }
                poll->stop();
                QCoreApplication::processEvents();
                window->grab().save(outDir + QStringLiteral("/clean-01-quick.png"));
                if (auto* combo = window->findChild<QComboBox*>()) {
                    combo->setCurrentIndex(1);
                    QCoreApplication::processEvents();
                    window->grab().save(outDir + QStringLiteral("/clean-02-tier.png"));
                }
                window->hide();
                delete window;
                app.quit();
            });
            poll->start();
        });
        return app.exec();
    }

    const int captureIndex = args.indexOf(QStringLiteral("--capture"));
    if (captureIndex >= 0 && captureIndex + 1 < args.size()) {
        const QString outDir = args.at(captureIndex + 1);
        BallWindow* ball = new BallWindow(&config);
        ball->show();
        QCoreApplication::processEvents();
        ball->captureDebug(outDir);
        ball->hide();
        delete ball;
        return 0;
    }

    const int clipCaptureIndex = args.indexOf(QStringLiteral("--capture-clip"));
    if (clipCaptureIndex >= 0 && clipCaptureIndex + 1 < args.size()) {
        const QString outDir = args.at(clipCaptureIndex + 1);
        QDir().mkpath(outDir);
        ClipStore store;
        if (store.stats().value(QStringLiteral("total")) == 0) {
            store.addText(QStringLiteral("Qt 6.8.3 已装好，windeployqt 记得带 imageformats，奶娃皮肤的 webp 要靠它。"),
                          QStringLiteral("VS Code"));
            store.addText(QStringLiteral("账号：think\n密码：P@ssw0rd!2026\n（演示用的假密码，别当真）"),
                          QStringLiteral("Chrome"));
            store.addText(QStringLiteral("C:/Users/think/AppData/Local/Temp 里的临时文件可以清，别的地方别乱动。"),
                          QStringLiteral("资源管理器"));
            const QString samples = paths::clipboardDir() + QStringLiteral("/samples");
            QDir().mkpath(samples);
            QStringList files;
            for (const QString& name : {QStringLiteral("会议记录.txt"), QStringLiteral("预算表.txt")}) {
                const QString path = samples + QStringLiteral("/") + name;
                QFile file(path);
                if (file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
                    file.write("demo");
                }
                files << path;
            }
            store.addFiles(files, QStringLiteral("资源管理器"));
            QImage image(640, 400, QImage::Format_ARGB32);
            image.fill(QColor(QStringLiteral("#3DDC84")));
            QByteArray png;
            QBuffer buffer(&png);
            buffer.open(QIODevice::WriteOnly);
            image.save(&buffer, "PNG");
            store.addImage(png, image.width(), image.height(), QStringLiteral("画图"));
            const QVector<ClipItem> newest = store.query(QString(), false, false, QString(), QString(), 0, 2);
            for (const ClipItem& item : newest) {
                bool fav = false;
                store.toggleFavorite(item.id, &fav);
            }
        }
        ClipWindow window(&store, nullptr);
        window.show();
        QTimer::singleShot(800, &window, [&window, outDir] {
            window.grab().save(outDir + QStringLiteral("/clip-01-list.png"));
        });
        QTimer::singleShot(1000, &window, [&window, outDir] {
            auto* favOnly = window.findChild<QCheckBox*>();
            if (favOnly == nullptr) {
                qApp->quit();
                return;
            }
            favOnly->setChecked(true);
            QTimer::singleShot(400, &window, [&window, outDir] {
                window.grab().save(outDir + QStringLiteral("/clip-02-favorite.png"));
                qApp->quit();
            });
        });
        return app.exec();
    }

    // 提醒（Qt）：单实例用 QLocalServer 占个名字，抢不到就说明已经有一个在跑。
    QLocalSocket probe;
    probe.connectToServer(QStringLiteral("AccelBallQt-single-instance"));
    if (probe.waitForConnected(200)) {
        logger::info("app", QStringLiteral("检测到已有实例，本次启动直接退出"));
        return 0;
    }
    QLocalServer::removeServer(QStringLiteral("AccelBallQt-single-instance"));
    QLocalServer server;
    if (!server.listen(QStringLiteral("AccelBallQt-single-instance"))) {
        logger::warn("app", QStringLiteral("单实例监听失败：%1").arg(server.errorString()));
    }

    ClipStore clipStore(QString(), config.getInt(QStringLiteral("clip.max_items")),
                        config.getBool(QStringLiteral("clip.mark_sensitive")));
    ClipListener clipListener(&clipStore, &config);
    BallWindow ball(&config);
    ball.attachClipboard(&clipStore, &clipListener);
    Tray tray(&ball);
    QObject::connect(&ball, &BallWindow::percentChanged, &tray,
                     [&ball, &tray](int percent) { tray.setState(percent, ball.isBusy()); });
    QObject::connect(&ball, &BallWindow::busyChanged, &tray,
                     [&ball, &tray](bool busy) { tray.setState(ball.currentPercent(), busy); });
    QObject::connect(&app, &QCoreApplication::aboutToQuit, &tray, &Tray::hide);

    if (args.contains(QStringLiteral("--open-settings"))) {
        QTimer::singleShot(400, &ball, [&ball]() { ball.openSettings(); });
    }

    scheduleStartupTasks(&config, &ball);

    ball.show();
    tray.show();
    tray.setState(ball.currentPercent(), ball.isBusy());
    logger::info("app", QStringLiteral("加速球已进入托盘运行"));
    return app.exec();
}
