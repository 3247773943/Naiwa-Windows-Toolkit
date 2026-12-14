#include "core/backup.h"

#include "core/log.h"
#include "core/paths.h"

#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryDir>

namespace backup {
namespace {

QString tarPath() {
    const QString found = QStandardPaths::findExecutable(QStringLiteral("tar"));
    if (!found.isEmpty()) {
        return found;
    }
    return QStringLiteral("C:/Windows/System32/tar.exe");
}

bool runTar(const QStringList& args, QByteArray* output, QString* error) {
    QProcess process;
    process.setProgram(tarPath());
    process.setArguments(args);
    process.start();
    if (!process.waitForStarted(5000)) {
        *error = QStringLiteral("系统自带的 tar 启动失败。");
        return false;
    }
    if (!process.waitForFinished(180000)) {
        process.kill();
        process.waitForFinished(2000);
        *error = QStringLiteral("打包超时，文件可能太大。");
        return false;
    }
    const QByteArray standardOut = process.readAllStandardOutput();
    const QByteArray standardError = process.readAllStandardError();
    if (output != nullptr) {
        *output = standardOut + standardError;
    }
    if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0) {
        QString detail = QString::fromLocal8Bit(standardError).trimmed();
        if (detail.isEmpty()) {
            detail = QStringLiteral("这个文件不是有效的压缩包。");
        }
        *error = QStringLiteral("tar 处理失败：%1").arg(detail);
        return false;
    }
    return true;
}

bool copyFile(const QString& from, const QString& to, QString* error) {
    if (!QFileInfo::exists(from)) {
        return true;
    }
    QDir().mkpath(QFileInfo(to).absolutePath());
    QFile::remove(to);
    if (!QFile::copy(from, to)) {
        *error = QStringLiteral("复制失败：%1").arg(QDir::toNativeSeparators(from));
        return false;
    }
    return true;
}

bool copyTree(const QString& from, const QString& to, QString* error) {
    if (!QFileInfo(from).isDir()) {
        return true;
    }
    QDirIterator it(from, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString source = it.next();
        const QString relative = QDir(from).relativeFilePath(source);
        if (!copyFile(source, QDir(to).filePath(relative), error)) {
            return false;
        }
    }
    return true;
}

QString configIn(const QString& root) {
    return QDir(root).filePath(QStringLiteral("config/配置.json"));
}

bool readConfigObject(const QString& path, QString* error) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        *error = QStringLiteral("备份里没有配置文件。");
        return false;
    }
    QJsonParseError parseError{};
    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll(), &parseError);
    if (parseError.error != QJsonParseError::NoError || !doc.isObject()) {
        *error = QStringLiteral("备份里的配置文件读不出来。");
        return false;
    }
    return true;
}

} // namespace

QString defaultFileName() {
    return QStringLiteral("NaiwaWorkbench-backup-%1.zip")
        .arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss")));
}

Result exportData(const QString& zipPath, bool includeClipboard) {
    Result result;
    result.path = zipPath;
    if (zipPath.trimmed().isEmpty()) {
        result.message = QStringLiteral("没有选保存位置。");
        return result;
    }
    if (!QFileInfo::exists(paths::configFile())) {
        result.message = QStringLiteral("配置文件还没生成，先改一项设置再备份。");
        return result;
    }

    QTemporaryDir staging;
    if (!staging.isValid()) {
        result.message = QStringLiteral("临时目录建不出来。");
        return result;
    }
    QString error;
    if (!copyFile(paths::configFile(), configIn(staging.path()), &error)) {
        result.message = error;
        return result;
    }
    if (includeClipboard) {
        const QString db = QDir(paths::clipboardDir()).filePath(QStringLiteral("剪贴板.db"));
        const QString stageClip = QDir(staging.path()).filePath(QStringLiteral("clipboard"));
        if (!copyFile(db, QDir(stageClip).filePath(QStringLiteral("剪贴板.db")), &error)
            || !copyFile(db + QStringLiteral("-wal"), QDir(stageClip).filePath(QStringLiteral("剪贴板.db-wal")), &error)
            || !copyFile(db + QStringLiteral("-shm"), QDir(stageClip).filePath(QStringLiteral("剪贴板.db-shm")), &error)
            || !copyTree(QDir(paths::clipboardDir()).filePath(QStringLiteral("images")),
                         QDir(stageClip).filePath(QStringLiteral("images")), &error)) {
            result.message = error;
            return result;
        }
    }

    QDir().mkpath(QFileInfo(zipPath).absolutePath());
    QFile::remove(zipPath);
    if (!runTar({QStringLiteral("-a"), QStringLiteral("-c"), QStringLiteral("-f"), zipPath,
                 QStringLiteral("-C"), staging.path(), QStringLiteral(".")}, nullptr, &error)) {
        result.message = error;
        return result;
    }
    const qint64 bytes = QFileInfo(zipPath).size();
    if (bytes <= 0) {
        result.message = QStringLiteral("备份文件是空的，换一个目录再试。");
        return result;
    }
    result.ok = true;
    result.message = includeClipboard ? QStringLiteral("配置和剪贴板历史都备份好了。")
                                      : QStringLiteral("配置备份好了。");
    logger::info(QStringLiteral("backup"), QStringLiteral("备份完成：%1（%2 字节）")
                     .arg(QDir::toNativeSeparators(zipPath)).arg(bytes));
    return result;
}

