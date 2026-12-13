#include "services/convert/archive_engine.h"

#include "services/convert/output_naming.h"

#include <QDir>
#include <QFileInfo>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QStringList>
#include <QTemporaryDir>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

namespace convert {
namespace {

QString decode(const QByteArray& bytes) {
    const QString utf8 = QString::fromUtf8(bytes);
    if (!utf8.contains(QChar::ReplacementCharacter)) return utf8;
    return QString::fromLocal8Bit(bytes);
}

QString tarExecutable() {
    const QString systemTar = QStringLiteral("C:/Windows/System32/tar.exe");
    if (QFileInfo::exists(systemTar)) return systemTar;
    return QStandardPaths::findExecutable(QStringLiteral("tar"));
}

struct RunResult {
    bool started = false;
    bool finished = false;
    int exitCode = -1;
    QString output;
    QString error;
};

RunResult runTar(const QStringList& arguments, int timeoutMs) {
    RunResult result;
    const QString program = tarExecutable();
    if (program.isEmpty()) {
        result.error = QStringLiteral("系统里找不到 tar.exe，压缩包功能不可用。");
        return result;
    }
    QProcess process;
#ifdef Q_OS_WIN
    process.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments* args) {
        args->flags |= CREATE_NO_WINDOW;
    });
#endif
    process.setProgram(program);
    process.setArguments(arguments);
    process.setProcessChannelMode(QProcess::MergedChannels);
    process.start();
    result.started = process.waitForStarted(5000);
    if (!result.started) {
        result.error = QStringLiteral("无法启动压缩包引擎：%1").arg(process.errorString());
        return result;
    }
    result.finished = process.waitForFinished(timeoutMs);
    if (!result.finished) {
        process.kill();
        process.waitForFinished(2000);
        result.error = QStringLiteral("压缩包处理超时。");
        return result;
    }
    result.output = decode(process.readAll());
    result.exitCode = process.exitCode();
    return result;
}

QString archiveBaseName(const QFileInfo& info) {
    QString base = info.completeBaseName();
    if (base.endsWith(QStringLiteral(".tar"), Qt::CaseInsensitive)) {
        base.chop(4);
    }
    return base;
}

bool unsafeEntry(const QString& raw) {
    QString entry = raw.trimmed();
    if (entry.isEmpty()) return true;
    entry.replace(QLatin1Char('\\'), QLatin1Char('/'));
    if (entry.startsWith(QLatin1Char('/'))) return true;
    if (QRegularExpression(QStringLiteral("^[A-Za-z]:")).match(entry).hasMatch()) return true;
    const QStringList parts = entry.split(QLatin1Char('/'), Qt::SkipEmptyParts);
    for (const QString& part : parts) {
        if (part == QStringLiteral("..")) return true;
    }
    return false;
}

bool removeTree(const QString& path) {
    QDir dir(path);
    return !dir.exists() || dir.removeRecursively();
}

} // namespace

bool ArchiveEngine::available() {
    return !tarExecutable().isEmpty();
}

QString ArchiveEngine::engineName() {
    const QString path = tarExecutable();
    return path.isEmpty() ? QString() : QStringLiteral("Windows tar");
}

bool ArchiveEngine::supportsInput(const QString& path) {
    const QString suffix = QFileInfo(path).suffix().toLower();
    static const QStringList supported = {QStringLiteral("zip"), QStringLiteral("7z"), QStringLiteral("tar"),
                                          QStringLiteral("gz"), QStringLiteral("tgz"), QStringLiteral("bz2"),
                                          QStringLiteral("xz")};
    return supported.contains(suffix);
}

bool ArchiveEngine::listEntries(const QString& archivePath, QStringList* entries, QString* error) {
    if (!available()) {
        if (error) *error = QStringLiteral("系统里找不到 tar.exe，暂时不能查看压缩包。");
        return false;
    }
    if (!supportsInput(archivePath)) {
        if (error) *error = QStringLiteral("这个压缩格式暂时不支持，RAR/加密/分卷包请先用原工具解开。");
        return false;
    }
    const QFileInfo info(archivePath);
    if (!info.exists() || !info.isFile()) {
        if (error) *error = QStringLiteral("找不到这个压缩包。");
        return false;
    }
    const RunResult listing = runTar({QStringLiteral("-tf"), info.absoluteFilePath()}, 30000);
    if (!listing.started || !listing.finished || listing.exitCode != 0) {
        if (error) {
            *error = listing.error.isEmpty()
                ? QStringLiteral("读不出这个压缩包，可能已损坏或用了不支持的加密。")
                : listing.error;
        }
        return false;
    }
    QStringList raw;
    for (const QString& line : listing.output.split(QLatin1Char('\n'), Qt::SkipEmptyParts)) {
        QString entry = line.trimmed();
        // tar 自己打包时会带 ./ 前缀，显示和拼路径前都去掉。
        while (entry.startsWith(QStringLiteral("./"))) entry.remove(0, 2);
        if (!entry.isEmpty() && entry != QStringLiteral(".")) raw << entry;
    }
    if (raw.isEmpty()) {
        if (error) *error = QStringLiteral("这个压缩包是空的。");
        return false;
    }
    if (raw.size() > 10000) {
        if (error) *error = QStringLiteral("压缩包里的文件超过 10000 个，先解压一部分再试。");
        return false;
    }
    for (const QString& entry : raw) {
        if (unsafeEntry(entry)) {
            if (error) *error = QStringLiteral("压缩包里有不安全的路径，已拒绝读取。");
            return false;
        }
    }
    const RunResult verbose = runTar({QStringLiteral("-tvf"), info.absoluteFilePath()}, 30000);
    if (verbose.started && verbose.finished && verbose.exitCode == 0) {
        const QStringList lines = verbose.output.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
        for (const QString& line : lines) {
            if (line.startsWith(QLatin1Char('l')) || line.startsWith(QLatin1Char('h'))) {
                if (error) *error = QStringLiteral("压缩包里有符号链接，已拒绝读取。");
                return false;
            }
        }
    }
    if (entries) *entries = raw;
    return true;
}

