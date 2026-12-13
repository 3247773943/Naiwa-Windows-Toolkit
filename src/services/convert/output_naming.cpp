#include "services/convert/output_naming.h"

#include "services/convert/format_registry.h"

#include <QDir>
#include <QFileInfo>
#include <QUuid>

namespace convert {

QString OutputNaming::targetExtension(const QString& targetFormat) {
    return FormatRegistry::extensionForTarget(targetFormat);
}

QString OutputNaming::uniquePath(const QString& path) {
    if (!QFileInfo::exists(path)) return path;
    const QFileInfo info(path);
    const QString dir = info.absolutePath();
    QString base = info.completeBaseName();
    const QString ext = info.suffix();
    for (int index = 1; index < 10000; ++index) {
        const QString candidate = QDir(dir).filePath(
            QStringLiteral("%1 (%2)%3").arg(base, QString::number(index),
                                            ext.isEmpty() ? QString() : QStringLiteral(".") + ext));
        if (!QFileInfo::exists(candidate)) return candidate;
    }
    return path;
}

QString OutputNaming::outputPath(const QString& inputPath, const QString& targetFormat,
                                 const QString& outputDir) {
    const QFileInfo input(inputPath);
    QString dir = outputDir.trimmed();
    if (dir.isEmpty()) dir = input.absolutePath();
    QString base = input.completeBaseName();
    if (base.isEmpty()) base = QStringLiteral("转换结果");
    // Windows 长路径很麻烦，名字过长时保留前 80 个字符。
    if (base.size() > 80) base = base.left(80);
    const QString ext = targetExtension(targetFormat);
    QString candidate = QDir(dir).filePath(base + QLatin1Char('.') + ext);
    if (candidate.compare(input.absoluteFilePath(), Qt::CaseInsensitive) == 0 ||
        QFileInfo::exists(candidate)) {
        candidate = uniquePath(candidate);
    }
    return candidate;
}

QString OutputNaming::temporaryPath(const QString& finalPath) {
    const QFileInfo info(finalPath);
    QString base = info.completeBaseName().left(50);
    if (base.isEmpty()) base = QStringLiteral("convert");
    const QString token = QUuid::createUuid().toString(QUuid::WithoutBraces);
    return QDir(info.absolutePath()).filePath(
        QStringLiteral(".%1.naiwa-%2.tmp").arg(base, token));
}

} // namespace convert
