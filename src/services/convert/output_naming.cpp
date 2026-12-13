#include "services/convert/output_naming.h"

#include "services/convert/format_registry.h"

#include <QDate>
#include <QDir>
#include <QFileInfo>
#include <QUuid>

namespace convert {

namespace {

// 备忘：模板里的名字来自用户，Windows 不允许这些字符，统一换成下划线。
QString sanitizeComponent(QString name) {
    const QString illegal = QStringLiteral("\\/:*?\"<>|");
    for (const QChar ch : illegal) name.replace(ch, QLatin1Char('_'));
    for (int i = 0; i < name.size(); ++i) {
        if (name.at(i).unicode() < 0x20) name[i] = QLatin1Char('_');
    }
    name = name.trimmed();
    while (name.endsWith(QLatin1Char('.')) || name.endsWith(QLatin1Char(' '))) name.chop(1);
    return name;
}

QString extensionOf(const QString& targetFormat) {
    QString ext = FormatRegistry::extensionForTarget(targetFormat);
    if (ext.isEmpty()) ext = targetFormat;
    return ext.trimmed();
}

} // namespace

QString OutputNaming::targetExtension(const QString& targetFormat) {
    return extensionOf(targetFormat);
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

QString OutputNaming::outputName(const QString& templateText, const QString& baseName,
                                 const QString& targetFormat, int index, int total) {
    QString pattern = templateText.trimmed();
    if (pattern.isEmpty()) pattern = QStringLiteral("{name}");

    QString base = baseName.trimmed();
    if (base.isEmpty()) base = QStringLiteral("转换结果");
    // Windows 长路径很麻烦，名字过长时保留前 120 个字符。
    if (base.size() > 120) base = base.left(120);

    const QString ext = extensionOf(targetFormat);
    const QString indexText = QString::number(index > 0 ? index : 1).rightJustified(2, QLatin1Char('0'));
    const bool usesIndex = pattern.contains(QStringLiteral("{index}"));

    QString name = pattern;
    name.replace(QStringLiteral("{name}"), base);
    name.replace(QStringLiteral("{target}"), ext);
    name.replace(QStringLiteral("{date}"), QDate::currentDate().toString(QStringLiteral("yyyyMMdd")));
    name.replace(QStringLiteral("{index}"), indexText);

    // 一次转多个文件又不带序号时，自动补 -01/-02，免得同名文件互相挤。
    if (!usesIndex && total > 1) name += QLatin1Char('-') + indexText;

    name = sanitizeComponent(name);
    if (name.isEmpty()) name = QStringLiteral("转换结果");
    if (name.size() > 120) name = name.left(120);
    return name;
}

QString OutputNaming::outputPathForBase(const QString& baseName, const QString& targetFormat,
                                        const QString& outputDir, const QString& templateText,
                                        int index, int total) {
    QString dir = outputDir.trimmed();
    if (dir.isEmpty()) dir = QDir::currentPath();
    const QString ext = extensionOf(targetFormat);
    const QString name = outputName(templateText, baseName, targetFormat, index, total);
    QString candidate = QDir(dir).filePath(name + QLatin1Char('.') + ext);
    if (QFileInfo::exists(candidate)) candidate = uniquePath(candidate);
    return candidate;
}

QString OutputNaming::outputPath(const QString& inputPath, const QString& targetFormat,
                                 const QString& outputDir, const QString& templateText,
                                 int index, int total) {
    const QFileInfo input(inputPath);
    QString dir = outputDir.trimmed();
    if (dir.isEmpty()) dir = input.absolutePath();
    const QString candidate = outputPathForBase(input.completeBaseName(), targetFormat, dir,
                                                templateText, index, total);
    if (candidate.compare(input.absoluteFilePath(), Qt::CaseInsensitive) == 0) {
        return uniquePath(candidate);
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