bool ArchiveEngine::extractTo(const QString& archivePath, const QString& targetDir, QString* error) {
    QStringList ignored;
    if (!listEntries(archivePath, &ignored, error)) return false;
    if (targetDir.trimmed().isEmpty()) {
        if (error) *error = QStringLiteral("没有解压目标文件夹。");
        return false;
    }
    const bool existed = QFileInfo(targetDir).isDir();
    QDir target(targetDir);
    if (!QDir().mkpath(targetDir)) {
        if (error) *error = QStringLiteral("无法创建解压文件夹：%1").arg(targetDir);
        return false;
    }
    const RunResult extraction = runTar({QStringLiteral("-xf"), QFileInfo(archivePath).absoluteFilePath(),
                                         QStringLiteral("-C"), target.absolutePath()}, 300000);
    if (!extraction.started || !extraction.finished || extraction.exitCode != 0) {
        if (!existed) target.removeRecursively();
        if (error) {
            *error = extraction.error.isEmpty()
                ? QStringLiteral("解压失败：%1").arg(extraction.output.trimmed().left(300))
                : extraction.error;
        }
        return false;
    }
    return true;
}

ConversionResult ArchiveEngine::createFromDirectory(const QString& directory, const QString& target,
                                                   const QString& outputPath) {
    ConversionResult result;
    if (!available()) {
        result.errorCode = QStringLiteral("engine_missing");
        result.errorMessage = QStringLiteral("系统里找不到 tar.exe，暂时不能打包。");
        return result;
    }
    const QString format = target.trimmed().toLower();
    if (format != QStringLiteral("zip") && format != QStringLiteral("7z")) {
        result.errorCode = QStringLiteral("unsupported");
        result.errorMessage = QStringLiteral("暂时只能打成 ZIP 或 7Z。");
        return result;
    }
    QDir source(directory);
    if (!source.exists()) {
        result.errorCode = QStringLiteral("input_missing");
        result.errorMessage = QStringLiteral("找不到要打包的文件夹。");
        return result;
    }
    QString targetPath = outputPath.trimmed();
    if (targetPath.isEmpty()) {
        targetPath = source.filePath(QStringLiteral("打包.") + format);
    }
    targetPath = OutputNaming::uniquePath(targetPath);
    const QFileInfo targetInfo(targetPath);
    if (!QDir().mkpath(targetInfo.absolutePath())) {
        result.errorCode = QStringLiteral("output_denied");
        result.errorMessage = QStringLiteral("无法创建输出文件夹：%1").arg(targetInfo.absolutePath());
        return result;
    }
    const RunResult packing = runTar({QStringLiteral("-a"), QStringLiteral("-cf"), targetPath,
                                      QStringLiteral("-C"), source.absolutePath(), QStringLiteral(".")}, 300000);
    if (!packing.started || !packing.finished || packing.exitCode != 0) {
        QFile::remove(targetPath);
        result.errorCode = QStringLiteral("archive_create_failed");
        result.errorMessage = packing.error.isEmpty()
            ? QStringLiteral("打包失败：%1").arg(packing.output.trimmed().left(300))
            : packing.error;
        return result;
    }
    result.ok = true;
    result.outputPath = targetPath;
    result.outputBytes = QFileInfo(targetPath).size();
    return result;
}

