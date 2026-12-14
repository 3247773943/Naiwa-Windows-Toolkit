#include "services/convert/format_registry.h"

#include <QFile>
#include <QFileInfo>
#include <QImageReader>
#include <QSet>

namespace convert {
namespace {

bool inList(const QString& value, const QStringList& list) {
    return list.contains(value, Qt::CaseInsensitive);
}

} // namespace

Category FormatRegistry::categoryForPath(const QString& path) {
    const QString ext = QFileInfo(path).suffix().toLower();
    static const QStringList images = {QStringLiteral("jpg"), QStringLiteral("jpeg"), QStringLiteral("png"),
                                       QStringLiteral("webp"), QStringLiteral("bmp"), QStringLiteral("tif"),
                                       QStringLiteral("tiff"), QStringLiteral("gif"), QStringLiteral("heic"),
                                       QStringLiteral("heif"), QStringLiteral("avif")};
    static const QStringList videos = {QStringLiteral("mp4"), QStringLiteral("m4v"), QStringLiteral("mov"),
                                       QStringLiteral("mkv"), QStringLiteral("avi"), QStringLiteral("webm"),
                                       QStringLiteral("flv"), QStringLiteral("wmv"), QStringLiteral("ts")};
    static const QStringList audios = {QStringLiteral("mp3"), QStringLiteral("wav"), QStringLiteral("flac"),
                                       QStringLiteral("aac"), QStringLiteral("m4a"), QStringLiteral("ogg"),
                                       QStringLiteral("wma"), QStringLiteral("opus")};
    static const QStringList documents = {QStringLiteral("doc"), QStringLiteral("docx"), QStringLiteral("xls"),
                                          QStringLiteral("xlsx"), QStringLiteral("ppt"), QStringLiteral("pptx"),
                                          QStringLiteral("odt"), QStringLiteral("ods"), QStringLiteral("odp"),
                                          QStringLiteral("rtf"), QStringLiteral("txt"), QStringLiteral("md"), QStringLiteral("markdown")};
    static const QStringList archives = {QStringLiteral("zip"), QStringLiteral("7z"), QStringLiteral("tar"),
                                         QStringLiteral("gz"), QStringLiteral("tgz"), QStringLiteral("bz2"),
                                         QStringLiteral("xz"), QStringLiteral("rar"), QStringLiteral("cab")};

    if (inList(ext, images)) return Category::Image;
    if (inList(ext, videos)) return Category::Video;
    if (inList(ext, audios)) return Category::Audio;
    if (ext == QStringLiteral("pdf")) return Category::Pdf;
    if (inList(ext, documents)) return Category::Document;
    if (inList(ext, archives)) return Category::Archive;
    return Category::Unsupported;
}

Category FormatRegistry::detectCategory(const QString& path) {
    const QFileInfo info(path);
    const QString ext = info.suffix().toLower();
    static const QStringList imageExts = {QStringLiteral("jpg"), QStringLiteral("jpeg"), QStringLiteral("png"),
                                           QStringLiteral("webp"), QStringLiteral("bmp"), QStringLiteral("tif"),
                                           QStringLiteral("tiff"), QStringLiteral("gif"), QStringLiteral("heic"),
                                           QStringLiteral("heif"), QStringLiteral("avif")};
    static const QStringList videoExts = {QStringLiteral("mp4"), QStringLiteral("m4v"), QStringLiteral("mov"),
                                           QStringLiteral("mkv"), QStringLiteral("avi"), QStringLiteral("webm"),
                                           QStringLiteral("flv"), QStringLiteral("wmv"), QStringLiteral("ts")};
    static const QStringList audioExts = {QStringLiteral("mp3"), QStringLiteral("wav"), QStringLiteral("flac"),
                                           QStringLiteral("aac"), QStringLiteral("m4a"), QStringLiteral("ogg"),
                                           QStringLiteral("wma"), QStringLiteral("opus")};
    static const QStringList docExts = {QStringLiteral("doc"), QStringLiteral("docx"), QStringLiteral("xls"),
                                         QStringLiteral("xlsx"), QStringLiteral("ppt"), QStringLiteral("pptx"),
                                         QStringLiteral("odt"), QStringLiteral("ods"), QStringLiteral("odp"),
                                         QStringLiteral("rtf"), QStringLiteral("txt"), QStringLiteral("md"), QStringLiteral("markdown")};
    static const QStringList archiveExts = {QStringLiteral("zip"), QStringLiteral("7z"), QStringLiteral("tar"),
                                             QStringLiteral("gz"), QStringLiteral("tgz"), QStringLiteral("bz2"),
                                             QStringLiteral("xz"), QStringLiteral("rar"), QStringLiteral("cab")};

    if (!info.exists() || !info.isFile()) return Category::Unsupported;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return Category::Unsupported;
    const QByteArray head = file.read(512);
    file.close();

    const bool zipMagic = head.startsWith("PK\x03\x04") || head.startsWith("PK\x05\x06");
    if (head.startsWith("%PDF-")) return Category::Pdf;
    if (zipMagic && inList(ext, docExts)) return Category::Document;
    if (head.startsWith("7z\xBC\xAF\x27\x1C") || head.startsWith("Rar!") ||
        head.startsWith("\x1F\x8B") || head.startsWith("BZh") ||
        head.startsWith("\xFD" "7zXZ\x00") || (head.size() > 262 && head.mid(257, 5) == "ustar") ||
        (zipMagic && inList(ext, archiveExts))) {
        return Category::Archive;
    }
    if (inList(ext, imageExts)) {
        QImageReader reader(path);
        reader.setDecideFormatFromContent(true);
        return reader.canRead() ? Category::Image : Category::Unsupported;
    }
    if (inList(ext, videoExts)) return Category::Video;
    if (inList(ext, audioExts)) return Category::Audio;
    if (inList(ext, docExts)) return Category::Document;
    if (inList(ext, archiveExts)) return Category::Archive;
    return Category::Unsupported;
}

QStringList FormatRegistry::targetsForPath(const QString& path) {
    switch (detectCategory(path)) {
    case Category::Image:
        return {QStringLiteral("jpg"), QStringLiteral("png"), QStringLiteral("webp"),
                QStringLiteral("bmp"), QStringLiteral("tiff"), QStringLiteral("pdf")};
    case Category::Video:
        return {QStringLiteral("frames-jpg"), QStringLiteral("frames-png"), QStringLiteral("frames-zip"),
                QStringLiteral("frames-7z"), QStringLiteral("gif"), QStringLiteral("audio-mp3"),
                QStringLiteral("mp4"), QStringLiteral("webm"), QStringLiteral("mkv")};
    case Category::Audio:
        return {QStringLiteral("mp3"), QStringLiteral("wav"), QStringLiteral("m4a"), QStringLiteral("flac")};
    case Category::Pdf:
        return {QStringLiteral("pdf-split"), QStringLiteral("png"), QStringLiteral("jpg")};
    case Category::Document: {
        const QString ext = QFileInfo(path).suffix().toLower();
        if (ext == QStringLiteral("ppt") || ext == QStringLiteral("pptx") || ext == QStringLiteral("odp")) {
            return {QStringLiteral("pdf"), QStringLiteral("png"), QStringLiteral("jpg")};
        }
        return {QStringLiteral("pdf")};
    }
    case Category::Archive:
        return {};
    default:
        return {};
    }
}

QString FormatRegistry::defaultTargetForPath(const QString& path) {
    switch (detectCategory(path)) {
    case Category::Image: return QStringLiteral("jpg");
    case Category::Video: return QStringLiteral("frames-jpg");
    case Category::Audio: return QStringLiteral("mp3");
    case Category::Pdf: return QStringLiteral("pdf-split");
    case Category::Document: return QStringLiteral("pdf");
    default: return QString();
    }
}

Operation FormatRegistry::operationForTarget(Category category, const QString& target) {
    if (target == QStringLiteral("pdf-split")) return Operation::SplitPdf;
    if (target.startsWith(QStringLiteral("frames-"))) return Operation::ExtractFrames;
    if (target == QStringLiteral("audio-mp3")) return Operation::ExtractAudio;
    if (target == QStringLiteral("gif")) return Operation::ToGif;
    if (category == Category::Pdf) return Operation::ExportImages;
    if (category == Category::Document) {
        if (target == QStringLiteral("png") || target == QStringLiteral("jpg")) return Operation::DocumentToImages;
        return Operation::ToPdf;
    }
    return Operation::Convert;
}

QStringList FormatRegistry::supportedTargets(Category category) {
    switch (category) {
    case Category::Image:
        return {QStringLiteral("jpg"), QStringLiteral("png"), QStringLiteral("webp"),
                QStringLiteral("bmp"), QStringLiteral("tiff")};
    case Category::Video:
        return {QStringLiteral("mp4"), QStringLiteral("webm"), QStringLiteral("mkv"), QStringLiteral("gif")};
    case Category::Audio:
        return {QStringLiteral("mp3"), QStringLiteral("wav"), QStringLiteral("m4a"), QStringLiteral("flac")};
    case Category::Document:
        return {QStringLiteral("pdf")};
    case Category::Pdf:
        return {QStringLiteral("pdf-split"), QStringLiteral("png"), QStringLiteral("jpg")};
    case Category::Archive:
        return {QStringLiteral("zip"), QStringLiteral("7z"), QStringLiteral("tar")};
    default:
        return {};
    }
}

QString FormatRegistry::defaultTarget(Category category) {
    switch (category) {
    case Category::Image: return QStringLiteral("jpg");
    case Category::Video: return QStringLiteral("mp4");
    case Category::Audio: return QStringLiteral("mp3");
    case Category::Document: return QStringLiteral("pdf");
    case Category::Pdf: return QStringLiteral("pdf-split");
    case Category::Archive: return QStringLiteral("zip");
    default: return QString();
    }
}

QString FormatRegistry::targetLabel(const QString& target) {
    const QString key = target.toLower();
    if (key == QStringLiteral("jpg") || key == QStringLiteral("jpeg")) return QStringLiteral("JPG（照片）");
    if (key == QStringLiteral("png")) return QStringLiteral("PNG（无损/透明）");
    if (key == QStringLiteral("webp")) return QStringLiteral("WEBP（体积小）");
    if (key == QStringLiteral("bmp")) return QStringLiteral("BMP（无压缩）");
    if (key == QStringLiteral("tiff") || key == QStringLiteral("tif")) return QStringLiteral("TIFF（印刷）");
    if (key == QStringLiteral("mp4")) return QStringLiteral("MP4（H.264）");
    if (key == QStringLiteral("webm")) return QStringLiteral("WEBM（VP9）");
    if (key == QStringLiteral("mkv")) return QStringLiteral("MKV");
    if (key == QStringLiteral("gif")) return QStringLiteral("GIF（动图）");
    if (key == QStringLiteral("mp3")) return QStringLiteral("MP3");
    if (key == QStringLiteral("wav")) return QStringLiteral("WAV");
    if (key == QStringLiteral("m4a")) return QStringLiteral("M4A");
    if (key == QStringLiteral("flac")) return QStringLiteral("FLAC");
    if (key == QStringLiteral("pdf")) return QStringLiteral("PDF");
    if (key == QStringLiteral("pdf-split")) return QStringLiteral("PDF 按页拆分 / 抽页");
    if (key == QStringLiteral("zip")) return QStringLiteral("ZIP");
    if (key == QStringLiteral("7z")) return QStringLiteral("7Z");
    if (key == QStringLiteral("tar")) return QStringLiteral("TAR");
    if (key == QStringLiteral("frames-jpg")) return QStringLiteral("逐帧 JPG 图片");
    if (key == QStringLiteral("frames-png")) return QStringLiteral("逐帧 PNG 图片");
    if (key == QStringLiteral("frames-zip")) return QStringLiteral("逐帧并打包 ZIP");
    if (key == QStringLiteral("frames-7z")) return QStringLiteral("逐帧并打包 7Z");
    if (key == QStringLiteral("audio-mp3")) return QStringLiteral("只提取声音 MP3");
    return target.toUpper();
}

QString FormatRegistry::extensionForTarget(const QString& target) {
    const QString key = target.toLower();
    if (key == QStringLiteral("jpeg")) return QStringLiteral("jpg");
    if (key == QStringLiteral("tif")) return QStringLiteral("tiff");
    return key;
}

QString FormatRegistry::openFilter() {
    return QStringLiteral("所有支持的文件 (*.jpg *.jpeg *.png *.webp *.bmp *.tif *.tiff *.gif *.heic *.heif *.avif "
                          "*.mp4 *.mov *.mkv *.avi *.webm *.mp3 *.wav *.flac *.aac *.m4a *.ogg "
                          "*.pdf *.doc *.docx *.xls *.xlsx *.ppt *.pptx *.odt *.ods *.odp "
                          "*.zip *.7z *.tar *.gz *.tgz *.bz2 *.xz);;"
                          "图片 (*.jpg *.jpeg *.png *.webp *.bmp *.tif *.tiff *.gif *.heic *.heif *.avif);;"
                          "音视频 (*.mp4 *.mov *.mkv *.avi *.webm *.mp3 *.wav *.flac *.aac *.m4a);;"
                          "文档与 PDF (*.pdf *.doc *.docx *.xls *.xlsx *.ppt *.pptx);;"
                          "压缩包 (*.zip *.7z *.tar *.gz *.tgz);;所有文件 (*.*)");
}

bool FormatRegistry::isFrameTarget(const QString& target) {
    return target.startsWith(QStringLiteral("frames-"));
}

bool FormatRegistry::isArchiveTarget(const QString& target) {
    const QString key = target.toLower();
    return key == QStringLiteral("zip") || key == QStringLiteral("7z") || key == QStringLiteral("tar");
}

QString FormatRegistry::outputExtension(const QString& target) {
    const QString key = target.toLower();
    if (key == QStringLiteral("frames-jpg") || key == QStringLiteral("frames-png")) return QString();
    if (key == QStringLiteral("frames-zip")) return QStringLiteral("zip");
    if (key == QStringLiteral("frames-7z")) return QStringLiteral("7z");
    if (key == QStringLiteral("audio-mp3")) return QStringLiteral("mp3");
    return extensionForTarget(key);
}

bool FormatRegistry::isImageTarget(const QString& target) {
    const QString key = target.toLower();
    return key == QStringLiteral("jpg") || key == QStringLiteral("jpeg") || key == QStringLiteral("png") ||
           key == QStringLiteral("webp") || key == QStringLiteral("bmp") || key == QStringLiteral("tiff") ||
           key == QStringLiteral("tif");
}

Operation FormatRegistry::defaultOperation(Category category) {
    switch (category) {
    case Category::Archive: return Operation::CreateArchive;
    case Category::Pdf: return Operation::ExportImages;
    case Category::Document: return Operation::ToPdf;
    default: return Operation::Convert;
    }
}

} // namespace convert
