// 备忘：新工作台的数据只放 LocalAppData，不再跟 exe 旁边混。
#include "core/paths.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStandardPaths>

namespace {

bool usable(const QString& path) {
    if (path.isEmpty()) {
        return false;
    }
    if (!QDir().mkpath(path)) {
        return false;
    }
    QFile probe(QDir(path).filePath(QStringLiteral(".write-probe")));
    if (!probe.open(QIODevice::WriteOnly)) {
        return false;
    }
    probe.close();
    probe.remove();
    return true;
}

QString resolveDataDir() {
    // 备忘：优先级固定，别在别处再拼一套路径。
    const QString env = QDir::fromNativeSeparators(qEnvironmentVariable("NAIWA_DATA_DIR")).trimmed();
    if (!env.isEmpty() && usable(env)) {
        return QDir(env).absolutePath();
    }
    const QString flag = QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("portable.flag"));
    if (QFileInfo::exists(flag)) {
        const QString portable = QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("data"));
        if (usable(portable)) {
            return QDir(portable).absolutePath();
        }
    }
    const QString base = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
    return QDir(base).filePath(QStringLiteral("NaiwaWorkbench"));
}

} // namespace

namespace paths {

QString dataDir() {
    static const QString dir = resolveDataDir();
    return dir;
}

bool portable() {
    return QFileInfo::exists(portableFlagFile())
        && QFileInfo(dataDir()).absoluteFilePath().startsWith(
               QFileInfo(QCoreApplication::applicationDirPath()).absoluteFilePath() + QLatin1Char('/'),
               Qt::CaseInsensitive);
}

QString portableFlagFile() {
    return QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("portable.flag"));
}

QString configDir() {
    return QDir(dataDir()).filePath(QStringLiteral("config"));
}

QString configFile() {
    return QDir(configDir()).filePath(QStringLiteral("配置.json"));
}

QString programDir() {
    return QCoreApplication::applicationDirPath();
}

QString resourceFile(const QString& name) {
    return QDir(QDir(programDir()).filePath(QStringLiteral("resources"))).filePath(name);
}

QString quarantineDir() {
    return QDir(dataDir()).filePath(QStringLiteral("clean/quarantine"));
}

QString logDir() {
    return QDir(dataDir()).filePath(QStringLiteral("logs"));
}

QString clipboardDir() {
    return QDir(dataDir()).filePath(QStringLiteral("clipboard"));
}

QString cursorDir() {
    return QDir(dataDir()).filePath(QStringLiteral("cursor"));
}

QString cacheDir() {
    return QDir(dataDir()).filePath(QStringLiteral("cache"));
}

QString backgroundDir() {
    return QDir(dataDir()).filePath(QStringLiteral("background"));
}

QString ensureDirs() {
    QDir d;
    d.mkpath(dataDir());
    d.mkpath(logDir());
    d.mkpath(clipboardDir());
    d.mkpath(cacheDir());
    d.mkpath(backgroundDir());
    d.mkpath(configDir());
    d.mkpath(quarantineDir());
    d.mkpath(QDir(dataDir()).filePath(QStringLiteral("cursor/backup")));
    return dataDir();
}

QString exePath() {
    return QCoreApplication::applicationFilePath();
}

} // namespace paths