ConversionResult ArchiveEngine::createFromFiles(const QStringList& files, const QString& target,
                                                const QString& outputPath) {
    ConversionResult result;
    if (files.isEmpty()) {
        result.errorCode = QStringLiteral("no_input");
        result.errorMessage = QStringLiteral("没有选中文件。");
        return result;
    }
    QTemporaryDir staging;
    if (!staging.isValid()) {
        result.errorCode = QStringLiteral("output_denied");
        result.errorMessage = QStringLiteral("无法创建临时打包目录。");
        return result;
    }
    QDir stage(staging.path());
    for (const QString& path : files) {
        const QFileInfo info(path);
        if (!info.exists() || !info.isFile()) {
            result.errorCode = QStringLiteral("input_missing");
            result.errorMessage = QStringLiteral("找不到文件：%1").arg(info.fileName());
            return result;
        }
        QString destination = stage.filePath(info.fileName());
        destination = OutputNaming::uniquePath(destination);
        if (!QFile::copy(info.absoluteFilePath(), destination)) {
            result.errorCode = QStringLiteral("archive_create_failed");
            result.errorMessage = QStringLiteral("复制文件到临时目录失败：%1").arg(info.fileName());
            return result;
        }
    }
    return createFromDirectory(staging.path(), target, outputPath);
}

ConversionResult ArchiveEngine::extract(const ConversionJob& job) {
    ConversionResult result;
    if (!available()) {
        result.errorCode = QStringLiteral("engine_missing");
        result.errorMessage = QStringLiteral("系统里找不到 tar.exe，暂时不能解压。");
        return result;
    }
    if (!supportsInput(job.inputPath)) {
        result.errorCode = QStringLiteral("unsupported");
        result.errorMessage = QStringLiteral("这个压缩格式暂时不支持，RAR/加密/分卷包请先用原工具解开。");
        return result;
    }
    const QFileInfo info(job.inputPath);
    if (!info.exists() || !info.isFile()) {
        result.errorCode = QStringLiteral("input_missing");
        result.errorMessage = QStringLiteral("找不到这个压缩包。");
        return result;
    }

    const RunResult listing = runTar({QStringLiteral("-tf"), info.absoluteFilePath()}, 30000);
    if (!listing.started || !listing.finished || listing.exitCode != 0) {
        result.errorCode = QStringLiteral("archive_unreadable");
        result.errorMessage = listing.error.isEmpty()
            ? QStringLiteral("读不出这个压缩包，可能已损坏或用了不支持的加密。")
            : listing.error;
        return result;
    }
    const QStringList entries = listing.output.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    if (entries.isEmpty()) {
        result.errorCode = QStringLiteral("archive_empty");
        result.errorMessage = QStringLiteral("这个压缩包是空的。");
        return result;
    }
    if (entries.size() > 10000) {
        result.errorCode = QStringLiteral("archive_too_many");
        result.errorMessage = QStringLiteral("压缩包里的文件超过 10000 个，先解压一部分再试。");
        return result;
    }
    for (const QString& entry : entries) {
        if (unsafeEntry(entry)) {
            result.errorCode = QStringLiteral("archive_unsafe");
            result.errorMessage = QStringLiteral("压缩包里有不安全的路径，已拒绝解压。");
            return result;
        }
    }

    const RunResult verbose = runTar({QStringLiteral("-tvf"), info.absoluteFilePath()}, 30000);
    if (verbose.started && verbose.finished && verbose.exitCode == 0) {
        const QStringList lines = verbose.output.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
        for (const QString& line : lines) {
            if (line.startsWith(QLatin1Char('l')) || line.startsWith(QLatin1Char('h'))) {
                result.errorCode = QStringLiteral("archive_unsafe");
                result.errorMessage = QStringLiteral("压缩包里有符号链接，已拒绝解压。");
                return result;
            }
        }
    }

    QString targetRoot = job.options.outputDir.trimmed();
    if (targetRoot.isEmpty()) targetRoot = info.absolutePath();
    QDir parent(targetRoot);
    parent.mkpath(QStringLiteral("."));
    QString folder = parent.filePath(archiveBaseName(info));
    folder = OutputNaming::uniquePath(folder);
    if (!parent.mkpath(folder)) {
        result.errorCode = QStringLiteral("output_denied");
        result.errorMessage = QStringLiteral("无法创建解压文件夹：%1").arg(folder);
        return result;
    }

    const RunResult extraction = runTar({QStringLiteral("-xf"), info.absoluteFilePath(),
                                         QStringLiteral("-C"), folder}, 300000);
    if (!extraction.started || !extraction.finished || extraction.exitCode != 0) {
        removeTree(folder);
        result.errorCode = QStringLiteral("archive_extract_failed");
        result.errorMessage = extraction.error.isEmpty()
            ? QStringLiteral("解压失败：%1").arg(extraction.output.trimmed().left(300))
            : extraction.error;
        return result;
    }

    QDir extracted(folder);
    const QFileInfoList children = extracted.entryInfoList(QDir::NoDotAndDotDot | QDir::AllEntries);
    if (children.isEmpty()) {
        removeTree(folder);
        result.errorCode = QStringLiteral("archive_empty");
        result.errorMessage = QStringLiteral("压缩包解开后没有文件。");
        return result;
    }

    result.ok = true;
    result.outputPath = folder;
    result.outputBytes = 0;
    return result;
}

} // namespace convert
