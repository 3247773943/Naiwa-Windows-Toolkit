#include "services/convert/pdf_engine.h"

#include "services/convert/format_registry.h"
#include "services/convert/office_engine.h"
#include "services/convert/output_naming.h"
#include "services/convert/pdf_render.h"
#include "services/convert/plugin_manager.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QImageReader>
#include <QPageSize>
#include <QPainter>
#include <QPdfWriter>
#include <QProcess>
#include <QTemporaryDir>
#include <QTextDocument>
#include <QTextStream>

#include <algorithm>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

namespace convert {
namespace {

ConversionResult failure(const QString& code, const QString& message) {
    ConversionResult result;
    result.errorCode = code;
    result.errorMessage = message;
    return result;
}

bool runQpdf(const QStringList& arguments, QString* error) {
    const QString qpdf = PluginManager::qpdfPath();
    if (qpdf.isEmpty()) {
        if (error) *error = QStringLiteral("还没有 qpdf 插件。");
        return false;
    }
    QProcess process;
#ifdef Q_OS_WIN
    process.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments* args) {
        args->flags |= CREATE_NO_WINDOW;
    });
#endif
    process.setProgram(qpdf);
    process.setArguments(arguments);
    process.setProcessChannelMode(QProcess::MergedChannels);
    process.start();
    if (!process.waitForStarted(5000)) {
        if (error) *error = QStringLiteral("qpdf 启动失败。");
        return false;
    }
    if (!process.waitForFinished(10 * 60 * 1000)) {
        process.kill();
        process.waitForFinished(2000);
        if (error) *error = QStringLiteral("qpdf 处理超时。");
        return false;
    }
    const QString detail = QString::fromLocal8Bit(process.readAll()).trimmed();
    // qpdf 对可恢复问题返回 3，只要产物在就当成功。
    if (process.exitCode() != 0 && process.exitCode() != 3) {
        if (error) *error = detail.isEmpty() ? QStringLiteral("qpdf 处理失败（退出码 %1）。").arg(process.exitCode())
                                             : QStringLiteral("qpdf 处理失败：%1").arg(detail.left(600));
        return false;
    }
    return true;
}

void imagePageSize(const QImage& image, int imageDpi, QSizeF* size) {
    const double dpi = qBound(24, imageDpi, 1200);
    const double widthPt = qBound(1.0, image.width() * 72.0 / dpi, 14400.0);
    const double heightPt = qBound(1.0, image.height() * 72.0 / dpi, 14400.0);
    if (size) *size = QSizeF(widthPt, heightPt);
}

ConversionResult writeImagesPdf(const QStringList& images, const QString& outputPath, int imageDpi = 96) {
    if (images.isEmpty()) return failure(QStringLiteral("no_input"), QStringLiteral("没有选中图片。"));
    const QFileInfo outputInfo(outputPath);
    if (!QDir().mkpath(outputInfo.absolutePath())) {
        return failure(QStringLiteral("output_denied"),
                       QStringLiteral("无法创建输出文件夹：%1").arg(outputInfo.absolutePath()));
    }
    QFile::remove(outputPath);

    QPdfWriter writer(outputPath);
    writer.setResolution(96);
    writer.setCreator(QStringLiteral("奶娃工作台"));
    writer.setTitle(outputInfo.completeBaseName());

    QPainter painter;
    bool started = false;
    for (int index = 0; index < images.size(); ++index) {
        QImageReader reader(images.at(index));
        reader.setAutoTransform(true);
        QImage image = reader.read();
        if (image.isNull()) {
            if (started) painter.end();
            QFile::remove(outputPath);
            return failure(QStringLiteral("input_unreadable"),
                           QStringLiteral("读不出这张图片：%1").arg(QFileInfo(images.at(index)).fileName()));
        }
        image = image.convertToFormat(QImage::Format_RGB32);
        QSizeF pagePoints;
        imagePageSize(image, imageDpi, &pagePoints);
        const QPageSize pageSize(pagePoints, QPageSize::Point, QString(), QPageSize::ExactMatch);
        if (index == 0) {
            writer.setPageSize(pageSize);
            if (!painter.begin(&writer)) {
                QFile::remove(outputPath);
                return failure(QStringLiteral("engine_failed"), QStringLiteral("PDF 写入器没有启动起来。"));
            }
            started = true;
        } else {
            writer.setPageSize(pageSize);
            writer.newPage();
        }
        const QRect pageRect(0, 0, writer.width(), writer.height());
        painter.fillRect(pageRect, Qt::white);
        painter.drawImage(pageRect, image);
    }
    if (started) painter.end();
    if (!QFileInfo(outputPath).isFile() || QFileInfo(outputPath).size() == 0) {
        return failure(QStringLiteral("engine_failed"), QStringLiteral("PDF 没有生成出来。"));
    }
    ConversionResult result;
    result.ok = true;
    result.outputPath = outputPath;
    result.outputBytes = QFileInfo(outputPath).size();
    return result;
}

