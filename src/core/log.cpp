// 备忘：日志先保持简单，单文件按天，写失败也不影响主流程。
#include "core/log.h"

#include "core/paths.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QMutex>
#include <QMutexLocker>

namespace {

QString g_file;
QMutex g_mutex;

void writeLine(const QString& level, const QString& message) {
    QMutexLocker locker(&g_mutex);
    if (g_file.isEmpty()) {
        g_file = QDir(paths::logDir()).filePath(
            QStringLiteral("晴-") + QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd")) + QStringLiteral(".log"));
    }
    QDir().mkpath(paths::logDir());
    QFile file(g_file);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Append)) {
        return;
    }
    const QString line = QStringLiteral("[%1] [%2] %3\n")
                             .arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss")),
                                  level, message);
    file.write(line.toUtf8());
}

} // namespace

namespace applog {

void init() {
    QMutexLocker locker(&g_mutex);
    g_file = QDir(paths::logDir()).filePath(
        QStringLiteral("晴-") + QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd")) + QStringLiteral(".log"));
}

void info(const QString& message) { writeLine(QStringLiteral("INFO"), message); }
void warn(const QString& message) { writeLine(QStringLiteral("WARN"), message); }
void error(const QString& message) { writeLine(QStringLiteral("ERROR"), message); }

QString filePath() {
    QMutexLocker locker(&g_mutex);
    return g_file;
}

} // namespace applog
