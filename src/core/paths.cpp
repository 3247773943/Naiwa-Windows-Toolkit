// 备忘：新工作台的数据只放 LocalAppData，不再跟 exe 旁边混。
#include "core/paths.h"

#include <QCoreApplication>
#include <QDir>
#include <QStandardPaths>

namespace paths {

QString dataDir() {
    const QString base = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
    return QDir(base).filePath(QStringLiteral("NaiwaWorkbench"));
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