QString readTextFile(const QString& path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return QString();
    QByteArray bytes = file.readAll();
    if (bytes.startsWith(QByteArray::fromHex("EFBBBF"))) bytes.remove(0, 3);
    QString text = QString::fromUtf8(bytes);
    if (text.contains(QChar::ReplacementCharacter)) text = QString::fromLocal8Bit(bytes);
    return text;
}

} // namespace

bool PdfEngine::available() {
    return true;
}

bool PdfEngine::qpdfAvailable() {
    return PluginManager::qpdfAvailable();
}

ConversionResult PdfEngine::imagesToPdf(const ConversionJob& job) {
    if (job.inputPaths.isEmpty()) return failure(QStringLiteral("no_input"), QStringLiteral("没有选中图片。"));
    QString outputPath = job.outputPath.trimmed();
    if (outputPath.isEmpty()) {
        QString root = job.options.outputDir.trimmed();
        if (root.isEmpty()) root = QFileInfo(job.inputPaths.first()).absolutePath();
        outputPath = QDir(root).filePath(QStringLiteral("合并图片.pdf"));
    }
    outputPath = OutputNaming::uniquePath(outputPath);
    return writeImagesPdf(job.inputPaths, outputPath);
}

ConversionResult PdfEngine::textToPdf(const QString& inputPath, const QString& outputPdf) {
    if (!QFileInfo(inputPath).isFile()) return failure(QStringLiteral("input_missing"), QStringLiteral("找不到这个文本文件。"));
    const QString text = readTextFile(inputPath);
    if (text.isEmpty()) return failure(QStringLiteral("input_empty"), QStringLiteral("这个文本文件是空的。"));
    const QFileInfo outputInfo(outputPdf);
    if (!QDir().mkpath(outputInfo.absolutePath())) {
        return failure(QStringLiteral("output_denied"), QStringLiteral("无法创建输出文件夹。"));
    }
    QFile::remove(outputPdf);

    QPdfWriter writer(outputPdf);
    writer.setPageSize(QPageSize(QPageSize::A4));
    writer.setResolution(150);
    writer.setCreator(QStringLiteral("奶娃工作台"));
    writer.setTitle(QFileInfo(inputPath).completeBaseName());

    QTextDocument document;
    QFont font(QStringLiteral("Microsoft YaHei"));
    font.setPointSize(11);
    document.setDefaultFont(font);
    document.setDocumentMargin(0);
    const QString suffix = QFileInfo(inputPath).suffix().toLower();
    if (suffix == QStringLiteral("md") || suffix == QStringLiteral("markdown")) {
        document.setMarkdown(text);
    } else {
        document.setPlainText(text);
    }
    const int margin = 90;
    const QSizeF pageSize(qMax(100, writer.width() - margin * 2), qMax(100, writer.height() - margin * 2));
    document.setPageSize(pageSize);
    const int pages = qMax(1, document.pageCount());

    QPainter painter;
    if (!painter.begin(&writer)) return failure(QStringLiteral("engine_failed"), QStringLiteral("PDF 写入器没有启动起来。"));
    painter.setRenderHint(QPainter::TextAntialiasing, true);
    for (int page = 0; page < pages; ++page) {
        if (page > 0) writer.newPage();
        painter.save();
        painter.setClipRect(QRectF(margin, margin, pageSize.width(), pageSize.height()));
        painter.translate(margin, margin - page * pageSize.height());
        document.drawContents(&painter, QRectF(0, page * pageSize.height(), pageSize.width(), pageSize.height()));
        painter.restore();
    }
    painter.end();
    if (!QFileInfo(outputPdf).isFile() || QFileInfo(outputPdf).size() == 0) {
        return failure(QStringLiteral("engine_failed"), QStringLiteral("PDF 没有生成出来。"));
    }
    ConversionResult result;
    result.ok = true;
    result.outputPath = outputPdf;
    result.outputBytes = QFileInfo(outputPdf).size();
    return result;
}