bool validate(const QString& zipPath, QString* error) {
    QByteArray list;
    if (!runTar({QStringLiteral("-t"), QStringLiteral("-f"), zipPath}, &list, error)) {
        return false;
    }
    bool hasConfig = false;
    for (const QByteArray& line : list.split('\n')) {
        const QString utf8Entry = QString::fromUtf8(line).trimmed();
        const QString localEntry = QString::fromLocal8Bit(line).trimmed();
        if (utf8Entry.endsWith(QStringLiteral("config/配置.json"))
            || localEntry.endsWith(QStringLiteral("config/配置.json"))) {
            hasConfig = true;
            break;
        }
    }
    if (!hasConfig) {
        *error = QStringLiteral("这个压缩包里没有奶娃工作台的配置，不能当备份恢复。");
        return false;
    }
    QTemporaryDir temp;
    if (!temp.isValid()) {
        *error = QStringLiteral("临时目录建不出来。");
        return false;
    }
    if (!runTar({QStringLiteral("-x"), QStringLiteral("-f"), zipPath, QStringLiteral("-C"), temp.path()}, nullptr, error)) {
        return false;
    }
    return readConfigObject(configIn(temp.path()), error);
}

Result restoreData(const QString& zipPath) {
    Result result;
    result.path = zipPath;
    QString error;
    if (!validate(zipPath, &error)) {
        result.message = error;
        return result;
    }

    QTemporaryDir staging;
    if (!staging.isValid()) {
        result.message = QStringLiteral("临时目录建不出来。");
        return result;
    }
    if (!runTar({QStringLiteral("-x"), QStringLiteral("-f"), zipPath, QStringLiteral("-C"), staging.path()}, nullptr, &error)) {
        result.message = error;
        return result;
    }
    const QString incomingConfig = configIn(staging.path());
    if (!readConfigObject(incomingConfig, &error)) {
        result.message = error;
        return result;
    }

    const QString stamp = QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss"));
    const QString currentConfig = paths::configFile();
    const QString bakConfig = currentConfig + QStringLiteral(".bak-") + stamp;
    if (QFileInfo::exists(currentConfig) && !QFile::copy(currentConfig, bakConfig)) {
        result.message = QStringLiteral("先备份当前配置时失败了，没有动原文件。");
        return result;
    }

    const QString incomingDb = QDir(staging.path()).filePath(QStringLiteral("clipboard/剪贴板.db"));
    const QString currentDb = QDir(paths::clipboardDir()).filePath(QStringLiteral("剪贴板.db"));
    if (QFileInfo::exists(incomingDb)) {
        QDir().mkpath(paths::clipboardDir());
        const QString fresh = currentDb + QStringLiteral(".new");
        QFile::remove(fresh);
        if (!QFile::copy(incomingDb, fresh)) {
            result.message = QStringLiteral("剪贴板库复制失败，配置也没动。");
            return result;
        }
        const QString old = currentDb + QStringLiteral(".old-") + stamp;
        QFile::remove(old);
        if (QFileInfo::exists(currentDb) && !QFile::rename(currentDb, old)) {
            QFile::remove(fresh);
            result.message = QStringLiteral("剪贴板库正被占用，先关掉工作台再恢复。");
            return result;
        }
        if (!QFile::rename(fresh, currentDb)) {
            if (QFileInfo::exists(old)) {
                QFile::rename(old, currentDb);
            }
            result.message = QStringLiteral("剪贴板库替换失败，原库还在。");
            return result;
        }
        QFile::remove(currentDb + QStringLiteral("-wal"));
        QFile::remove(currentDb + QStringLiteral("-shm"));
        QFile::remove(old);
        copyTree(QDir(staging.path()).filePath(QStringLiteral("clipboard/images")),
                 QDir(paths::clipboardDir()).filePath(QStringLiteral("images")), &error);
    }

    const QString freshConfig = currentConfig + QStringLiteral(".new");
    QFile::remove(freshConfig);
    if (!QFile::copy(incomingConfig, freshConfig)) {
        result.message = QStringLiteral("配置复制失败，原配置还在。");
        return result;
    }
    QFile::remove(currentConfig);
    if (!QFile::rename(freshConfig, currentConfig)) {
        QFile::copy(bakConfig, currentConfig);
        result.message = QStringLiteral("配置替换失败，已经还原原配置。");
        return result;
    }

    result.ok = true;
    result.message = QStringLiteral("恢复完成，重启工作台后生效。原配置留在 %1。")
                         .arg(QFileInfo(bakConfig).fileName());
    logger::info(QStringLiteral("backup"), QStringLiteral("恢复完成：%1").arg(QDir::toNativeSeparators(zipPath)));
    return result;
}

} // namespace backup
