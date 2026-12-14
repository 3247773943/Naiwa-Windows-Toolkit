#include "services/convert/image_engine.h"

#include "services/convert/output_naming.h"

#include <QColor>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QImageReader>
#include <QImageWriter>
#include <QPainter>
#include <QBuffer>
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


QByteArray encodeImage(const QImage& image, const QString& format, int quality, QString* error) {
    QByteArray bytes;
    QBuffer buffer(&bytes);
    if (!buffer.open(QIODevice::WriteOnly)) {
        if (error) *error = QStringLiteral("图片编码器没有启动起来。");
        return {};
    }
    QImageWriter writer(&buffer, format.toLatin1());
    if (format == QStringLiteral("jpeg") || format == QStringLiteral("webp")) {
        writer.setQuality(qBound(1, quality, 100));
    } else if (format == QStringLiteral("png")) {
        writer.setCompression(qBound(0, 9 - quality / 12, 9));
    }
    if (!writer.write(image)) {
        if (error) *error = writer.errorString();
        return {};
    }
    buffer.close();
    return bytes;
}

QByteArray fitImageToTarget(QImage image, const QString& format, int startQuality, qint64 targetBytes,
                            int maxDimension, QString* note, QString* error) {
    auto encodeAt = [&](int quality) {
        return encodeImage(image, format, quality, error);
    };
    int quality = qBound(30, startQuality, 95);
    QByteArray best = encodeAt(quality);
    int bestQuality = quality;
    if (best.isEmpty()) return {};
    if (best.size() <= targetBytes) return best;

    // 先二分质量。目标是把质量压到刚好不超过目标，同时尽量保住清晰度。
    int low = 30;
    int high = 95;
    best.clear();
    for (int i = 0; i < 8 && low <= high; ++i) {
        const int mid = (low + high) / 2;
        const QByteArray candidate = encodeAt(mid);
        if (candidate.isEmpty()) return {};
        if (candidate.size() <= targetBytes) {
            best = candidate;
            bestQuality = mid;
            low = mid + 1;
        } else {
            high = mid - 1;
        }
    }
    if (best.isEmpty()) {
        bestQuality = 30;
        best = encodeAt(bestQuality);
        if (best.isEmpty()) return {};
    }

    // 质量已经到 30 还超标，再按 0.85 缩边，最多三轮。不会超过用户设的最长边。
    for (int round = 0; round < 3 && best.size() > targetBytes; ++round) {
        const int current = qMax(image.width(), image.height());
        int next = qMax(64, qRound(current * 0.85));
        if (maxDimension > 0) next = qMin(next, maxDimension);
        if (next >= current) break;
        image = image.scaled(next, next, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        bestQuality = 30;
        best = encodeAt(30);
        if (best.isEmpty()) return {};
        int l = 30;
        int h = 95;
        for (int i = 0; i < 8 && l <= h; ++i) {
            const int mid = (l + h) / 2;
            const QByteArray candidate = encodeAt(mid);
            if (candidate.isEmpty()) return {};
            if (candidate.size() <= targetBytes) {
                best = candidate;
                bestQuality = mid;
                l = mid + 1;
            } else {
                h = mid - 1;
            }
        }
    }
    if (note != nullptr) {
        if (best.size() > targetBytes) {
            *note = QStringLiteral("已压到最小，仍比目标大 %1 KB")
                        .arg((best.size() - targetBytes + 1023) / 1024);
        } else {
            *note = QStringLiteral("目标 %1 KB，实际 %2 KB（质量 %3）")
                        .arg(targetBytes / 1024)
                        .arg((best.size() + 1023) / 1024)
                        .arg(bestQuality);
        }
    }
    return best;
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
    const QString writerFormat = formatForWriter(target);
    const bool lossy = target == QStringLiteral("jpg") || target == QStringLiteral("jpeg") ||
                       target == QStringLiteral("webp");
    QString note;
    if (job.options.targetBytes > 0 && lossy) {
        QString encodeError;
        const QByteArray bytes = fitImageToTarget(image, writerFormat, job.options.quality,
                                                  job.options.targetBytes, job.options.maxDimension,
                                                  &note, &encodeError);
        if (bytes.isEmpty()) {
            return failure(QStringLiteral("engine_failed"),
                           encodeError.isEmpty() ? QStringLiteral("压不到目标大小。") : encodeError);
        }
        QFile file(tempPath);
        if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size()) {
            QFile::remove(tempPath);
            return failure(QStringLiteral("output_denied"), QStringLiteral("写不进输出目录，可能没有权限或磁盘已满。"));
        }
        file.close();
    } else {
        QString writerError;
        {
            // QImageWriter 在文件名构造时会一直持有文件句柄，必须在这里结束生命周期，
            // 否则后面 rename 会被 Windows 当成文件仍被占用。
            QImageWriter writer(tempPath);
            writer.setFormat(writerFormat.toLatin1());
            if (lossy) {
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
    result.note = note;
    return result;
}

} // namespace convert