ConversionResult PdfEngine::mergePdfs(const QStringList& pdfPaths, const QString& outputPdf) {
    if (pdfPaths.isEmpty()) return failure(QStringLiteral("no_input"), QStringLiteral("没有可合并的 PDF。"));
    if (pdfPaths.size() == 1) {
        QFile::remove(outputPdf);
        if (!QDir().mkpath(QFileInfo(outputPdf).absolutePath())) {
            return failure(QStringLiteral("output_denied"), QStringLiteral("无法创建输出文件夹。"));
        }
        if (!QFile::copy(pdfPaths.first(), outputPdf)) {
            return failure(QStringLiteral("output_denied"), QStringLiteral("PDF 复制不到目标位置。"));
        }
        ConversionResult result;
        result.ok = true;
        result.outputPath = outputPdf;
        result.outputBytes = QFileInfo(outputPdf).size();
        return result;
    }
    if (!qpdfAvailable()) {
        // 没有 qpdf 也不能让“图片 + PDF 合成一个 PDF”直接失败：把每页按 150dpi 画成图片再拼。
        // 代价是文字不能选中；装了 qpdf 就会走上面的无损合并。
        if (!PdfRender::available()) {
            return failure(QStringLiteral("plugin_missing:qpdf"),
                           QStringLiteral("合并 PDF 需要 qpdf 插件；这台电脑也不能用系统 PDF 渲染，去插件中心装一下 qpdf。"));
        }
        QTemporaryDir raster;
        if (!raster.isValid()) return failure(QStringLiteral("output_denied"), QStringLiteral("临时目录建不了。"));
        QStringList pageImages;
        for (int index = 0; index < pdfPaths.size(); ++index) {
            const QString pageDir = QDir(raster.path()).filePath(QStringLiteral("pdf-%1").arg(index));
            QStringList pages;
            QString renderError;
            if (!PdfRender::renderPages(pdfPaths.at(index), pageDir, QStringLiteral("png"), 150, 2000, &pages, &renderError)) {
                return failure(QStringLiteral("pdf_render_failed"), renderError);
            }
            pageImages.append(pages);
        }
        return writeImagesPdf(pageImages, outputPdf, 150);
    }
    if (!QDir().mkpath(QFileInfo(outputPdf).absolutePath())) {
        return failure(QStringLiteral("output_denied"), QStringLiteral("无法创建输出文件夹。"));
    }
    QFile::remove(outputPdf);
    QStringList arguments = {QStringLiteral("--empty"), QStringLiteral("--pages")};
    arguments.append(pdfPaths);
    arguments << QStringLiteral("--") << outputPdf;
    QString error;
    if (!runQpdf(arguments, &error)) {
        QFile::remove(outputPdf);
        return failure(QStringLiteral("pdf_merge_failed"), error);
    }
    if (!QFileInfo(outputPdf).isFile() || QFileInfo(outputPdf).size() == 0) {
        return failure(QStringLiteral("pdf_merge_failed"), QStringLiteral("qpdf 没有生成合并后的 PDF。"));
    }
    ConversionResult result;
    result.ok = true;
    result.outputPath = outputPdf;
    result.outputBytes = QFileInfo(outputPdf).size();
    return result;
}

ConversionResult PdfEngine::mergeToPdf(const ConversionJob& job) {
    QStringList sources = job.inputPaths;
    if (sources.isEmpty() && !job.inputPath.isEmpty()) sources << job.inputPath;
    if (sources.isEmpty()) return failure(QStringLiteral("no_input"), QStringLiteral("没有选中文件。"));

    QString outputPath = job.outputPath.trimmed();
    if (outputPath.isEmpty()) {
        QString root = job.options.outputDir.trimmed();
        if (root.isEmpty()) root = QFileInfo(sources.first()).absolutePath();
        outputPath = QDir(root).filePath(QStringLiteral("合并.pdf"));
    }
    outputPath = OutputNaming::uniquePath(outputPath);
    QDir().mkpath(QFileInfo(outputPath).absolutePath());

    bool allImages = true;
    for (const QString& path : sources) {
        if (FormatRegistry::detectCategory(path) != Category::Image) {
            allImages = false;
            break;
        }
    }
    if (allImages) return writeImagesPdf(sources, outputPath);

    QTemporaryDir temp;
    if (!temp.isValid()) return failure(QStringLiteral("output_denied"), QStringLiteral("临时目录建不了。"));
    QStringList parts;
    int index = 0;
    for (const QString& path : sources) {
        const Category category = FormatRegistry::detectCategory(path);
        if (category == Category::Image) {
            const QString part = QDir(temp.path()).filePath(QStringLiteral("image-%1.pdf").arg(index++));
            ConversionResult one = writeImagesPdf({path}, part);
            if (!one.ok) return one;
            parts << part;
        } else if (category == Category::Pdf) {
            parts << path;
        } else if (category == Category::Document) {
            const QString part = QDir(temp.path()).filePath(QStringLiteral("doc-%1.pdf").arg(index++));
            ConversionResult one = OfficeEngine::toPdf(path, part);
            if (!one.ok) return one;
            parts << part;
        } else {
            return failure(QStringLiteral("unsupported"),
                           QStringLiteral("%1 不能放进 PDF，先把它移出队列。").arg(QFileInfo(path).fileName()));
        }
    }
    if (parts.isEmpty()) return failure(QStringLiteral("no_input"), QStringLiteral("没有能放进 PDF 的文件。"));
    if (parts.size() == 1) {
        QFile::remove(outputPath);
        if (!QFile::copy(parts.first(), outputPath)) {
            return failure(QStringLiteral("output_denied"), QStringLiteral("PDF 复制不到目标位置。"));
        }
        ConversionResult result;
        result.ok = true;
        result.outputPath = outputPath;
        result.outputBytes = QFileInfo(outputPath).size();
        return result;
    }
    return mergePdfs(parts, outputPath);
}


