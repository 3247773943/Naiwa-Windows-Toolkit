#include "services/convert/image_engine.h"

#include "services/convert/output_naming.h"

#include <QColor>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QImageReader>
#include <QImageWriter>
#include <QPainter>
#include <QStringList>

namespace convert {
namespace {

ConversionResult failure(const QString& code, const QString& message) {
    ConversionResult result;
    result.errorCode = code;
    result.errorMessage = message;
    return result;
}

QString formatForWriter(const QString& target) {
    if (target == QStringLiteral("jpg") || target == QStringLiteral("jpeg")) return QStringLiteral("jpeg");
    if (target == QStringLiteral("tif")) return QStringLiteral("tiff");
    return target;
}

QString readableError(const QImageReader& reader) {
    const QString text = reader.errorString().trimmed();
    if (text.isEmpty()) return QStringLiteral("读不了这张图片，文件可能损坏或格式不支持。");
    return QStringLiteral("读不了这张图片：%1").arg(text);
}

} // namespace

bool ImageEngine::supports(const QString& targetFormat) {
    const QString key = targetFormat.toLower();
    return key == QStringLiteral("jpg") || key == QStringLiteral("jpeg") ||
           key == QStringLiteral("png") || key == QStringLiteral("webp") ||
           key == QStringLiteral("bmp") || key == QStringLiteral("tiff") ||
           key == QStringLiteral("tif");
}

ConversionResult ImageEngine::convert(const ConversionJob& job) {
    const QFileInfo input(job.inputPath);
    if (!input.exists() || !input.isFile()) {
        return failure(QStringLiteral("input_unreadable"), QStringLiteral("找不到这个文件，或它不是一个普通文件。"));
    }
    if (input.size() > 4LL * 1024 * 1024 * 1024) {
        return failure(QStringLiteral("input_unreadable"), QStringLiteral("这个文件超过 4 GB，先不要放进队列。"));
    }
    const QString target = job.options.targetFormat.toLower();
    if (!supports(target)) {
        return failure(QStringLiteral("unsupported"), QStringLiteral("这个目标格式暂时不支持。"));
    }

    QImageReader reader(job.inputPath);
    reader.setAutoTransform(true);
    const QImage source = reader.read();
    if (source.isNull()) {
        return failure(QStringLiteral("input_unreadable"), readableError(reader));
    }
    if (static_cast<qint64>(source.width()) * source.height() > 150000000LL) {
        return failure(QStringLiteral("unsupported"), QStringLiteral("这张图太大了（超过 1.5 亿像素），暂时不处理。"));
    }

    QImage image = source;
    if (job.options.maxDimension > 0 &&
        (image.width() > job.options.maxDimension || image.height() > job.options.maxDimension)) {
        image = image.scaled(job.options.maxDimension, job.options.maxDimension,
                             Qt::KeepAspectRatio, Qt::SmoothTransformation);
    }

    const bool needsOpaque = target == QStringLiteral("jpg") || target == QStringLiteral("jpeg") ||
                             target == QStringLiteral("bmp");
    if (needsOpaque && image.hasAlphaChannel()) {
        QImage opaque(image.size(), QImage::Format_RGB32);
        QColor background(job.options.backgroundColor);
        if (!background.isValid()) background = Qt::white;
        opaque.fill(background);
        QPainter painter(&opaque);
        painter.drawImage(0, 0, image);
        painter.end();
        image = opaque;
    }

    const QString finalPath = job.outputPath.isEmpty()
        ? OutputNaming::outputPath(job.inputPath, target, job.options.outputDir)
        : job.outputPath;
    const QString tempPath = OutputNaming::temporaryPath(finalPath);
    QString writerError;
    {
        // QImageWriter 在文件名构造时会一直持有文件句柄，必须在这里结束生命周期，
        // 否则后面 rename 会被 Windows 当成文件仍被占用。
        QImageWriter writer(tempPath);
        writer.setFormat(formatForWriter(target).toLatin1());
        if (target == QStringLiteral("jpg") || target == QStringLiteral("jpeg") ||
            target == QStringLiteral("webp")) {
            writer.setQuality(qBound(1, job.options.quality, 100));
        } else if (target == QStringLiteral("png")) {
            writer.setCompression(qBound(0, 9 - job.options.quality / 12, 9));
        }
        if (!writer.write(image)) {
            writerError = writer.errorString();
        }
    }
    if (!writerError.isEmpty()) {
        QFile::remove(tempPath);
        return failure(QStringLiteral("engine_failed"),
                       QStringLiteral("写图片失败：%1").arg(writerError));
    }
    if (!QFileInfo::exists(tempPath)) {
        return failure(QStringLiteral("engine_failed"), QStringLiteral("图片引擎没有生成输出文件。"));
    }

    QString targetPath = finalPath;
    if (QFileInfo::exists(targetPath)) targetPath = OutputNaming::uniquePath(targetPath);
    if (!QFile::rename(tempPath, targetPath)) {
        QFile::remove(tempPath);
        return failure(QStringLiteral("output_denied"),
                       QStringLiteral("写不进输出目录，可能没有权限或磁盘已满。"));
    }

    ConversionResult result;
    result.ok = true;
    result.outputPath = targetPath;
    result.outputBytes = QFileInfo(targetPath).size();
    return result;
}

} // namespace convert
