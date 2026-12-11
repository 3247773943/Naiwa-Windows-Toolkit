#include "core/log.h"

#include "core/paths.h"
#include "core/version.h"

#include <QDate>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QMutex>
#include <QTextStream>
#include <QTime>

namespace {

QMutex g_mutex;
QFile* g_file = nullptr;
QString g_path;
bool g_ready = false;

void writeLine(const char* level, const QString& tag, const QString& message) {
    QMutexLocker lock(&g_mutex);
    const QString line = QStringLiteral("%1 %2 [%3] %4: %5")
                             .arg(app::BRAND_CHAR,
                                  QDateTime::currentDateTime().toString("yyyy-MM-dd HH:mm:ss"),
                                  QString::fromLatin1(level), tag, message);
    if (g_file != nullptr) {
        QTextStream ts(g_file);
        ts.setEncoding(QStringConverter::Utf8);
        ts << line << '\n';
        ts.flush();
    }
    qDebug().noquote() << line;
}

}  // namespace

namespace logger {

void setup(const QString& level) {
    Q_UNUSED(level);
    if (!paths::ensureDirs()) {
        qWarning("加速球：数据目录创建失败，只剩控制台日志");
        return;
    }
    g_path = paths::logsDir() + "/" + app::BRAND_CHAR + "-" + QDate::currentDate().toString("yyyyMMdd") + ".log";
    g_file = new QFile(g_path);
    if (!g_file->open(QIODevice::Append | QIODevice::Text)) {
        qWarning() << "加速球：日志文件打开失败" << g_path;
        delete g_file;
        g_file = nullptr;
        return;
    }
    g_ready = true;
    info("app", QStringLiteral("加速球 v%1 启动（日志就绪）").arg(QString::fromLatin1(app::VERSION)));
}

void info(const QString& tag, const QString& message) { writeLine("INFO", tag, message); }
void warn(const QString& tag, const QString& message) { writeLine("WARN", tag, message); }
void error(const QString& tag, const QString& message) { writeLine("ERROR", tag, message); }

QString logFilePath() { return g_path; }

}