bool PdfEngine::parsePageRanges(const QString& text, int pageCount, QVector<int>* pages,
                                QString* error, QString* warning) {
    if (pages == nullptr) return false;
    pages->clear();
    if (error) error->clear();
    if (warning) warning->clear();
    if (pageCount <= 0) {
        if (error) *error = QStringLiteral("先确认这个 PDF 有多少页。");
        return false;
    }

    QString cleaned = text;
    cleaned.replace(QChar(0xFF0C), QLatin1Char(',')); // 全角逗号
    cleaned.replace(QChar(0x3001), QLatin1Char(',')); // 顿号也当成逗号
    cleaned = cleaned.simplified();
    cleaned.remove(QLatin1Char(' '));
    if (cleaned.isEmpty()) {
        pages->reserve(pageCount);
        for (int page = 1; page <= pageCount; ++page) pages->append(page);
        return true;
    }

    const QStringList parts = cleaned.split(QLatin1Char(','), Qt::SkipEmptyParts);
    if (parts.isEmpty()) {
        if (error) *error = QStringLiteral("页码范围里只能写数字、逗号和短横线，比如 1-3,5。");
        return false;
    }

    QVector<int> collected;
    bool reversed = false;
    for (const QString& part : parts) {
        if (part.isEmpty()) continue;
        if (part.contains(QLatin1Char('-'))) {
            const QStringList bounds = part.split(QLatin1Char('-'));
            if (bounds.size() != 2 || bounds.first().isEmpty() || bounds.last().isEmpty()) {
                if (error) *error = QStringLiteral("页码范围里只能写数字、逗号和短横线，比如 1-3,5。");
                return false;
            }
            bool firstOk = false;
            bool lastOk = false;
            int first = bounds.first().toInt(&firstOk);
            int last = bounds.last().toInt(&lastOk);
            if (!firstOk || !lastOk || first < 1 || last < 1) {
                if (error) *error = QStringLiteral("页码要从 1 开始。");
                return false;
            }
            if (first > last) {
                std::swap(first, last);
                reversed = true;
            }
            if (last > pageCount) {
                if (error) *error = QStringLiteral("这个 PDF 只有 %1 页。").arg(pageCount);
                return false;
            }
            for (int page = first; page <= last; ++page) collected.append(page);
        } else {
            bool ok = false;
            const int page = part.toInt(&ok);
            if (!ok) {
                if (error) *error = QStringLiteral("页码范围里只能写数字、逗号和短横线，比如 1-3,5。");
                return false;
            }
            if (page < 1) {
                if (error) *error = QStringLiteral("页码要从 1 开始。");
                return false;
            }
            if (page > pageCount) {
                if (error) *error = QStringLiteral("这个 PDF 只有 %1 页。").arg(pageCount);
                return false;
            }
            collected.append(page);
        }
    }
    if (collected.isEmpty()) {
        if (error) *error = QStringLiteral("没有选中任何页。");
        return false;
    }
    std::sort(collected.begin(), collected.end());
    collected.erase(std::unique(collected.begin(), collected.end()), collected.end());
    *pages = collected;
    if (warning && reversed) *warning = QStringLiteral("区间写反了，已经按从小到大处理。");
    return true;
}

