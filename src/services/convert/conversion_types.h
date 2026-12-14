#pragma once

#include <QString>
#include <QStringList>
#include <QVector>

namespace convert {

enum class Category {
    Image,
    Video,
    Audio,
    Document,
    Pdf,
    Archive,
    Unsupported,
};

enum class Operation {
    Convert,
    Compress,
    ExtractAudio,
    ToGif,
    ToPdf,
    DocumentToImages,
    MergePdf,
    SplitPdf,
    RotatePdf,
    CompressPdf,
    ExportImages,
    ExtractArchive,
    CreateArchive,
    ExtractFrames,
    ImagesToPdf,
};

enum class JobStatus {
    Pending,
    Running,
    Done,
    Failed,
    Cancelled,
    MissingEngine,
    Skipped,
};

struct ConversionOptions {
    QString targetFormat;
    QString preset = QStringLiteral("balanced");
    int quality = 85;
    int maxDimension = 0;
    bool stripMetadata = true;
    QString backgroundColor = QStringLiteral("#FFFFFF");
    QString outputDir;
    double frameInterval = 1.0;
    int frameLimit = 30;
    int gifFps = 10;
    int dpi = 150;
    qint64 targetBytes = 0;
    QString nameTemplate;
    QVector<int> pdfPages;
    bool pdfSplitOneFile = true;
    int videoMaxHeight = 0;
    int videoCrf = 0;
    qint64 videoTargetBytes = 0;
};

struct ConversionJob {
    QString id;
    QString inputPath;
    QStringList inputPaths;
    QString displayName;
    QString outputPath;
    QString category;
    Category categoryType = Category::Unsupported;
    Operation operation = Operation::Convert;
    ConversionOptions options;
    JobStatus status = JobStatus::Pending;
    int progress = 0;
    qint64 inputBytes = 0;
    qint64 outputBytes = 0;
    QString errorCode;
    QString errorMessage;
    QString note;
    QString engineId;
};

struct ConversionResult {
    bool ok = false;
    QString outputPath;
    qint64 outputBytes = 0;
    QString errorCode;
    QString errorMessage;
    QString note;
};

inline QString categoryKey(Category category) {
    switch (category) {
    case Category::Image: return QStringLiteral("image");
    case Category::Video: return QStringLiteral("video");
    case Category::Audio: return QStringLiteral("audio");
    case Category::Document: return QStringLiteral("document");
    case Category::Pdf: return QStringLiteral("pdf");
    case Category::Archive: return QStringLiteral("archive");
    default: return QStringLiteral("unsupported");
    }
}

inline QString categoryLabel(Category category) {
    switch (category) {
    case Category::Image: return QStringLiteral("图片");
    case Category::Video: return QStringLiteral("视频");
    case Category::Audio: return QStringLiteral("音频");
    case Category::Document: return QStringLiteral("文档");
    case Category::Pdf: return QStringLiteral("PDF");
    case Category::Archive: return QStringLiteral("压缩包");
    default: return QStringLiteral("不支持");
    }
}

inline QString statusLabel(JobStatus status) {
    switch (status) {
    case JobStatus::Pending: return QStringLiteral("等待");
    case JobStatus::Running: return QStringLiteral("转换中");
    case JobStatus::Done: return QStringLiteral("完成");
    case JobStatus::Failed: return QStringLiteral("失败");
    case JobStatus::Cancelled: return QStringLiteral("已取消");
    case JobStatus::MissingEngine: return QStringLiteral("缺少引擎");
    case JobStatus::Skipped: return QStringLiteral("已跳过");
    }
    return QString();
}

} // namespace convert
