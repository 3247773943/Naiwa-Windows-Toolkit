#include "core/projector_paths.h"

#include "core/paths.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMutex>
#include <QMutexLocker>

namespace {

QMutex g_logMutex;

QString firstExisting(const QStringList& candidates) {
    for (const QString& path : candidates) {
        if (QFileInfo::exists(path)) return path;
    }
    return QString();
}

}  // namespace

namespace projector_paths {

QString toolsDir() {
    return QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("tools"));
}

QString adbPath() {
    const QString base = toolsDir();
    return firstExisting({
        base + QStringLiteral("/adb/adb.exe"),
        base + QStringLiteral("/adb/platform-tools/adb.exe"),
        base + QStringLiteral("/scrcpy/adb.exe"),
        base + QStringLiteral("/adb.exe"),
    });
}

QString scrcpyDir() {
    return toolsDir() + QStringLiteral("/scrcpy");
}

QString scrcpyPath() {
    const QString base = toolsDir();
    return firstExisting({
        base + QStringLiteral("/scrcpy/scrcpy.exe"),
        base + QStringLiteral("/scrcpy.exe"),
        base + QStringLiteral("/scrcpy/scrcpy-win64-v5.0.1/scrcpy.exe"),
    });
}

bool toolsReady(QString* detail) {
    const QString adb = adbPath();
    const QString scrcpy = scrcpyPath();
    const QString server = scrcpyDir() + QStringLiteral("/scrcpy-server");
    if (adb.isEmpty()) {
        if (detail) *detail = QStringLiteral("缺少 adb.exe，请重新安装奶娃工作台。");
        return false;
    }
    if (scrcpy.isEmpty()) {
        if (detail) *detail = QStringLiteral("缺少 scrcpy.exe，请重新安装奶娃工作台。");
        return false;
    }
    if (!QFileInfo::exists(server)) {
        if (detail) *detail = QStringLiteral("缺少 scrcpy-server，请重新安装奶娃工作台。");
        return false;
    }
    return true;
}

QString logPath() {
    return QDir(paths::logDir()).filePath(QStringLiteral("projector.log"));
}

void appendLog(const QString& message) {
    QMutexLocker locker(&g_logMutex);
    const QString path = logPath();
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile file(path);
    if (file.size() > 2 * 1024 * 1024) {
        const QString old2 = path + QStringLiteral(".2");
        const QString old1 = path + QStringLiteral(".1");
        QFile::remove(old2);
        QFile::rename(old1, old2);
        QFile::rename(path, old1);
    }
    if (!file.open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::Text)) return;
    file.write(QStringLiteral("[%1] %2\n")
                   .arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss")), message)
                   .toUtf8());
}

}  // namespace projector_paths