ConversionResult PdfEngine::splitPdf(const ConversionJob& job, const QVector<int>& pages, bool oneFile) {
    const QFileInfo input(job.inputPath);
    if (!input.isFile()) return failure(QStringLiteral("input_missing"), QStringLiteral("找不到这个 PDF。"));
    if (pages.isEmpty()) return failure(QStringLiteral("no_pages"), QStringLiteral("没有选中要拆的页。"));
    QString countError;
    const int pageCount = PdfRender::pageCount(job.inputPath, &countError);
    if (pageCount <= 0) {
        return failure(QStringLiteral("pdf_unreadable"),
                       countError.isEmpty() ? QStringLiteral("这个 PDF 读不出页数，可能损坏了。") : countError);
    }
    for (int page : pages) {
        if (page < 1 || page > pageCount) {
            return failure(QStringLiteral("page_out_of_range"), QStringLiteral("这个 PDF 只有 %1 页。").arg(pageCount));
        }
    }
    if (!qpdfAvailable()) {
        return failure(QStringLiteral("plugin_missing:qpdf"),
                       QStringLiteral("拆分 PDF 需要 qpdf，去插件中心装一下。"));
    }

    auto friendly = [](QString message) {
        const QString lower = message.toLower();
        if (lower.contains(QStringLiteral("password")) || lower.contains(QStringLiteral("encrypted"))
            || lower.contains(QStringLiteral("invalid password"))) {
            return QStringLiteral("这个 PDF 有密码，暂不支持。");
        }
        if (lower.contains(QStringLiteral("not a pdf")) || lower.contains(QStringLiteral("damaged"))) {
            return QStringLiteral("这个 PDF 读不出来，可能已经损坏。");
        }
        return message;
    };
    auto runPages = [&](const QString& output, const QVector<int>& selected) -> QString {
        QStringList numbers;
        for (int page : selected) numbers << QString::number(page);
        QStringList arguments = {QStringLiteral("--empty"), QStringLiteral("--pages"), job.inputPath,
                                 numbers.join(QLatin1Char(',')), QStringLiteral("--"), output};
        QString error;
        if (!runQpdf(arguments, &error)) return friendly(error);
        if (!QFileInfo::exists(output) || QFileInfo(output).size() == 0) {
            QFile::remove(output);
            return QStringLiteral("qpdf 没有生成拆分后的 PDF。");
        }
        if (PdfRender::available()) {
            QString verifyError;
            const int resultPages = PdfRender::pageCount(output, &verifyError);
            if (resultPages != selected.size()) {
                QFile::remove(output);
                return QStringLiteral("拆分后的页数对不上，已经删掉这个文件。");
            }
        }
        return QString();
    };

    QString root = job.options.outputDir.trimmed();
    if (root.isEmpty()) root = input.absolutePath();
    if (!QDir().mkpath(root)) {
        return failure(QStringLiteral("output_denied"), QStringLiteral("无法创建输出文件夹。"));
    }
    const QString base = input.completeBaseName().isEmpty() ? QStringLiteral("PDF") : input.completeBaseName();

    if (oneFile) {
        QString output = job.outputPath.trimmed();
        if (output.isEmpty()) {
            output = OutputNaming::outputPathForBase(base, QStringLiteral("pdf"), root, job.options.nameTemplate, 1, 1);
        }
        if (!QDir().mkpath(QFileInfo(output).absolutePath())) {
            return failure(QStringLiteral("output_denied"), QStringLiteral("无法创建输出文件夹。"));
        }
        QFile::remove(output);
        const QString error = runPages(output, pages);
        if (!error.isEmpty()) return failure(QStringLiteral("pdf_split_failed"), error);
        ConversionResult result;
        result.ok = true;
        result.outputPath = output;
        result.outputBytes = QFileInfo(output).size();
        result.note = QStringLiteral("抽出 %1 页").arg(pages.size());
        return result;
    }

    qint64 totalBytes = 0;
    QStringList made;
    for (int i = 0; i < pages.size(); ++i) {
        const QString name = OutputNaming::outputName(job.options.nameTemplate, base, QStringLiteral("pdf"),
                                                      i + 1, pages.size());
        const QString output = OutputNaming::uniquePath(QDir(root).filePath(name + QStringLiteral(".pdf")));
        const QString error = runPages(output, QVector<int>{pages.at(i)});
        if (!error.isEmpty()) {
            for (const QString& path : made) QFile::remove(path);
            return failure(QStringLiteral("pdf_split_failed"), error);
        }
        made << output;
        totalBytes += QFileInfo(output).size();
    }
    ConversionResult result;
    result.ok = true;
    result.outputPath = root;
    result.outputBytes = totalBytes;
    result.note = QStringLiteral("拆成 %1 个单页 PDF").arg(made.size());
    return result;
}

} // namespace convert
