#include "ui/converter_page.h"

#include "core/config.h"
#include "core/paths.h"
#include "core/theme.h"
#include "services/convert/archive_engine.h"
#include "services/convert/capability_scanner.h"
#include "services/convert/ffmpeg_engine.h"
#include "services/convert/format_registry.h"
#include "services/convert/image_engine.h"
#include "services/convert/office_engine.h"
#include "services/convert/output_naming.h"
#include "services/convert/pdf_engine.h"
#include "services/convert/pdf_render.h"
#include "services/convert/presets.h"
#include "services/convert/plugin_manager.h"
#include "services/convert/plugin_downloader.h"
#include "services/convert/send_to.h"
#include "ui/page_header.h"
#include "ui/toast.h"

#include <QAbstractAnimation>
#include <QApplication>
#include <QCloseEvent>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QContextMenuEvent>
#include <QCryptographicHash>
#include <QCoreApplication>
#include <QDesktopServices>
#include <QDialog>
#include <QDir>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QDoubleSpinBox>
#include <QDragEnterEvent>
#include <QDragLeaveEvent>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QFile>
#include <QPixmap>
#include <QResizeEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontMetrics>
#include <QFutureWatcher>
#include <QGraphicsOpacityEffect>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QRadioButton>
#include <QPropertyAnimation>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QSlider>
#include <QSpinBox>
#include <QStandardItemModel>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QTextStream>
#include <QTimer>
#include <QUrl>

#include <QUuid>
#include <QVBoxLayout>
#include <QtConcurrent/QtConcurrentRun>

#include <functional>

namespace {

using convert::Category;
using convert::ConversionJob;
using convert::ConversionResult;
using convert::JobStatus;

QString humanBytes(qint64 bytes) {
    if (bytes < 1024) return QStringLiteral("%1 B").arg(bytes);
    if (bytes < 1024 * 1024) return QStringLiteral("%1 KB").arg(bytes / 1024.0, 0, 'f', 1);
    if (bytes < 1024LL * 1024 * 1024) return QStringLiteral("%1 MB").arg(bytes / 1024.0 / 1024.0, 0, 'f', 1);
    return QStringLiteral("%1 GB").arg(bytes / 1024.0 / 1024.0 / 1024.0, 0, 'f', 2);
}

QString shortCategory(Category category) {
    switch (category) {
    case Category::Image: return QStringLiteral("图片");
    case Category::Video: return QStringLiteral("视频");
    case Category::Audio: return QStringLiteral("音频");
    case Category::Document: return QStringLiteral("文档");
    case Category::Pdf: return QStringLiteral("PDF");
    case Category::Archive: return QStringLiteral("压缩包");
    default: return QStringLiteral("其他");
    }
}

QString shortStatus(JobStatus status, int progress) {
    switch (status) {
    case JobStatus::Pending: return QStringLiteral("等待");
    case JobStatus::Running: return QStringLiteral("转换中 %1%").arg(progress);
    case JobStatus::Done: return QStringLiteral("完成");
    case JobStatus::Failed: return QStringLiteral("失败");
    case JobStatus::Cancelled: return QStringLiteral("已取消");
    case JobStatus::MissingEngine: return QStringLiteral("缺少引擎");
    case JobStatus::Skipped: return QStringLiteral("跳过");
    }
    return QString();
}

QString elideMiddle(const QString& text, int pixels, const QFont& font) {
    return QFontMetrics(font).elidedText(text, Qt::ElideMiddle, pixels);
}

bool isTextDocument(const QString& path) {
    const QString suffix = QFileInfo(path).suffix().toLower();
    return suffix == QStringLiteral("txt") || suffix == QStringLiteral("md") || suffix == QStringLiteral("markdown");
}

QString targetDisplayName(const QString& target) {
    if (target == QStringLiteral("pdf")) return QStringLiteral("合并成 PDF");
    if (target == QStringLiteral("pdf-split")) return QStringLiteral("PDF 按页拆分 / 抽页");
    if (target == QStringLiteral("extract")) return QStringLiteral("解压到文件夹");
    return convert::FormatRegistry::targetLabel(target);
}

QStringList localFilesFromMime(const QMimeData* mime) {
    QStringList files;
    if (mime == nullptr || !mime->hasUrls()) return files;
    const QList<QUrl> urls = mime->urls();
    for (const QUrl& url : urls) {
        if (!url.isLocalFile()) continue;
        files << QDir::toNativeSeparators(url.toLocalFile());
    }
    return files;
}

void styleCard(QWidget* card) {
    // 只让卡片本身有边框；QLabel 也是 QFrame 的子类，不加这句会被一起套上圆角边框。
    card->setStyleSheet(theme::cardStyle()
                        + QStringLiteral("QLabel{background:transparent;border:none;border-radius:0;}"));
}

QWidget* labeledRow(const QString& text, QWidget* field, int labelWidth = 84) {
    auto* row = new QWidget;
    auto* layout = new QHBoxLayout(row);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(10);
    auto* label = new QLabel(text);
    label->setFixedWidth(labelWidth);
    label->setStyleSheet(QStringLiteral("color:%1;").arg(theme::palette().muted.name()));
    layout->addWidget(label);
    layout->addWidget(field, 1);
    return row;
}

ConversionResult failureResult(const QString& message) {
    ConversionResult result;
    result.ok = false;
    result.errorCode = QStringLiteral("engine_failed");
    result.errorMessage = message;
    return result;
}

ConversionResult runJob(const ConversionJob& job) {
    using convert::ArchiveEngine;
    using convert::FfmpegEngine;
    using convert::ImageEngine;
    using convert::OfficeEngine;
    using convert::Operation;
    using convert::PdfEngine;
    using convert::PdfRender;

    switch (job.operation) {
    case Operation::ExtractArchive:
        return ArchiveEngine::extract(job);
    case Operation::ExtractFrames:
        return FfmpegEngine::extractFrames(job);
    case Operation::ExtractAudio:
        return FfmpegEngine::extractAudio(job);
    case Operation::ToGif:
        return FfmpegEngine::toGif(job);
    case Operation::ImagesToPdf:
    case Operation::MergePdf:
        return PdfEngine::mergeToPdf(job);
    case Operation::SplitPdf:
        return PdfEngine::splitPdf(job, job.options.pdfPages, job.options.pdfSplitOneFile);
    case Operation::ToPdf: {
        ConversionResult result;
        if (isTextDocument(job.inputPath)) {
            result = PdfEngine::textToPdf(job.inputPath, job.outputPath);
        } else {
            result = OfficeEngine::toPdf(job.inputPath, job.outputPath);
        }
        if (result.ok && result.outputPath.isEmpty()) result.outputPath = job.outputPath;
        return result;
    }
    case Operation::DocumentToImages: {
        QDir().mkpath(job.outputPath);
        QStringList outputs;
        const QString format = job.options.targetFormat.toLower() == QStringLiteral("jpg") ? QStringLiteral("jpg")
                                                                                          : QStringLiteral("png");
        ConversionResult result = OfficeEngine::toImages(job.inputPath, job.outputPath, format,
                                                         job.options.dpi, &outputs);
        if (result.ok) {
            result.outputPath = job.outputPath;
            qint64 total = 0;
            for (const QString& path : outputs) total += QFileInfo(path).size();
            result.outputBytes = total;
        }
        return result;
    }
    case Operation::ExportImages: {
        QDir().mkpath(job.outputPath);
        QStringList outputs;
        QString error;
        const bool ok = PdfRender::renderPages(job.inputPath, job.outputPath, job.options.targetFormat,
                                               job.options.dpi, 2000, &outputs, &error);
        if (!ok) return failureResult(error);
        ConversionResult result;
        result.ok = true;
        result.outputPath = job.outputPath;
        for (const QString& path : outputs) result.outputBytes += QFileInfo(path).size();
        return result;
    }
    case Operation::Convert:
    default:
        break;
    }

    if (job.categoryType == Category::Image) return ImageEngine::convert(job);
    return FfmpegEngine::transcode(job);
}

struct PdfPreviewResult {
    bool ok = false;
    QString error;
    QStringList pages;
};

class PreviewDialog : public QDialog {
public:
    PreviewDialog(QWidget* parent, const QString& path) : QDialog(parent), m_path(path) {
        setWindowTitle(QStringLiteral("查看 - %1").arg(QFileInfo(path).fileName()));
        resize(980, 760);
        auto* layout = new QVBoxLayout(this);
        layout->setContentsMargins(16, 16, 16, 16);
        layout->setSpacing(12);

        auto* head = new QHBoxLayout;
        auto* title = new QLabel(QFileInfo(path).fileName());
        title->setStyleSheet(theme::titleStyle());
        head->addWidget(title);
        head->addStretch();
        auto* openButton = new QPushButton(QStringLiteral("打开位置"));
        connect(openButton, &QPushButton::clicked, this, [path] {
            QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(path).absolutePath()));
        });
        head->addWidget(openButton);
        layout->addLayout(head);

        auto* scroll = new QScrollArea;
        scroll->setWidgetResizable(true);
        scroll->setFrameShape(QFrame::NoFrame);
        m_content = new QWidget;
        m_contentLayout = new QVBoxLayout(m_content);
        m_contentLayout->setContentsMargins(0, 0, 0, 0);
        m_contentLayout->setSpacing(14);
        scroll->setWidget(m_content);
        layout->addWidget(scroll, 1);

        const QString suffix = QFileInfo(path).suffix().toLower();
        if (suffix == QStringLiteral("png") || suffix == QStringLiteral("jpg") || suffix == QStringLiteral("jpeg")
            || suffix == QStringLiteral("webp") || suffix == QStringLiteral("bmp") || suffix == QStringLiteral("gif")
            || suffix == QStringLiteral("tif") || suffix == QStringLiteral("tiff")) {
            buildImage(path);
        } else if (suffix == QStringLiteral("pdf")) {
            buildPdf(path);
        } else if (suffix == QStringLiteral("txt") || suffix == QStringLiteral("md")
                   || suffix == QStringLiteral("markdown")) {
            buildText(path);
        } else {
            auto* label = new QLabel(QStringLiteral("这个格式暂时不能在工作台里预览，可以用「打开位置」查看。"));
            label->setWordWrap(true);
            label->setStyleSheet(QStringLiteral("color:%1;").arg(theme::palette().muted.name()));
            m_contentLayout->addWidget(label);
        }
        m_contentLayout->addStretch();
    }

private:
    void addPage(const QPixmap& source, const QString& caption) {
        auto* box = new QWidget;
        auto* column = new QVBoxLayout(box);
        column->setContentsMargins(0, 0, 0, 0);
        column->setSpacing(6);
        auto* label = new QLabel;
        label->setAlignment(Qt::AlignCenter);
        const QPixmap scaled = source.scaledToWidth(qMin(900, source.width()), Qt::SmoothTransformation);
        label->setPixmap(scaled);
        label->setStyleSheet(QStringLiteral("background:%1;border:1px solid %2;border-radius:8px;padding:8px;")
                                 .arg(theme::palette().surfaceAlt.name(), theme::palette().border.name()));
        column->addWidget(label);
        auto* text = new QLabel(caption);
        text->setAlignment(Qt::AlignCenter);
        text->setStyleSheet(QStringLiteral("color:%1;").arg(theme::palette().muted.name()));
        column->addWidget(text);
        m_contentLayout->addWidget(box);
    }

    void buildImage(const QString& path) {
        QPixmap pixmap(path);
        if (pixmap.isNull()) {
            auto* label = new QLabel(QStringLiteral("图片读不出来。"));
            m_contentLayout->addWidget(label);
            return;
        }
        addPage(pixmap, QStringLiteral("%1 × %2").arg(pixmap.width()).arg(pixmap.height()));
    }

    void buildPdf(const QString& path) {
        if (!convert::PdfRender::available()) {
            auto* label = new QLabel(QStringLiteral("系统 PDF 渲染组件不可用，暂时不能预览。"));
            m_contentLayout->addWidget(label);
            return;
        }
        if (!m_temp.isValid()) {
            auto* label = new QLabel(QStringLiteral("临时目录建不了，暂时不能预览。"));
            m_contentLayout->addWidget(label);
            return;
        }
        // WinRT 的 PDF 接口在界面线程上会把 .get() 卡死；渲染放到工作线程，对话框先显示出来。
        m_loading = new QLabel(QStringLiteral("正在渲染 PDF，请稍候…"));
        m_loading->setStyleSheet(QStringLiteral("color:%1;").arg(theme::palette().muted.name()));
        m_contentLayout->addWidget(m_loading);
        const QString tempDir = m_temp.path();
        auto* watcher = new QFutureWatcher<PdfPreviewResult>(this);
        connect(watcher, &QFutureWatcher<PdfPreviewResult>::finished, this, [this, watcher] {
            const PdfPreviewResult result = watcher->result();
            watcher->deleteLater();
            if (m_loading != nullptr) {
                m_loading->deleteLater();
                m_loading = nullptr;
            }
            if (!result.ok) {
                auto* label = new QLabel(QStringLiteral("PDF 渲染失败：%1").arg(result.error));
                label->setWordWrap(true);
                m_contentLayout->addWidget(label);
                return;
            }
            int index = 1;
            for (const QString& page : result.pages) {
                QPixmap pixmap(page);
                if (pixmap.isNull()) continue;
                addPage(pixmap, QStringLiteral("第 %1 页").arg(index++));
            }
            if (index == 1) {
                auto* label = new QLabel(QStringLiteral("这个 PDF 没有可显示的页面。"));
                m_contentLayout->addWidget(label);
            }
        });
        watcher->setFuture(QtConcurrent::run([path, tempDir] {
            PdfPreviewResult result;
            result.ok = convert::PdfRender::renderPages(path, tempDir, QStringLiteral("png"), 110, 40,
                                                       &result.pages, &result.error);
            return result;
        }));
    }

    void buildText(const QString& path) {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly)) {
            auto* label = new QLabel(QStringLiteral("文件读不出来。"));
            m_contentLayout->addWidget(label);
            return;
        }
        QByteArray data = file.read(2 * 1024 * 1024);
        file.close();
        auto* editor = new QPlainTextEdit;
        editor->setReadOnly(true);
        editor->setPlainText(QString::fromUtf8(data));
        editor->setMinimumHeight(480);
        m_contentLayout->addWidget(editor);
    }

    QString m_path;
    QTemporaryDir m_temp;
    QWidget* m_content = nullptr;
    QVBoxLayout* m_contentLayout = nullptr;
    QLabel* m_loading = nullptr;
};

struct PluginInstallOutcome {
    bool ok = false;
    QString error;
};

QString fileSha256(const QString& path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return QString();
    QCryptographicHash hash(QCryptographicHash::Sha256);
    while (!file.atEnd()) {
        const QByteArray chunk = file.read(1024 * 1024);
        if (chunk.isEmpty()) break;
        hash.addData(chunk);
    }
    return QString::fromLatin1(hash.result().toHex());
}

class PluginDownloadDialog final : public QDialog {
public:
    PluginDownloadDialog(QWidget* parent, const convert::PluginInfo& info, std::function<void()> onInstalled)
        : QDialog(parent), m_info(info), m_onInstalled(std::move(onInstalled)) {
        setWindowTitle(QStringLiteral("下载并安装 %1").arg(info.name));
        setMinimumWidth(580);
        setWindowFlag(Qt::WindowContextHelpButtonHint, false);
        auto* layout = new QVBoxLayout(this);
        layout->setContentsMargins(20, 18, 20, 18);
        layout->setSpacing(12);

        auto* title = new QLabel(QStringLiteral("下载并安装 %1").arg(info.name));
        title->setStyleSheet(theme::titleStyle());
        layout->addWidget(title);

        m_sources = info.downloadSources;
        if (m_sources.isEmpty() && !info.downloadUrl.isEmpty()) {
            m_sources.append({QStringLiteral("官方源"), info.downloadUrl});
        }
        m_sourceIndex = 0;

        auto* intro = new QLabel(QStringLiteral("优先从国内镜像下载，镜像没有这个文件或太慢时会自动换官方源；全程在软件里完成，不需要打开浏览器。下载完成后自动装到插件目录，安装包用完就删掉。"));
        intro->setWordWrap(true);
        intro->setStyleSheet(QStringLiteral("color:%1;").arg(theme::palette().muted.name()));
        layout->addWidget(intro);

        if (info.id == QStringLiteral("qpdf")) {
            auto* tip = new QLabel(QStringLiteral(
                "提醒：qpdf 有时候会卡在「正在安装」这一步不动，这是正常现象，不是电脑坏了。"
                "卡住超过 3 分钟就退出奶娃工作台重开，再重新装一次；多试几次一般都能装上。"));
            tip->setWordWrap(true);
            tip->setStyleSheet(QStringLiteral("color:%1;").arg(theme::palette().warn.name()));
            layout->addWidget(tip);
        }

        m_sourceLabel = new QLabel;
        m_sourceLabel->setWordWrap(true);
        m_sourceLabel->setStyleSheet(QStringLiteral("color:%1;font-size:11px;").arg(theme::palette().faint.name()));
        layout->addWidget(m_sourceLabel);

        auto* source = new QLabel(QStringLiteral("下载文件：%1%2")
                                      .arg(packageFileName(),
                                           info.sizeText.isEmpty() ? QString() : QStringLiteral(" · %1").arg(info.sizeText)));
        source->setWordWrap(true);
        source->setStyleSheet(QStringLiteral("color:%1;font-size:11px;").arg(theme::palette().faint.name()));
        layout->addWidget(source);

        m_progress = new QProgressBar;
        m_progress->setRange(0, 100);
        m_progress->setValue(0);
        m_progress->setTextVisible(true);
        m_progress->setFixedHeight(20);
        m_progress->setStyleSheet(QStringLiteral(
            "QProgressBar{background:%1;border:1px solid %2;border-radius:6px;text-align:center;color:%3;}"
            "QProgressBar::chunk{background:%4;border-radius:5px;}")
            .arg(theme::palette().surfaceAlt.name(), theme::palette().border.name(),
                 theme::palette().text.name(), theme::palette().accent.name()));
        layout->addWidget(m_progress);

        m_statusLabel = new QLabel;
        m_statusLabel->setWordWrap(true);
        layout->addWidget(m_statusLabel);

        auto* buttons = new QHBoxLayout;
        buttons->addStretch();
        m_cancelButton = new QPushButton(QStringLiteral("取消下载"));
        m_sourceButton = new QPushButton(QStringLiteral("换源重试"));
        m_sourceButton->setToolTip(QStringLiteral("在清华镜像和官方源之间切换，已经下载的部分会重新下。"));
        m_sourceButton->setVisible(m_sources.size() > 1);
        m_deleteButton = new QPushButton(QStringLiteral("删除下载文件"));
        m_retryButton = new QPushButton(QStringLiteral("重新下载"));
        m_closeButton = new QPushButton(QStringLiteral("关闭"));
        m_retryButton->hide();
        m_deleteButton->setEnabled(false);
        m_closeButton->setEnabled(false);
        buttons->addWidget(m_cancelButton);
        buttons->addWidget(m_sourceButton);
        buttons->addWidget(m_deleteButton);
        buttons->addWidget(m_retryButton);
        buttons->addWidget(m_closeButton);
        layout->addLayout(buttons);

        m_packagePath = QDir(convert::PluginManager::rootDir())
                            .filePath(QStringLiteral(".downloads/") + packageFileName());
        m_downloader = new convert::PluginDownloader(this);
        m_installWatcher = new QFutureWatcher<PluginInstallOutcome>(this);

        connect(m_cancelButton, &QPushButton::clicked, this, [this] { cancelDownload(); });
        connect(m_sourceButton, &QPushButton::clicked, this, [this] { switchSourceManually(); });
        connect(m_deleteButton, &QPushButton::clicked, this, [this] { deleteDownloadFiles(); });
        connect(m_retryButton, &QPushButton::clicked, this, [this] {
            if (m_downloadComplete) {
                installDownloaded();
            } else {
                m_sourceIndex = 0;
                m_attemptErrors.clear();
                m_autoResumeCount = 0;
                startDownload();
            }
        });
        connect(m_closeButton, &QPushButton::clicked, this, &QDialog::close);
        connect(m_downloader, &convert::PluginDownloader::progress, this,
                [this](qint64 received, qint64 total) { updateProgress(received, total); });
        connect(m_downloader, &convert::PluginDownloader::finished, this,
                [this](bool ok, const QString& error) { onDownloadFinished(ok, error); });
        connect(m_installWatcher, &QFutureWatcher<PluginInstallOutcome>::finished, this, [this] {
            if (!m_installWatcher->isFinished()) return;
            onInstallFinished(m_installWatcher->result());
        });

        refreshSourceLabel();
        setStatusText(QStringLiteral("准备下载…"));
        QTimer::singleShot(0, this, [this] { startDownload(); });
    }

    void closeEvent(QCloseEvent* event) override {
        if (m_installBusy) {
            QMessageBox::information(this, QStringLiteral("正在安装"),
                                     QStringLiteral("安装还没结束，等它装完就会自动回到插件中心。"));
            event->ignore();
            return;
        }
        if (m_downloader->active()) {
            const QMessageBox::StandardButton answer = QMessageBox::question(
                this, QStringLiteral("下载还没完成"),
                QStringLiteral("关闭会停止下载，已经下载的那部分会留在插件的临时目录里。确定关闭吗？"),
                QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
            if (answer != QMessageBox::Yes) {
                event->ignore();
                return;
            }
            m_cancelRequested = true;
            m_downloader->cancel();
        }
        QDialog::closeEvent(event);
    }

private:
    QString packageFileName() const {
        QString name = m_info.downloadFileName;
        if (name.isEmpty() && !m_sources.isEmpty()) name = QUrl(m_sources.first().url).fileName();
        if (name.isEmpty()) name = QUrl(m_info.downloadUrl).fileName();
        if (name.isEmpty()) name = m_info.id + QStringLiteral(".download");
        return name;
    }

    void refreshSourceLabel() {
        if (m_sources.isEmpty()) {
            m_sourceLabel->setText(QStringLiteral("没有可用的下载源。"));
            return;
        }
        QStringList others;
        for (int index = 0; index < m_sources.size(); ++index) {
            if (index != m_sourceIndex) others << m_sources.at(index).name;
        }
        m_sourceLabel->setText(QStringLiteral("当前下载源：%1%2")
                                   .arg(m_sources.at(m_sourceIndex).name,
                                        others.isEmpty() ? QString()
                                                         : QStringLiteral("　·　备用：%1").arg(others.join(QStringLiteral("、")))));
        if (m_sourceButton != nullptr) {
            m_sourceButton->setText(m_sources.size() > 1
                                        ? QStringLiteral("换到%1").arg(m_sources.at((m_sourceIndex + 1) % m_sources.size()).name)
                                        : QStringLiteral("换源重试"));
        }
    }

    QString failureHint() const {
        const QString all = m_attemptErrors.join(QStringLiteral(" "));
        if (all.contains(QStringLiteral("磁盘")) || all.contains(QStringLiteral("写不进")) || all.contains(QStringLiteral("空间不够"))) {
            return QStringLiteral("本机磁盘空间不足或插件目录没有写权限，先清理空间，或者到插件中心换个目录再试。");
        }
        if (all.contains(QStringLiteral("校验")) || all.contains(QStringLiteral("大小不对")) || all.contains(QStringLiteral("不完整"))) {
            return QStringLiteral("下载到的文件不完整或被中间网络改坏了，不是电脑坏了；换个网络或稍后重试。");
        }
        if (all.contains(QStringLiteral("HTTP 404")) || all.contains(QStringLiteral("找不到")) || all.contains(QStringLiteral("HTTP 403"))) {
            return QStringLiteral("下载源上暂时没有这个文件，可能是镜像还没同步，或官方发布地址变了。");
        }
        if (all.contains(QStringLiteral("域名解析")) || all.contains(QStringLiteral("超时")) || all.contains(QStringLiteral("网络"))
            || all.contains(QStringLiteral("连接"))) {
            return QStringLiteral("网络不通或太慢，和软件本身没关系；检查网络/代理后点「两个源都重试」。");
        }
        return QStringLiteral("网络、下载源或本机安全软件拦截都可能，先点「两个源都重试」；还不行就换个网络。");
    }

    void switchSourceManually() {
        if (m_installBusy || m_sources.size() < 2) return;
        m_downloadComplete = false;
        if (m_downloader->active()) {
            m_switchPending = true;
            m_cancelButton->setEnabled(false);
            setStatusText(QStringLiteral("正在停掉当前下载，准备换源…"));
            m_downloader->cancel();
            return;
        }
        m_sourceIndex = (m_sourceIndex + 1) % m_sources.size();
        m_attemptErrors.clear();
        m_autoResumeCount = 0;
        refreshSourceLabel();
        startDownload();
    }

    bool hasDownloadFile() const {
        return QFileInfo::exists(m_packagePath) || QFileInfo::exists(m_packagePath + QStringLiteral(".part"));
    }

    void setStatusText(const QString& text, bool error = false) {
        m_statusLabel->setText(text);
        m_statusLabel->setStyleSheet(QStringLiteral("color:%1;")
                                         .arg(error ? theme::palette().danger.name()
                                                    : theme::palette().muted.name()));
    }

    void startDownload() {
        if (m_downloader->active() || m_installBusy) return;
        if (m_sources.isEmpty()) {
            setStatusText(QStringLiteral("这个插件没有配置下载地址，只能用「安装本地文件…」。"), true);
            m_closeButton->setEnabled(true);
            return;
        }
        m_downloadComplete = false;
        m_cancelRequested = false;
        m_switchPending = false;
        m_startedAt.start();
        m_lastUiTick = -1000;
        m_progress->setRange(0, 100);
        m_resumeBase = QFileInfo(m_packagePath + QStringLiteral(".part")).size();
        m_progress->setValue(m_resumeBase > 0 && m_info.downloadBytes > 0
                                 ? qBound(0, static_cast<int>(m_resumeBase * 100 / m_info.downloadBytes), 100)
                                 : 0);
        m_cancelButton->show();
        m_cancelButton->setEnabled(true);
        m_sourceButton->setEnabled(true);
        m_deleteButton->setEnabled(false);
        m_retryButton->hide();
        m_closeButton->setEnabled(false);
        refreshSourceLabel();
        if (m_resumeBase > 0) {
            setStatusText(QStringLiteral("正在从 %1 继续下载…").arg(humanBytes(m_resumeBase)));
        } else {
            setStatusText(QStringLiteral("正在连接%1…").arg(m_sources.at(m_sourceIndex).name));
        }
        const bool started = m_downloader->start(QUrl(m_sources.at(m_sourceIndex).url), m_packagePath,
                                                 m_info.downloadBytes);
        if (!started) {
            m_cancelButton->hide();
            m_closeButton->setEnabled(true);
            m_retryButton->show();
            m_deleteButton->setEnabled(hasDownloadFile());
        }
    }

    void cancelDownload() {
        if (!m_downloader->active()) return;
        m_cancelRequested = true;
        m_cancelButton->setEnabled(false);
        setStatusText(QStringLiteral("正在取消下载…"));
        m_downloader->cancel();
    }

    void deleteDownloadFiles() {
        if (m_installBusy) return;
        QFile::remove(m_packagePath);
        QFile::remove(m_packagePath + QStringLiteral(".part"));
        m_downloadComplete = false;
        m_retryButton->hide();
        m_deleteButton->setEnabled(false);
        m_progress->setRange(0, 100);
        m_progress->setValue(0);
        setStatusText(QStringLiteral("已删除下载文件。"));
        QDir().rmdir(QFileInfo(m_packagePath).absolutePath());
    }

    void updateProgress(qint64 received, qint64 total) {
        const qint64 expected = total > 0 ? total : m_info.downloadBytes;
        if (expected > 0) {
            m_progress->setRange(0, 100);
            m_progress->setValue(qBound(0, static_cast<int>(received * 100 / expected), 100));
        } else {
            m_progress->setRange(0, 0);
        }
        const qint64 now = m_startedAt.elapsed();
        if (now - m_lastUiTick < 120 && (expected <= 0 || received < expected)) return;
        m_lastUiTick = now;
        const double seconds = qMax<qint64>(1, now) / 1000.0;
        const double speed = qMax<qint64>(0, received - m_resumeBase) / seconds;
        QString text = expected > 0
            ? QStringLiteral("已下载 %1 / %2").arg(humanBytes(received), humanBytes(expected))
            : QStringLiteral("已下载 %1").arg(humanBytes(received));
        if (speed > 1024) {
            text += QStringLiteral(" · %1/s").arg(humanBytes(static_cast<qint64>(speed)));
            if (expected > received) {
                const int remaining = static_cast<int>((expected - received) / speed);
                if (remaining >= 60) {
                    text += QStringLiteral(" · 还剩 %1 分 %2 秒").arg(remaining / 60).arg(remaining % 60);
                } else if (remaining > 0) {
                    text += QStringLiteral(" · 还剩 %1 秒").arg(remaining);
                }
            }
        }
        setStatusText(text);
    }

    void onDownloadFinished(bool ok, const QString& error) {
        if (m_installBusy) return;
        m_cancelButton->hide();
        m_closeButton->setEnabled(true);
        m_deleteButton->setEnabled(hasDownloadFile());
        if (m_switchPending) {
            m_switchPending = false;
            m_sourceIndex = (m_sourceIndex + 1) % m_sources.size();
            m_attemptErrors.clear();
            refreshSourceLabel();
            setStatusText(QStringLiteral("正在换到%1…").arg(m_sources.at(m_sourceIndex).name));
            QTimer::singleShot(0, this, [this] { startDownload(); });
            return;
        }
        if (!ok) {
            if (m_cancelRequested || error == QStringLiteral("已取消")) {
                setStatusText(QStringLiteral("下载已取消。已经下载的部分留在插件的临时目录里，可以点「继续下载」接着下，或点「删除下载文件」清掉。"));
                m_retryButton->setText(hasDownloadFile() ? QStringLiteral("继续下载") : QStringLiteral("重新下载"));
                m_retryButton->show();
                return;
            }
            m_attemptErrors << QStringLiteral("%1：%2").arg(m_sources.at(m_sourceIndex).name, error);
            // 官方源偶尔会断流；只要还有断点，先自动续几次，别让用户从头下。
            if (m_sources.size() == 1 && hasDownloadFile() && m_autoResumeCount < 3
                && error.startsWith(QStringLiteral("连接中断"))) {
                ++m_autoResumeCount;
                setStatusText(QStringLiteral("%1\n3 秒后从断点继续下载（第 %2 次自动续传）…")
                                  .arg(error).arg(m_autoResumeCount));
                m_retryButton->hide();
                m_deleteButton->setEnabled(true);
                m_closeButton->setEnabled(true);
                QTimer::singleShot(3000, this, [this] { startDownload(); });
                return;
            }
            if (m_sourceIndex + 1 < m_sources.size()) {
                ++m_sourceIndex;
                refreshSourceLabel();
                setStatusText(QStringLiteral("%1没成功：%2\n正在自动换到%3…")
                                  .arg(m_sources.at(m_sourceIndex - 1).name, error,
                                       m_sources.at(m_sourceIndex).name));
                m_retryButton->hide();
                m_deleteButton->setEnabled(hasDownloadFile());
                m_closeButton->setEnabled(true);
                QTimer::singleShot(900, this, [this] { startDownload(); });
                return;
            }
            const QString headline = m_sources.size() > 1 ? QStringLiteral("两个下载源都没成功，暂时下不起。")
                                                           : QStringLiteral("下载没成功，暂时下不起。");
            setStatusText(QStringLiteral("%1\n%2\n判断：%3")
                              .arg(headline, m_attemptErrors.join(QStringLiteral("\n")), failureHint()), true);
            m_retryButton->setText(m_sources.size() > 1 ? QStringLiteral("两个源都重试")
                                                        : (hasDownloadFile() ? QStringLiteral("继续下载")
                                                                            : QStringLiteral("重新下载")));
            m_retryButton->show();
            return;
        }
        m_downloadComplete = true;
        m_autoResumeCount = 0;
        m_progress->setRange(0, 100);
        m_progress->setValue(100);
        m_deleteButton->setEnabled(false);
        m_sourceButton->setEnabled(false);
        m_closeButton->setEnabled(false);
        setStatusText(QStringLiteral("下载完成，正在校验并安装…"));
        installDownloaded();
    }

    void installDownloaded() {
        if (m_installBusy || !m_downloadComplete) return;
        m_installBusy = true;
        m_retryButton->hide();
        m_deleteButton->setEnabled(false);
        m_cancelButton->hide();
        m_closeButton->setEnabled(false);
        const convert::PluginInfo info = m_info;
        const QString package = m_packagePath;
        setStatusText(info.id == QStringLiteral("qpdf")
                          ? QStringLiteral("正在把 qpdf 装到插件目录…要是卡住超过 3 分钟没动静，退出奶娃工作台重开、"
                                           "再装一次就好，多试几次一般都能装上。")
                          : QStringLiteral("正在安装到插件目录，LibreOffice 解包可能要几分钟…"));
        m_installWatcher->setFuture(QtConcurrent::run([info, package] {
            PluginInstallOutcome outcome;
            const QFileInfo fileInfo(package);
            if (!fileInfo.isFile()) {
                outcome.error = QStringLiteral("下载文件不见了，请重新下载。");
                return outcome;
            }
            if (info.downloadBytes > 0 && fileInfo.size() != info.downloadBytes) {
                outcome.error = QStringLiteral("下载文件大小不对（%1 / %2 字节），可能没有下完整。").arg(fileInfo.size()).arg(info.downloadBytes);
                return outcome;
            }
            if (!info.sha256.isEmpty()) {
                const QString actual = fileSha256(package);
                if (actual.compare(info.sha256, Qt::CaseInsensitive) != 0) {
                    outcome.error = QStringLiteral("下载文件校验失败，为了安全没有执行安装。请删掉后重新下载。");
                    return outcome;
                }
            }
            QString error;
            bool ok = false;
            if (info.id == QStringLiteral("qpdf")) {
                ok = convert::PluginManager::installQpdfFromZip(package, &error);
            } else if (info.id == QStringLiteral("libreoffice")) {
                ok = convert::PluginManager::installLibreOfficeFromMsi(package, &error);
            } else {
                error = QStringLiteral("这个插件暂时不支持自动安装。");
            }
            outcome.ok = ok;
            outcome.error = error;
            return outcome;
        }));
    }

    void onInstallFinished(const PluginInstallOutcome& outcome) {
        m_installBusy = false;
        m_closeButton->setEnabled(true);
        m_closeButton->setText(QStringLiteral("关闭"));
        if (outcome.ok) {
            QFile::remove(m_packagePath);
            QFile::remove(m_packagePath + QStringLiteral(".part"));
            QDir().rmdir(QFileInfo(m_packagePath).absolutePath());
            m_downloadComplete = false;
            m_deleteButton->hide();
            m_retryButton->hide();
            m_progress->setValue(100);
            setStatusText(QStringLiteral("安装完成，可以直接用了。"));
            m_closeButton->setText(QStringLiteral("完成"));
            if (m_onInstalled) m_onInstalled();
            return;
        }
        m_deleteButton->setVisible(true);
        m_deleteButton->setEnabled(hasDownloadFile());
        m_sourceButton->setEnabled(true);
        m_retryButton->setText(QStringLiteral("重新安装"));
        m_retryButton->show();
        setStatusText(QStringLiteral("安装失败：%1\n可以点「换到%2」重新下载，或点「删除下载文件」清掉再试。")
                          .arg(outcome.error, m_sources.size() > 1 ? m_sources.at((m_sourceIndex + 1) % m_sources.size()).name : QStringLiteral("其他源")),
                      true);
    }

    convert::PluginInfo m_info;
    std::function<void()> m_onInstalled;
    convert::PluginDownloader* m_downloader = nullptr;
    QFutureWatcher<PluginInstallOutcome>* m_installWatcher = nullptr;
    QString m_packagePath;
    QProgressBar* m_progress = nullptr;
    QLabel* m_statusLabel = nullptr;
    QPushButton* m_cancelButton = nullptr;
    QPushButton* m_sourceButton = nullptr;
    QLabel* m_sourceLabel = nullptr;
    QVector<convert::PluginSource> m_sources;
    QStringList m_attemptErrors;
    int m_sourceIndex = 0;
    bool m_switchPending = false;
    QPushButton* m_deleteButton = nullptr;
    QPushButton* m_retryButton = nullptr;
    QPushButton* m_closeButton = nullptr;
    QElapsedTimer m_startedAt;
    qint64 m_lastUiTick = -1000;
    qint64 m_resumeBase = 0;
    int m_autoResumeCount = 0;
    bool m_downloadComplete = false;
    bool m_cancelRequested = false;
    bool m_installBusy = false;
};

class PluginCenterDialog : public QDialog {
public:
    PluginCenterDialog(QWidget* parent, Config* config, const QString& highlight)
        : QDialog(parent), m_config(config), m_highlight(highlight) {
        setWindowTitle(QStringLiteral("插件中心"));
        resize(920, 720);
        auto* layout = new QVBoxLayout(this);
        layout->setContentsMargins(20, 18, 20, 18);
        layout->setSpacing(12);

        auto* title = new QLabel(QStringLiteral("插件中心"));
        title->setStyleSheet(theme::titleStyle());
        layout->addWidget(title);
        auto* intro = new QLabel(QStringLiteral("按用途列出转换会用到的引擎。插件全部是便携版，解压到软件目录下的 plugins，不写注册表，也不会主动占用 C 盘。需要哪个就装哪个，主安装包不跟着变大。"));
        intro->setWordWrap(true);
        intro->setStyleSheet(QStringLiteral("color:%1;").arg(theme::palette().muted.name()));
        layout->addWidget(intro);

        m_detectedLabel = new QLabel;
        m_detectedLabel->setWordWrap(true);
        m_detectedLabel->setStyleSheet(QStringLiteral("color:%1;font-size:11px;").arg(theme::palette().faint.name()));
        layout->addWidget(m_detectedLabel);

        auto* rootRow = new QHBoxLayout;
        auto* rootTitle = new QLabel(QStringLiteral("插件目录"));
        rootTitle->setFixedWidth(70);
        m_rootLabel = new QLabel;
        m_rootLabel->setStyleSheet(QStringLiteral("color:%1;").arg(theme::palette().text.name()));
        auto* changeButton = new QPushButton(QStringLiteral("更改…"));
        auto* openButton = new QPushButton(QStringLiteral("打开目录"));
        auto* refreshButton = new QPushButton(QStringLiteral("刷新"));
        rootRow->addWidget(rootTitle);
        rootRow->addWidget(m_rootLabel, 1);
        rootRow->addWidget(changeButton);
        rootRow->addWidget(openButton);
        rootRow->addWidget(refreshButton);
        layout->addLayout(rootRow);

        m_scroll = new QScrollArea;
        m_scroll->setWidgetResizable(true);
        m_scroll->setFrameShape(QFrame::NoFrame);
        m_listHost = new QWidget;
        m_listLayout = new QVBoxLayout(m_listHost);
        m_listLayout->setContentsMargins(0, 0, 8, 0);
        m_listLayout->setSpacing(10);
        m_scroll->setWidget(m_listHost);
        layout->addWidget(m_scroll, 1);

        auto* footer = new QHBoxLayout;
        footer->addStretch();
        auto* closeButton = new QPushButton(QStringLiteral("关闭"));
        connect(closeButton, &QPushButton::clicked, this, &QDialog::accept);
        footer->addWidget(closeButton);
        layout->addLayout(footer);

        connect(changeButton, &QPushButton::clicked, this, [this] {
            const QString dir = QFileDialog::getExistingDirectory(this, QStringLiteral("选择插件目录"),
                                                                  convert::PluginManager::rootDir());
            if (dir.isEmpty()) return;
            convert::PluginManager::setRootDir(dir);
            if (m_config != nullptr) {
                m_config->set(QStringLiteral("convert.plugins_dir"), QDir::cleanPath(dir));
                m_config->save();
            }
            rebuild();
            if (onChanged) onChanged();
        });
        connect(openButton, &QPushButton::clicked, this, [] {
            const QString dir = convert::PluginManager::rootDir();
            QDir().mkpath(dir);
            QDesktopServices::openUrl(QUrl::fromLocalFile(dir));
        });
        connect(refreshButton, &QPushButton::clicked, this, [this] { rebuild(); });
        connect(convert::CapabilityScanner::instance(), &convert::CapabilityScanner::capabilitiesChanged,
                this, [this] { rebuild(); });

        rebuild();
    }

    std::function<void()> onChanged;

private:
    void rebuild() {
        m_rootLabel->setText(QDir::toNativeSeparators(convert::PluginManager::rootDir()));
        const convert::CapabilitySnapshot snapshot = convert::CapabilityScanner::instance()->snapshot();
        if (snapshot.valid) {
            QStringList found;
            if (snapshot.wps) found << QStringLiteral("WPS Office");
            if (snapshot.msOffice) found << QStringLiteral("Microsoft Office");
            if (snapshot.libreOffice) found << QStringLiteral("LibreOffice 便携版");
            if (snapshot.qpdf) found << QStringLiteral("qpdf");
            if (snapshot.ffmpeg) found << QStringLiteral("FFmpeg");
            if (snapshot.windowsTar) found << QStringLiteral("Windows tar");
            if (snapshot.sevenZip) found << QStringLiteral("7-Zip");
            m_detectedLabel->setText(found.isEmpty()
                ? QStringLiteral("后台检测已完成：这台电脑暂时只用到内置引擎。检测记录 %1。").arg(snapshot.checkedAt)
                : QStringLiteral("后台检测到本机可用：%1。已记录，转换时会直接复用。检测时间 %2。")
                      .arg(found.join(QStringLiteral("、")), snapshot.checkedAt));
        } else {
            m_detectedLabel->setText(QStringLiteral("启动 30 秒后会在后台检测本机 Office/WPS 和已装插件；检测完这里会显示结果，转换时直接复用，不用每次重新找。"));
        }
        while (QLayoutItem* child = m_listLayout->takeAt(0)) {
            if (child->widget() != nullptr) child->widget()->deleteLater();
            delete child;
        }
        const QStringList order = {QStringLiteral("图片"), QStringLiteral("视频"), QStringLiteral("音频"),
                                   QStringLiteral("文档"), QStringLiteral("PDF"), QStringLiteral("压缩包"),
                                   QStringLiteral("内置"), QStringLiteral("其他")};
        const QVector<convert::PluginInfo> plugins = convert::PluginManager::all();
        QHash<QString, QVector<convert::PluginInfo>> grouped;
        for (const convert::PluginInfo& info : plugins) {
            QString category = info.category;
            if (category.isEmpty()) category = QStringLiteral("其他");
            grouped[category].append(info);
        }
        QStringList categories;
        for (const QString& category : order) {
            if (grouped.contains(category)) categories << category;
        }
        for (auto it = grouped.begin(); it != grouped.end(); ++it) {
            if (!categories.contains(it.key())) categories << it.key();
        }
        for (const QString& category : categories) {
            auto* heading = new QLabel(category);
            heading->setStyleSheet(theme::sectionStyle());
            m_listLayout->addWidget(heading);
            for (const convert::PluginInfo& info : grouped.value(category)) {
                m_listLayout->addWidget(makeCard(info));
            }
        }
        if (categories.isEmpty()) {
            auto* empty = new QLabel(QStringLiteral("没有可列出的插件。"));
            empty->setStyleSheet(QStringLiteral("color:%1;").arg(theme::palette().muted.name()));
            m_listLayout->addWidget(empty);
        }
        m_listLayout->addStretch();
    }

    QWidget* makeCard(const convert::PluginInfo& info) {
        const theme::Palette& p = theme::palette();
        auto* card = new QFrame;
        card->setObjectName(QStringLiteral("pluginCard"));
        styleCard(card);
        auto* layout = new QVBoxLayout(card);
        layout->setContentsMargins(16, 14, 16, 14);
        layout->setSpacing(8);

        auto* top = new QHBoxLayout;
        auto* name = new QLabel(info.name);
        name->setStyleSheet(QStringLiteral("font-size:14px;font-weight:700;color:%1;").arg(p.text.name()));
        top->addWidget(name);
        auto* badge = new QLabel;
        if (info.bundled) {
            badge->setText(QStringLiteral("已内置"));
            badge->setStyleSheet(QStringLiteral("color:%1;font-size:11px;").arg(p.success.name()));
        } else if (info.installed) {
            badge->setText(QStringLiteral("已安装"));
            badge->setStyleSheet(QStringLiteral("color:%1;font-size:11px;").arg(p.success.name()));
        } else if (info.placeholder) {
            badge->setText(QStringLiteral("后续版本"));
            badge->setStyleSheet(QStringLiteral("color:%1;font-size:11px;").arg(p.muted.name()));
        } else {
            badge->setText(QStringLiteral("未安装"));
            badge->setStyleSheet(QStringLiteral("color:%1;font-size:11px;").arg(p.warn.name()));
        }
        top->addWidget(badge);
        if (info.id == m_highlight) {
            auto* need = new QLabel(QStringLiteral("这次转换需要它"));
            need->setStyleSheet(QStringLiteral("color:%1;font-size:11px;font-weight:600;").arg(p.accent.name()));
            top->addWidget(need);
        }
        top->addStretch();
        if (!info.bundled && !info.installed && !info.placeholder) {
            if (!info.downloadUrl.isEmpty()) {
                auto* download = new QPushButton(QStringLiteral("下载并安装"));
                download->setToolTip(QStringLiteral("在软件里直接下载，显示进度和速度，随时可以取消。"));
                connect(download, &QPushButton::clicked, this, [this, info] {
                    PluginDownloadDialog dialog(this, info, [this] {
                        rebuild();
                        if (onChanged) onChanged();
                        convert::CapabilityScanner::instance()->scanNow();
                    });
                    dialog.exec();
                    rebuild();
                });
                top->addWidget(download);
            }
            auto* install = new QPushButton(QStringLiteral("安装本地文件…"));
            connect(install, &QPushButton::clicked, this, [this, info] { installFromFile(info); });
            top->addWidget(install);
        }
        if (info.installed && !info.bundled && !info.placeholder
            && (info.id == QStringLiteral("qpdf") || info.id == QStringLiteral("libreoffice")
                || info.id == QStringLiteral("7zip"))) {
            auto* remove = new QPushButton(QStringLiteral("删除插件"));
            remove->setToolTip(QStringLiteral("只删除软件目录里的便携版插件，不会动系统里安装的 Office/WPS。"));
            connect(remove, &QPushButton::clicked, this, [this, info] {
                const QString where = QDir::toNativeSeparators(info.path);
                if (QMessageBox::question(this, QStringLiteral("删除插件"),
                                          QStringLiteral("确定删除 %1 吗？\n\n只会删掉软件插件目录里的文件：\n%2\n\n系统里安装的 Office/WPS 不受影响，下次还能重新下载。")
                                              .arg(info.name, where),
                                          QMessageBox::Yes | QMessageBox::No, QMessageBox::No)
                    != QMessageBox::Yes) {
                    return;
                }
                QString error;
                if (!convert::PluginManager::removeInstalled(info.id, &error)) {
                    QMessageBox::warning(this, QStringLiteral("删除失败"), error);
                    return;
                }
                rebuild();
                if (onChanged) onChanged();
                convert::CapabilityScanner::instance()->scanNow();
            });
            top->addWidget(remove);
        }
        layout->addLayout(top);

        auto* purpose = new QLabel(info.purpose);
        purpose->setWordWrap(true);
        purpose->setStyleSheet(QStringLiteral("color:%1;").arg(p.text.name()));
        layout->addWidget(purpose);

        QStringList meta;
        if (!info.version.isEmpty()) meta << QStringLiteral("版本 %1").arg(info.version);
        if (!info.sizeText.isEmpty()) meta << QStringLiteral("下载约 %1").arg(info.sizeText);
        if (!info.license.isEmpty()) meta << QStringLiteral("许可证 %1").arg(info.license);
        if (!info.note.isEmpty()) meta << info.note;
        if (!meta.isEmpty()) {
            auto* metaLabel = new QLabel(meta.join(QStringLiteral(" · ")));
            metaLabel->setWordWrap(true);
            metaLabel->setStyleSheet(QStringLiteral("color:%1;font-size:11px;").arg(p.muted.name()));
            layout->addWidget(metaLabel);
        }
        if (info.installed && !info.path.isEmpty()) {
            auto* path = new QLabel(QDir::toNativeSeparators(info.path));
            path->setWordWrap(true);
            path->setStyleSheet(QStringLiteral("color:%1;font-size:11px;").arg(p.faint.name()));
            layout->addWidget(path);
        }

        if (info.id == m_highlight) {
            auto* effect = new QGraphicsOpacityEffect(card);
            card->setGraphicsEffect(effect);
            auto* animation = new QPropertyAnimation(effect, "opacity", card);
            animation->setDuration(700);
            animation->setStartValue(1.0);
            animation->setKeyValueAt(0.5, 0.55);
            animation->setEndValue(1.0);
            animation->setLoopCount(3);
            animation->start(QAbstractAnimation::DeleteWhenStopped);
            card->setStyleSheet(theme::cardStyle()
                                + QStringLiteral("QFrame#pluginCard{border:2px solid %1;}").arg(p.accent.name()));
        }
        return card;
    }

    void installFromFile(const convert::PluginInfo& info) {
        QString filter;
        if (info.id == QStringLiteral("qpdf")) {
            filter = QStringLiteral("qpdf 压缩包 (*.zip)");
        } else if (info.id == QStringLiteral("libreoffice")) {
            filter = QStringLiteral("LibreOffice 安装包 (*.msi)");
        } else {
            filter = QStringLiteral("所有文件 (*.*)");
        }
        const QString file = QFileDialog::getOpenFileName(this, QStringLiteral("选择已下载的 %1").arg(info.name),
                                                          QString(), filter);
        if (file.isEmpty()) return;
        QString error;
        bool ok = false;
        if (info.id == QStringLiteral("qpdf")) {
            ok = convert::PluginManager::installQpdfFromZip(file, &error);
        } else if (info.id == QStringLiteral("libreoffice")) {
            ok = convert::PluginManager::installLibreOfficeFromMsi(file, &error);
        } else {
            error = QStringLiteral("这个插件暂时不支持自动安装。");
        }
        if (!ok) {
            QMessageBox::warning(this, QStringLiteral("安装失败"), error);
            return;
        }
        Toast::notify(this, QStringLiteral("%1 已经装到软件目录下的 plugins。").arg(info.name));
        rebuild();
        if (onChanged) onChanged();
        convert::CapabilityScanner::instance()->scanNow();
    }

    Config* m_config = nullptr;
    QString m_highlight;
    QLabel* m_rootLabel = nullptr;
    QLabel* m_detectedLabel = nullptr;
    QScrollArea* m_scroll = nullptr;
    QWidget* m_listHost = nullptr;
    QVBoxLayout* m_listLayout = nullptr;
};

} // namespace

ConverterDropArea::ConverterDropArea(QWidget* parent) : QFrame(parent) {
    setObjectName(QStringLiteral("converterDropArea"));
    setAcceptDrops(true);
    setCursor(Qt::PointingHandCursor);
    const theme::Palette& p = theme::palette();
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(18, 16, 18, 16);
    layout->setSpacing(8);
    m_art = new QLabel(this);
    m_art->setObjectName(QStringLiteral("dropArt"));
    m_art->setAttribute(Qt::WA_TransparentForMouseEvents);
    m_art->setFixedSize(120, 88);
    QPixmap art(QStringLiteral(":/empty/empty-convert@2x.png"));
    if (art.isNull()) art.load(QStringLiteral(":/empty/empty-convert.png"));
    if (!art.isNull()) {
        QPixmap scaled = art.scaled(240, 176, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        scaled.setDevicePixelRatio(2.0);
        m_art->setPixmap(scaled);
    }
    m_art->hide();
    auto* icon = new QLabel(QStringLiteral("＋"));
    icon->setObjectName(QStringLiteral("dropIcon"));
    icon->setAlignment(Qt::AlignCenter);
    icon->setStyleSheet(QStringLiteral("font-size:26px;font-weight:700;color:%1;").arg(p.accent.name()));
    layout->addWidget(icon);
    auto* title = new QLabel(QStringLiteral("把文件拖到这里"));
    title->setObjectName(QStringLiteral("dropTitle"));
    title->setAlignment(Qt::AlignCenter);
    title->setStyleSheet(QStringLiteral("font-size:13px;font-weight:700;color:%1;").arg(p.text.name()));
    layout->addWidget(title);
    auto* hint = new QLabel(QStringLiteral("也可以右键选择文件。支持图片、视频、音频、PDF、Office 文档和 ZIP/7Z/TAR。"));
    hint->setObjectName(QStringLiteral("dropHint"));
    hint->setAlignment(Qt::AlignCenter);
    hint->setWordWrap(true);
    hint->setStyleSheet(QStringLiteral("color:%1;font-size:11px;").arg(p.muted.name()));
    layout->addWidget(hint);
    auto* browseRow = new QHBoxLayout;
    browseRow->addStretch();
    auto* browse = new QPushButton(QStringLiteral("选择文件"));
    browse->setObjectName(QStringLiteral("dropBrowse"));
    browse->setFixedSize(112, 34);
    browse->setCursor(Qt::PointingHandCursor);
    browse->setStyleSheet(QStringLiteral("QPushButton{background:%1;color:%2;border:none;border-radius:8px;font-weight:600;}"
                                         "QPushButton:hover{background:%3;}")
                              .arg(p.accent.name(), p.bg.name(), p.accentSoft.name()));
    connect(browse, &QPushButton::clicked, this, &ConverterDropArea::browseRequested);
    browseRow->addWidget(browse);
    browseRow->addStretch();
    layout->addLayout(browseRow);
    setMinimumHeight(148);
    setStyleSheet(QStringLiteral("QFrame#converterDropArea{background:%1;border:1px dashed %2;border-radius:12px;}"
                                 "QFrame#converterDropArea[active=\"true\"]{border:1px solid %3;background:%4;}")
                      .arg(p.surfaceAlt.name(), p.border.name(), p.accent.name(), p.surface.name()));
}

void ConverterDropArea::setCompact(bool compact) {
    m_compact = compact;
    if (auto* icon = findChild<QLabel*>(QStringLiteral("dropIcon"))) icon->setVisible(!compact);
    if (auto* title = findChild<QLabel*>(QStringLiteral("dropTitle"))) {
        title->setText(compact ? QStringLiteral("继续拖入文件，或点「选择文件」")
                               : QStringLiteral("把文件拖到这里"));
    }
    if (auto* hint = findChild<QLabel*>(QStringLiteral("dropHint"))) hint->setVisible(!compact);
    if (m_art != nullptr) {
        m_art->setVisible(!compact && window() != nullptr && window()->height() >= 700);
    }
    setMinimumHeight(compact ? 84 : 148);
    setMaximumHeight(compact ? 84 : 16777215);
}

void ConverterDropArea::resizeEvent(QResizeEvent* event) {
    QFrame::resizeEvent(event);
    if (m_art == nullptr) return;
    m_art->move(width() - m_art->width() - 14, 10);
    m_art->setVisible(!m_compact && window() != nullptr && window()->height() >= 700);
}

void ConverterDropArea::setActive(bool active) {
    m_active = active;
    setProperty("active", active);
    style()->unpolish(this);
    style()->polish(this);
    update();
}

void ConverterDropArea::dragEnterEvent(QDragEnterEvent* event) {
    if (!localFilesFromMime(event->mimeData()).isEmpty()) {
        setActive(true);
        event->acceptProposedAction();
        return;
    }
    event->ignore();
}

void ConverterDropArea::dragMoveEvent(QDragMoveEvent* event) {
    if (!localFilesFromMime(event->mimeData()).isEmpty()) {
        event->acceptProposedAction();
        return;
    }
    event->ignore();
}

void ConverterDropArea::dragLeaveEvent(QDragLeaveEvent* event) {
    setActive(false);
    event->accept();
}

void ConverterDropArea::dropEvent(QDropEvent* event) {
    setActive(false);
    const QStringList files = localFilesFromMime(event->mimeData());
    if (files.isEmpty()) {
        event->ignore();
        return;
    }
    event->acceptProposedAction();
    emit filesDropped(files);
}

void ConverterDropArea::contextMenuEvent(QContextMenuEvent* event) {
    QMenu menu(this);
    QAction* browse = menu.addAction(QStringLiteral("选择文件…"));
    QAction* chosen = menu.exec(event->globalPos());
    if (chosen == browse) emit browseRequested();
}

ConverterPage::ConverterPage(Config* config, QWidget* parent) : QWidget(parent), m_config(config) {
    setObjectName(QStringLiteral("converterPage"));
    setAcceptDrops(true);
    if (m_config != nullptr) {
        const QString plugins = m_config->getString(QStringLiteral("convert.plugins_dir"));
        if (!plugins.isEmpty()) convert::PluginManager::setRootDir(plugins);
    }
    buildUi();
    connect(convert::CapabilityScanner::instance(), &convert::CapabilityScanner::capabilitiesChanged, this, [this] {
        refreshSettings();
        refreshParticipation();
    });
    m_watcher = new QFutureWatcher<convert::ConversionResult>(this);
    connect(m_watcher, &QFutureWatcher<convert::ConversionResult>::finished, this, &ConverterPage::finishJob);
    loadSettings();
    installDropFilters();
    refreshDropState();
    refreshSendToState();
    setStatus(QStringLiteral("拖入文件后会自动识别类型，再选一个目标就能开始。"));
}

ConverterPage::~ConverterPage() {
    for (const QString& dir : m_tempDirs) {
        if (!dir.isEmpty()) QDir(dir).removeRecursively();
    }
}

void ConverterPage::buildUi() {
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(theme::PAGE_MARGIN, theme::PAGE_MARGIN_TOP, theme::PAGE_MARGIN,
                             theme::PAGE_MARGIN_BOTTOM);
    root->setSpacing(theme::SECTION_GAP);
    root->addWidget(buildHeader());

    auto* scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setStyleSheet(QStringLiteral("QScrollArea{background:transparent;border:none;}"));
    auto* content = new QWidget;
    auto* contentLayout = new QVBoxLayout(content);
    contentLayout->setContentsMargins(0, 0, 0, 0);
    contentLayout->setSpacing(theme::SECTION_GAP);
    contentLayout->addWidget(buildQueuePanel());
    m_settingsPanel = buildSettingsPanel();
    contentLayout->addWidget(m_settingsPanel);
    m_outputPanel = buildOutputPanel();
    contentLayout->addWidget(m_outputPanel);
    contentLayout->addStretch();
    scroll->setWidget(content);
    root->addWidget(scroll, 1);

    connect(m_dropArea, &ConverterDropArea::filesDropped, this, &ConverterPage::addFiles);
    connect(m_dropArea, &ConverterDropArea::browseRequested, this, [this] {
        const QStringList files = QFileDialog::getOpenFileNames(this, QStringLiteral("选择要转换的文件"), QString(),
                                                               convert::FormatRegistry::openFilter());
        if (files.isEmpty()) {
            Toast::notify(this, QStringLiteral("没有选择文件。"), Toast::Info, 1800);
            return;
        }
        addFiles(files);
        Toast::notify(this, QStringLiteral("已选择 %1 个文件。").arg(files.size()), Toast::Success, 2000);
    });
}

QWidget* ConverterPage::buildHeader() {
    return new PageHeader(QStringLiteral("文件转换"),
                          QStringLiteral("丢进文件，自动识别能转成什么，再选一个目标。转换在本机完成，不上传文件。"),
                          QStringLiteral("转换"));
}

QWidget* ConverterPage::buildQueuePanel() {
    const theme::Palette& p = theme::palette();
    auto* card = new QFrame;
    styleCard(card);
    auto* layout = new QVBoxLayout(card);
    layout->setContentsMargins(18, 16, 18, 16);
    layout->setSpacing(12);

    auto* head = new QHBoxLayout;
    auto* title = new QLabel(QStringLiteral("待转换文件"));
    title->setStyleSheet(theme::sectionStyle());
    head->addWidget(title);
    head->addStretch();
    auto* pluginButton = new QPushButton(QStringLiteral("插件中心"));
    pluginButton->setToolTip(QStringLiteral("查看 FFmpeg、Windows tar、qpdf、LibreOffice 等引擎的状态，按需安装。"));
    connect(pluginButton, &QPushButton::clicked, this, [this] { openPluginCenter(); });
    head->addWidget(pluginButton);
    m_clearButton = new QPushButton(QStringLiteral("清空"));
    connect(m_clearButton, &QPushButton::clicked, this, &ConverterPage::clearQueue);
    head->addWidget(m_clearButton);
    layout->addLayout(head);

    m_dropArea = new ConverterDropArea;
    layout->addWidget(m_dropArea);

    m_detectLabel = new QLabel;
    m_detectLabel->setWordWrap(true);
    m_detectLabel->setStyleSheet(QStringLiteral("color:%1;").arg(p.muted.name()));
    layout->addWidget(m_detectLabel);

    m_skippedLabel = new QLabel;
    m_skippedLabel->setWordWrap(true);
    m_skippedLabel->setStyleSheet(QStringLiteral("color:%1;").arg(p.warn.name()));
    m_skippedLabel->setVisible(false);
    layout->addWidget(m_skippedLabel);

    m_table = new QTableWidget;
    m_table->setColumnCount(5);
    m_table->setHorizontalHeaderLabels({QStringLiteral("文件名"), QStringLiteral("类型"), QStringLiteral("大小"),
                                        QStringLiteral("状态"), QStringLiteral("操作")});
    m_table->verticalHeader()->setVisible(false);
    m_table->horizontalHeader()->setHighlightSections(false);
    m_table->horizontalHeader()->setMinimumSectionSize(48);
    m_table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    for (int column = 1; column < 5; ++column) {
        m_table->horizontalHeader()->setSectionResizeMode(column, QHeaderView::Fixed);
    }
    m_table->setColumnWidth(1, 66);
    m_table->setColumnWidth(2, 88);
    m_table->setColumnWidth(3, 116);
    m_table->setColumnWidth(4, 156);
    m_table->setShowGrid(false);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setSelectionMode(QAbstractItemView::SingleSelection);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->setFocusPolicy(Qt::NoFocus);
    m_table->setMinimumHeight(180);
    m_table->setAcceptDrops(true);
    m_table->viewport()->setAcceptDrops(true);
    m_table->setStyleSheet(QStringLiteral("QTableWidget{background:%1;border:1px solid %2;border-radius:10px;"
                                          "gridline-color:%2;color:%3;}"
                                          "QTableWidget::item{padding:6px 8px;border-bottom:1px solid %2;}"
                                          "QTableWidget::item:selected{background:%4;color:%3;}"
                                          "QHeaderView::section{background:%5;color:%6;border:none;"
                                          "border-bottom:1px solid %2;padding:9px 8px;font-weight:600;}")
                               .arg(p.surface.name(), p.border.name(), p.text.name(), p.accentSoft.name(),
                                    p.surfaceAlt.name(), p.muted.name()));
    layout->addWidget(m_table);
    return card;
}

QWidget* ConverterPage::buildSettingsPanel() {
    const theme::Palette& p = theme::palette();
    auto* card = new QFrame;
    styleCard(card);
    auto* layout = new QVBoxLayout(card);
    layout->setContentsMargins(18, 16, 18, 16);
    layout->setSpacing(12);

    auto* head = new QHBoxLayout;
    auto* title = new QLabel(QStringLiteral("转换设置"));
    title->setStyleSheet(theme::sectionStyle());
    head->addWidget(title);
    head->addStretch();
    auto* hint = new QLabel(QStringLiteral("只显示和当前目标有关的设置"));
    hint->setStyleSheet(QStringLiteral("color:%1;font-size:11px;").arg(p.muted.name()));
    head->addWidget(hint);
    layout->addLayout(head);

    m_targetCombo = new QComboBox;
    m_targetCombo->setMinimumWidth(280);
    m_targetCombo->setMinimumHeight(theme::BTN_MIN_HEIGHT);
    m_targetHint = new QLabel(QStringLiteral("自动推荐，可改"));
    m_targetHint->setStyleSheet(QStringLiteral("color:%1;font-size:11px;").arg(p.muted.name()));
    auto* targetRow = new QWidget;
    auto* targetLayout = new QHBoxLayout(targetRow);
    targetLayout->setContentsMargins(0, 0, 0, 0);
    targetLayout->setSpacing(10);
    auto* targetLabel = new QLabel(QStringLiteral("转换目标"));
    targetLabel->setFixedWidth(84);
    targetLabel->setStyleSheet(QStringLiteral("color:%1;").arg(p.muted.name()));
    targetLayout->addWidget(targetLabel);
    targetLayout->addWidget(m_targetCombo, 1);
    targetLayout->addWidget(m_targetHint);
    layout->addWidget(targetRow);

    m_presetRow = new QWidget;
    auto* presetLayout = new QHBoxLayout(m_presetRow);
    presetLayout->setContentsMargins(0, 0, 0, 0);
    presetLayout->setSpacing(10);
    auto* presetLabel = new QLabel(QStringLiteral("预设"));
    presetLabel->setFixedWidth(84);
    presetLabel->setStyleSheet(QStringLiteral("color:%1;").arg(p.muted.name()));
    m_presetCombo = new QComboBox;
    m_presetCombo->setMinimumWidth(200);
    m_presetCombo->setMinimumHeight(theme::BTN_HEIGHT_MD);
    m_presetExample = new QLabel;
    m_presetExample->setStyleSheet(QStringLiteral("color:%1;font-size:11px;").arg(p.muted.name()));
    m_presetExample->setWordWrap(false);
    presetLayout->addWidget(presetLabel);
    presetLayout->addWidget(m_presetCombo);
    presetLayout->addWidget(m_presetExample, 1);
    layout->addWidget(m_presetRow);
    connect(m_presetCombo, &QComboBox::currentIndexChanged, this, [this](int) {
        if (m_loading) return;
        const QString id = m_presetCombo->currentData().toString();
        if (id.isEmpty()) return;
        applyPreset(id);
    });

    m_participationLabel = new QLabel(QStringLiteral("先放入文件，这里会自动列出可用的目标。"));
    m_participationLabel->setWordWrap(true);
    m_participationLabel->setStyleSheet(QStringLiteral("color:%1;").arg(p.text.name()));
    layout->addWidget(m_participationLabel);

    auto* separator = new QFrame;
    separator->setFrameShape(QFrame::HLine);
    separator->setStyleSheet(QStringLiteral("color:%1;background:%1;max-height:1px;").arg(p.border.name()));
    layout->addWidget(separator);

    m_imageGroup = new QWidget;
    auto* imageLayout = new QVBoxLayout(m_imageGroup);
    imageLayout->setContentsMargins(0, 0, 0, 0);
    imageLayout->setSpacing(10);
    auto* qualityRow = new QWidget;
    auto* qualityLayout = new QHBoxLayout(qualityRow);
    qualityLayout->setContentsMargins(0, 0, 0, 0);
    qualityLayout->setSpacing(10);
    auto* qualityLabel = new QLabel(QStringLiteral("质量"));
    qualityLabel->setFixedWidth(84);
    qualityLabel->setStyleSheet(QStringLiteral("color:%1;").arg(p.muted.name()));
    m_qualitySlider = new QSlider(Qt::Horizontal);
    m_qualitySlider->setRange(1, 100);
    m_qualityValue = new QLabel(QStringLiteral("85"));
    m_qualityValue->setFixedWidth(32);
    m_qualityValue->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    qualityLayout->addWidget(qualityLabel);
    qualityLayout->addWidget(m_qualitySlider, 1);
    qualityLayout->addWidget(m_qualityValue);
    imageLayout->addWidget(qualityRow);
    m_sizeCombo = new QComboBox;
    m_sizeCombo->addItem(QStringLiteral("原尺寸"), 0);
    m_sizeCombo->addItem(QStringLiteral("最长边 256 px"), 256);
    m_sizeCombo->addItem(QStringLiteral("最长边 512 px"), 512);
    m_sizeCombo->addItem(QStringLiteral("最长边 1024 px"), 1024);
    m_sizeCombo->addItem(QStringLiteral("最长边 1920 px"), 1920);
    m_sizeCombo->addItem(QStringLiteral("最长边 3840 px"), 3840);
    imageLayout->addWidget(labeledRow(QStringLiteral("缩放"), m_sizeCombo));
    m_imageTargetRow = new QWidget;
    auto* imageTargetLayout = new QHBoxLayout(m_imageTargetRow);
    imageTargetLayout->setContentsMargins(94, 0, 0, 0);
    imageTargetLayout->setSpacing(8);
    m_imageTargetBox = new QCheckBox(QStringLiteral("压到指定大小"));
    m_imageTargetSpin = new QSpinBox;
    m_imageTargetSpin->setRange(10, 10240);
    m_imageTargetSpin->setValue(200);
    m_imageTargetSpin->setFixedWidth(92);
    m_imageTargetUnit = new QComboBox;
    m_imageTargetUnit->addItem(QStringLiteral("KB"), 1024LL);
    m_imageTargetUnit->addItem(QStringLiteral("MB"), 1024LL * 1024LL);
    m_imageTargetUnit->setFixedWidth(72);
    m_imageTargetSpin->setEnabled(false);
    m_imageTargetUnit->setEnabled(false);
    imageTargetLayout->addWidget(m_imageTargetBox);
    imageTargetLayout->addWidget(m_imageTargetSpin);
    imageTargetLayout->addWidget(m_imageTargetUnit);
    imageTargetLayout->addStretch();
    imageLayout->addWidget(m_imageTargetRow);
    m_imageTargetHint = new QLabel;
    m_imageTargetHint->setWordWrap(true);
    m_imageTargetHint->setContentsMargins(94, 0, 0, 0);
    m_imageTargetHint->setStyleSheet(QStringLiteral("color:%1;font-size:11px;").arg(p.muted.name()));
    m_imageTargetHint->setVisible(false);
    imageLayout->addWidget(m_imageTargetHint);
    m_stripBox = new QCheckBox(QStringLiteral("去掉照片里的位置等元数据"));
    m_stripBox->setChecked(true);
    auto* stripRow = new QWidget;
    auto* stripLayout = new QHBoxLayout(stripRow);
    stripLayout->setContentsMargins(94, 0, 0, 0);
    stripLayout->addWidget(m_stripBox);
    imageLayout->addWidget(stripRow);
    m_backgroundCombo = new QComboBox;
    m_backgroundCombo->addItem(QStringLiteral("白色"), QStringLiteral("#FFFFFF"));
    m_backgroundCombo->addItem(QStringLiteral("黑色"), QStringLiteral("#000000"));
    imageLayout->addWidget(labeledRow(QStringLiteral("透明底"), m_backgroundCombo));
    layout->addWidget(m_imageGroup);

    m_videoGroup = new QWidget;
    auto* videoLayout = new QVBoxLayout(m_videoGroup);
    videoLayout->setContentsMargins(0, 0, 0, 0);
    videoLayout->setSpacing(10);
    m_frameIntervalRow = new QWidget;
    auto* intervalLayout = new QHBoxLayout(m_frameIntervalRow);
    intervalLayout->setContentsMargins(0, 0, 0, 0);
    intervalLayout->setSpacing(10);
    auto* intervalLabel = new QLabel(QStringLiteral("取帧间隔"));
    intervalLabel->setFixedWidth(84);
    intervalLabel->setStyleSheet(QStringLiteral("color:%1;").arg(p.muted.name()));
    m_frameIntervalSpin = new QDoubleSpinBox;
    m_frameIntervalSpin->setRange(0.1, 600.0);
    m_frameIntervalSpin->setDecimals(1);
    m_frameIntervalSpin->setSingleStep(0.1);
    m_frameIntervalSpin->setSuffix(QStringLiteral(" 秒"));
    intervalLayout->addWidget(intervalLabel);
    intervalLayout->addWidget(m_frameIntervalSpin);
    intervalLayout->addStretch();
    videoLayout->addWidget(m_frameIntervalRow);
    m_frameLimitRow = new QWidget;
    auto* limitLayout = new QHBoxLayout(m_frameLimitRow);
    limitLayout->setContentsMargins(0, 0, 0, 0);
    limitLayout->setSpacing(10);
    auto* limitLabel = new QLabel(QStringLiteral("最多取帧"));
    limitLabel->setFixedWidth(84);
    limitLabel->setStyleSheet(QStringLiteral("color:%1;").arg(p.muted.name()));
    m_frameLimitSpin = new QSpinBox;
    m_frameLimitSpin->setRange(1, 2000);
    m_frameLimitSpin->setSuffix(QStringLiteral(" 帧"));
    limitLayout->addWidget(limitLabel);
    limitLayout->addWidget(m_frameLimitSpin);
    limitLayout->addStretch();
    videoLayout->addWidget(m_frameLimitRow);
    m_gifFpsRow = new QWidget;
    auto* fpsLayout = new QHBoxLayout(m_gifFpsRow);
    fpsLayout->setContentsMargins(0, 0, 0, 0);
    fpsLayout->setSpacing(10);
    auto* fpsLabel = new QLabel(QStringLiteral("GIF 帧率"));
    fpsLabel->setFixedWidth(84);
    fpsLabel->setStyleSheet(QStringLiteral("color:%1;").arg(p.muted.name()));
    m_gifFpsSpin = new QSpinBox;
    m_gifFpsSpin->setRange(2, 30);
    m_gifFpsSpin->setSuffix(QStringLiteral(" fps"));
    fpsLayout->addWidget(fpsLabel);
    fpsLayout->addWidget(m_gifFpsSpin);
    fpsLayout->addStretch();
    videoLayout->addWidget(m_gifFpsRow);
    m_videoCompressGroup = new QWidget;
    auto* compressLayout = new QVBoxLayout(m_videoCompressGroup);
    compressLayout->setContentsMargins(0, 0, 0, 0);
    compressLayout->setSpacing(8);
    m_videoHeightCombo = new QComboBox;
    m_videoHeightCombo->addItem(QStringLiteral("原画（不缩放）"), 0);
    m_videoHeightCombo->addItem(QStringLiteral("最长边 1080"), 1080);
    m_videoHeightCombo->addItem(QStringLiteral("最长边 720"), 720);
    m_videoHeightCombo->addItem(QStringLiteral("最长边 480"), 480);
    compressLayout->addWidget(labeledRow(QStringLiteral("最长边"), m_videoHeightCombo));
    auto* crfRow = new QWidget;
    auto* crfLayout = new QHBoxLayout(crfRow);
    crfLayout->setContentsMargins(0, 0, 0, 0);
    crfLayout->setSpacing(10);
    auto* crfLabel = new QLabel(QStringLiteral("清晰度"));
    crfLabel->setFixedWidth(84);
    crfLabel->setStyleSheet(QStringLiteral("color:%1;").arg(p.muted.name()));
    m_videoCrfSlider = new QSlider(Qt::Horizontal);
    m_videoCrfSlider->setRange(18, 32);
    m_videoCrfSlider->setValue(23);
    m_videoCrfValue = new QLabel(QStringLiteral("23"));
    m_videoCrfValue->setFixedWidth(42);
    m_videoCrfValue->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    crfLayout->addWidget(crfLabel);
    crfLayout->addWidget(m_videoCrfSlider, 1);
    crfLayout->addWidget(m_videoCrfValue);
    compressLayout->addWidget(crfRow);
    auto* videoTargetRow = new QWidget;
    auto* videoTargetLayout = new QHBoxLayout(videoTargetRow);
    videoTargetLayout->setContentsMargins(94, 0, 0, 0);
    videoTargetLayout->setSpacing(8);
    m_videoTargetBox = new QCheckBox(QStringLiteral("压到指定大小"));
    m_videoTargetSpin = new QSpinBox;
    m_videoTargetSpin->setRange(1, 10240);
    m_videoTargetSpin->setValue(100);
    m_videoTargetSpin->setFixedWidth(92);
    m_videoTargetSpin->setSuffix(QStringLiteral(" MB"));
    m_videoTargetSpin->setEnabled(false);
    videoTargetLayout->addWidget(m_videoTargetBox);
    videoTargetLayout->addWidget(m_videoTargetSpin);
    videoTargetLayout->addStretch();
    compressLayout->addWidget(videoTargetRow);
    m_videoEstimate = new QLabel;
    m_videoEstimate->setWordWrap(true);
    m_videoEstimate->setContentsMargins(94, 0, 0, 0);
    m_videoEstimate->setStyleSheet(QStringLiteral("color:%1;font-size:11px;").arg(p.muted.name()));
    m_videoEstimate->setText(QStringLiteral("CRF 越小越清晰、文件越大；压到指定大小时优先保证体积。"));
    compressLayout->addWidget(m_videoEstimate);
    videoLayout->addWidget(m_videoCompressGroup);
    auto* videoNote = new QLabel(QStringLiteral("每个视频输出到同名子文件夹，帧图从 001 开始；只处理第一条音轨，不保留字幕。"));
    videoNote->setWordWrap(true);
    videoNote->setStyleSheet(QStringLiteral("color:%1;font-size:11px;").arg(p.muted.name()));
    videoLayout->addWidget(videoNote);
    layout->addWidget(m_videoGroup);

    m_audioGroup = new QWidget;
    auto* audioLayout = new QVBoxLayout(m_audioGroup);
    audioLayout->setContentsMargins(0, 0, 0, 0);
    auto* audioNote = new QLabel(QStringLiteral("音频按所选格式重新编码，默认 192 kbps。视频也可以只提取声音。"));
    audioNote->setWordWrap(true);
    audioNote->setStyleSheet(QStringLiteral("color:%1;").arg(p.muted.name()));
    audioLayout->addWidget(audioNote);
    layout->addWidget(m_audioGroup);

    m_pdfGroup = new QWidget;
    auto* pdfLayout = new QVBoxLayout(m_pdfGroup);
    pdfLayout->setContentsMargins(0, 0, 0, 0);
    pdfLayout->setSpacing(8);
    auto* pdfNote = new QLabel(QStringLiteral("图片每张一页、页面跟随图片比例，不裁切；Word/Excel/PPT/TXT/MD 会先转成 PDF，再按队列顺序合并成一个文件。放不进去的文件会提前标灰。"));
    pdfNote->setWordWrap(true);
    pdfNote->setStyleSheet(QStringLiteral("color:%1;").arg(p.text.name()));
    pdfLayout->addWidget(pdfNote);
    m_officeNote = new QWidget;
    auto* officeLayout = new QHBoxLayout(m_officeNote);
    officeLayout->setContentsMargins(0, 0, 0, 0);
    officeLayout->setSpacing(10);
    auto* officeText = new QLabel;
    officeText->setObjectName(QStringLiteral("officeNoteText"));
    officeText->setWordWrap(true);
    officeText->setStyleSheet(QStringLiteral("color:%1;font-size:11px;").arg(p.muted.name()));
    officeLayout->addWidget(officeText, 1);
    auto* officeButton = new QPushButton(QStringLiteral("插件中心"));
    connect(officeButton, &QPushButton::clicked, this, [this] { openPluginCenter(QStringLiteral("libreoffice")); });
    officeLayout->addWidget(officeButton);
    pdfLayout->addWidget(m_officeNote);
    layout->addWidget(m_pdfGroup);

    m_pdfSplitGroup = new QWidget;
    auto* splitLayout = new QVBoxLayout(m_pdfSplitGroup);
    splitLayout->setContentsMargins(0, 0, 0, 0);
    splitLayout->setSpacing(8);
    auto* rangeRow = new QWidget;
    auto* rangeLayout = new QHBoxLayout(rangeRow);
    rangeLayout->setContentsMargins(0, 0, 0, 0);
    rangeLayout->setSpacing(10);
    auto* rangeLabel = new QLabel(QStringLiteral("页码"));
    rangeLabel->setFixedWidth(84);
    rangeLabel->setStyleSheet(QStringLiteral("color:%1;").arg(p.muted.name()));
    m_pageRangeEdit = new QLineEdit;
    m_pageRangeEdit->setMinimumWidth(220);
    m_pageRangeEdit->setMinimumHeight(theme::BTN_HEIGHT_MD);
    m_pageRangeEdit->setPlaceholderText(QStringLiteral("留空 = 全部页，比如 1-3,5"));
    m_pageRangeEdit->setToolTip(QStringLiteral("从 1 开始数，支持 1-3,5 这种写法。"));
    rangeLayout->addWidget(rangeLabel);
    rangeLayout->addWidget(m_pageRangeEdit);
    rangeLayout->addStretch();
    splitLayout->addWidget(rangeRow);
    m_pageRangeHint = new QLabel;
    m_pageRangeHint->setWordWrap(true);
    m_pageRangeHint->setContentsMargins(94, 0, 0, 0);
    m_pageRangeHint->setStyleSheet(QStringLiteral("color:%1;font-size:11px;").arg(p.muted.name()));
    splitLayout->addWidget(m_pageRangeHint);
    auto* modeRow = new QWidget;
    auto* modeLayout = new QHBoxLayout(modeRow);
    modeLayout->setContentsMargins(94, 0, 0, 0);
    modeLayout->setSpacing(16);
    m_splitOneFileRadio = new QRadioButton(QStringLiteral("抽成一个 PDF"));
    m_splitEachPageRadio = new QRadioButton(QStringLiteral("每页一个 PDF"));
    m_splitEachPageRadio->setChecked(true);
    modeLayout->addWidget(m_splitOneFileRadio);
    modeLayout->addWidget(m_splitEachPageRadio);
    modeLayout->addStretch();
    splitLayout->addWidget(modeRow);
    m_splitCountLabel = new QLabel;
    m_splitCountLabel->setContentsMargins(94, 0, 0, 0);
    m_splitCountLabel->setStyleSheet(QStringLiteral("color:%1;font-size:11px;").arg(p.muted.name()));
    splitLayout->addWidget(m_splitCountLabel);
    auto* splitNote = new QLabel(QStringLiteral("拆分会重新写一份 PDF，原文件不动。没有 qpdf 时不能拆，开始转换前会提示去插件中心装。"));
    splitNote->setWordWrap(true);
    splitNote->setStyleSheet(QStringLiteral("color:%1;font-size:11px;").arg(p.muted.name()));
    splitLayout->addWidget(splitNote);
    layout->addWidget(m_pdfSplitGroup);

    m_pdfImageGroup = new QWidget;
    auto* imageExportLayout = new QVBoxLayout(m_pdfImageGroup);
    imageExportLayout->setContentsMargins(0, 0, 0, 0);
    imageExportLayout->setSpacing(8);
    m_dpiCombo = new QComboBox;
    m_dpiCombo->addItem(QStringLiteral("150 DPI（屏幕预览）"), 150);
    m_dpiCombo->addItem(QStringLiteral("200 DPI（清晰）"), 200);
    m_dpiCombo->addItem(QStringLiteral("300 DPI（打印）"), 300);
    imageExportLayout->addWidget(labeledRow(QStringLiteral("清晰度"), m_dpiCombo));
    auto* exportNote = new QLabel(QStringLiteral("每一页输出成一张图片，放在输出位置下和源文件同名的子文件夹里（001.png 起，重名自动加 (1)）。"));
    exportNote->setWordWrap(true);
    exportNote->setStyleSheet(QStringLiteral("color:%1;font-size:11px;").arg(p.muted.name()));
    imageExportLayout->addWidget(exportNote);
    layout->addWidget(m_pdfImageGroup);

    m_archiveGroup = new QWidget;
    auto* archiveLayout = new QVBoxLayout(m_archiveGroup);
    archiveLayout->setContentsMargins(0, 0, 0, 0);
    auto* archiveNote = new QLabel(QStringLiteral("解压到输出位置下的同名文件夹；重名自动加 (1)，不会覆盖已有文件。RAR、加密包、分卷包请先用原工具解开。"));
    archiveNote->setWordWrap(true);
    archiveNote->setStyleSheet(QStringLiteral("color:%1;").arg(p.text.name()));
    archiveLayout->addWidget(archiveNote);
    layout->addWidget(m_archiveGroup);

    m_engineLabel = new QLabel;
    m_engineLabel->setWordWrap(true);
    m_engineLabel->setStyleSheet(QStringLiteral("color:%1;font-size:11px;").arg(p.faint.name()));
    layout->addWidget(m_engineLabel);

    connect(m_targetCombo, &QComboBox::currentIndexChanged, this, [this](int) {
        if (m_choosingTarget) return;
        onTargetChanged();
    });
    connect(m_targetCombo, QOverload<int>::of(&QComboBox::activated), this, [this](int) {
        m_targetUserChosen = true;
    });
    connect(m_qualitySlider, &QSlider::valueChanged, this, [this](int value) {
        if (m_qualityValue != nullptr) m_qualityValue->setText(QString::number(value));
        if (!m_loading) saveSettings();
    });
    connect(m_sizeCombo, &QComboBox::currentIndexChanged, this, [this](int) { if (!m_loading) saveSettings(); });
    connect(m_stripBox, &QCheckBox::toggled, this, [this](bool) { if (!m_loading) saveSettings(); });
    connect(m_backgroundCombo, &QComboBox::currentIndexChanged, this, [this](int) { if (!m_loading) saveSettings(); });
    connect(m_frameIntervalSpin, &QDoubleSpinBox::valueChanged, this, [this](double) { if (!m_loading) saveSettings(); });
    connect(m_frameLimitSpin, &QSpinBox::valueChanged, this, [this](int) { if (!m_loading) saveSettings(); });
    connect(m_gifFpsSpin, &QSpinBox::valueChanged, this, [this](int) { if (!m_loading) saveSettings(); });
    connect(m_dpiCombo, &QComboBox::currentIndexChanged, this, [this](int) { if (!m_loading) saveSettings(); });
    connect(m_imageTargetBox, &QCheckBox::toggled, this, [this](bool on) {
        if (m_imageTargetSpin != nullptr) m_imageTargetSpin->setEnabled(on);
        if (m_imageTargetUnit != nullptr) m_imageTargetUnit->setEnabled(on);
        if (m_imageTargetHint != nullptr) {
            m_imageTargetHint->setVisible(on);
            if (on) m_imageTargetHint->setText(QStringLiteral("质量会自动往下试，最多再小一点，不会超过你选的最长边。"));
        }
        if (!m_loading) saveSettings();
    });
    connect(m_imageTargetSpin, &QSpinBox::valueChanged, this, [this](int) { if (!m_loading) saveSettings(); });
    connect(m_imageTargetUnit, &QComboBox::currentIndexChanged, this, [this](int) { if (!m_loading) saveSettings(); });
    connect(m_videoHeightCombo, &QComboBox::currentIndexChanged, this, [this](int) { if (!m_loading) saveSettings(); });
    connect(m_videoCrfSlider, &QSlider::valueChanged, this, [this](int value) {
        if (m_videoCrfValue != nullptr) m_videoCrfValue->setText(QString::number(value));
        if (!m_loading) saveSettings();
    });
    connect(m_videoTargetBox, &QCheckBox::toggled, this, [this](bool on) {
        if (m_videoTargetSpin != nullptr) m_videoTargetSpin->setEnabled(on);
        if (m_videoCrfSlider != nullptr) m_videoCrfSlider->setEnabled(!on);
        if (m_videoEstimate != nullptr) {
            m_videoEstimate->setText(on
                                         ? QStringLiteral("会按时长算码率，音频 128 kbps；压得比 5 MB 还小时画面可能糊，但不会拦你。")
                                         : QStringLiteral("CRF 越小越清晰、文件越大；压到指定大小时优先保证体积。"));
        }
        if (!m_loading) saveSettings();
    });
    connect(m_videoTargetSpin, &QSpinBox::valueChanged, this, [this](int) { if (!m_loading) saveSettings(); });
    connect(m_pageRangeEdit, &QLineEdit::editingFinished, this, [this] { validatePageRange(true); });
    connect(m_splitOneFileRadio, &QRadioButton::toggled, this, [this](bool) { validatePageRange(false); });
    connect(m_splitEachPageRadio, &QRadioButton::toggled, this, [this](bool) { validatePageRange(false); });

    applyTargetSettings(QString());
    return card;
}

QWidget* ConverterPage::buildOutputPanel() {
    const theme::Palette& p = theme::palette();
    auto* card = new QFrame;
    styleCard(card);
    auto* layout = new QVBoxLayout(card);
    layout->setContentsMargins(18, 16, 18, 16);
    layout->setSpacing(12);

    auto* title = new QLabel(QStringLiteral("输出"));
    title->setStyleSheet(theme::sectionStyle());
    layout->addWidget(title);

    auto* outputRow = new QHBoxLayout;
    auto* outputTitle = new QLabel(QStringLiteral("输出位置"));
    outputTitle->setFixedWidth(84);
    outputTitle->setStyleSheet(QStringLiteral("color:%1;").arg(p.muted.name()));
    m_outputDirLabel = new QLabel;
    m_outputDirLabel->setStyleSheet(QStringLiteral("color:%1;").arg(p.text.name()));
    m_chooseOutputButton = new QPushButton(QStringLiteral("更改…"));
    m_resetOutputButton = new QPushButton(QStringLiteral("恢复默认"));
    m_openButton = new QPushButton(QStringLiteral("打开文件夹"));
    outputRow->addWidget(outputTitle);
    outputRow->addWidget(m_outputDirLabel, 1);
    outputRow->addWidget(m_chooseOutputButton);
    outputRow->addWidget(m_resetOutputButton);
    outputRow->addWidget(m_openButton);
    layout->addLayout(outputRow);
    connect(m_chooseOutputButton, &QPushButton::clicked, this, &ConverterPage::chooseOutputDir);
    connect(m_resetOutputButton, &QPushButton::clicked, this, &ConverterPage::resetOutputDir);
    connect(m_openButton, &QPushButton::clicked, this, &ConverterPage::openOutputFolder);

    m_nameTemplateRow = new QWidget;
    auto* nameLayout = new QHBoxLayout(m_nameTemplateRow);
    nameLayout->setContentsMargins(0, 0, 0, 0);
    nameLayout->setSpacing(10);
    auto* nameLabel = new QLabel(QStringLiteral("命名模板"));
    nameLabel->setFixedWidth(84);
    nameLabel->setStyleSheet(QStringLiteral("color:%1;").arg(p.muted.name()));
    m_nameTemplateEdit = new QLineEdit;
    m_nameTemplateEdit->setPlaceholderText(QStringLiteral("{name}"));
    m_nameTemplateEdit->setMinimumWidth(240);
    m_nameTemplateEdit->setMinimumHeight(theme::BTN_HEIGHT_MD);
    m_nameTemplateEdit->setToolTip(QStringLiteral("可用：{name} 原文件名、{target} 目标格式、{date} 日期、{index} 序号。"));
    auto* nameReset = new QPushButton(QStringLiteral("恢复默认"));
    nameLayout->addWidget(nameLabel);
    nameLayout->addWidget(m_nameTemplateEdit, 1);
    nameLayout->addWidget(nameReset);
    layout->addWidget(m_nameTemplateRow);

    m_namePreview = new QLabel;
    m_namePreview->setStyleSheet(QStringLiteral("color:%1;font-size:11px;").arg(p.muted.name()));
    m_namePreview->setContentsMargins(94, 0, 0, 0);
    layout->addWidget(m_namePreview);
    connect(m_nameTemplateEdit, &QLineEdit::textChanged, this, [this](const QString& text) {
        if (m_loading || m_config == nullptr) return;
        m_config->set(QStringLiteral("convert.name_template"), text.trimmed());
        m_config->save();
        refreshNamePreview();
    });
    connect(nameReset, &QPushButton::clicked, this, [this] {
        m_nameTemplateEdit->setText(QStringLiteral("{name}"));
    });

    auto* sendToRow = new QHBoxLayout;
    m_sendToHint = new QLabel;
    m_sendToHint->setWordWrap(true);
    m_sendToHint->setStyleSheet(QStringLiteral("color:%1;font-size:11px;").arg(p.muted.name()));
    m_sendToButton = new QPushButton;
    m_sendToButton->setToolTip(QStringLiteral("在资源管理器里右键文件 → 发送到 → 奶娃转换，就能直接预填到队列。"));
    sendToRow->addWidget(m_sendToHint, 1);
    sendToRow->addWidget(m_sendToButton);
    layout->addLayout(sendToRow);
    connect(m_sendToButton, &QPushButton::clicked, this, [this] {
        if (send_to::installed()) {
            removeSendToShortcut();
        } else {
            createSendToShortcut();
        }
    });

    auto* separator = new QFrame;
    separator->setFrameShape(QFrame::HLine);
    separator->setStyleSheet(QStringLiteral("color:%1;background:%1;max-height:1px;").arg(p.border.name()));
    layout->addWidget(separator);

    m_statusLabel = new QLabel;
    m_statusLabel->setWordWrap(true);
    layout->addWidget(m_statusLabel);

    m_startButton = new QPushButton(QStringLiteral("开始转换"));
    m_startButton->setObjectName(QStringLiteral("convertStartButton"));
    m_startButton->setMinimumHeight(theme::BTN_HEIGHT_LG);
    m_startButton->setCursor(Qt::PointingHandCursor);
    m_startButton->setStyleSheet(QStringLiteral("QPushButton{background:%1;color:%2;border:none;border-radius:10px;"
                                                "font-size:14px;font-weight:700;}"
                                                "QPushButton:hover{background:%3;}"
                                                "QPushButton:disabled{background:%4;color:%5;}")
                                     .arg(p.accent.name(), p.bg.name(), p.accentSoft.name(), p.surfaceAlt.name(),
                                          p.faint.name()));
    connect(m_startButton, &QPushButton::clicked, this, &ConverterPage::startBatch);
    layout->addWidget(m_startButton);

    auto* resultRow = new QHBoxLayout;
    m_lastResultLabel = new QLabel;
    m_lastResultLabel->setWordWrap(true);
    m_lastResultLabel->setStyleSheet(QStringLiteral("color:%1;font-size:11px;").arg(p.muted.name()));
    m_viewLastButton = new QPushButton(QStringLiteral("查看上次结果"));
    m_viewLastButton->setVisible(false);
    connect(m_viewLastButton, &QPushButton::clicked, this, [this] { previewOutput(m_lastOutputPath); });
    resultRow->addWidget(m_lastResultLabel, 1);
    resultRow->addWidget(m_viewLastButton);
    layout->addLayout(resultRow);

    refreshOutputDirLabel();
    return card;
}

void ConverterPage::installDropFilters() {
    const QList<QWidget*> children = findChildren<QWidget*>();
    for (QWidget* child : children) {
        if (child == m_dropArea) continue;
        child->installEventFilter(this);
    }
}

void ConverterPage::dragEnterEvent(QDragEnterEvent* event) {
    if (!localFilesFromMime(event->mimeData()).isEmpty()) {
        event->acceptProposedAction();
        return;
    }
    event->ignore();
}

void ConverterPage::dragMoveEvent(QDragMoveEvent* event) {
    if (!localFilesFromMime(event->mimeData()).isEmpty()) {
        event->acceptProposedAction();
        return;
    }
    event->ignore();
}

void ConverterPage::dropEvent(QDropEvent* event) {
    const QStringList files = localFilesFromMime(event->mimeData());
    if (files.isEmpty()) {
        event->ignore();
        return;
    }
    event->acceptProposedAction();
    addFiles(files);
}

void ConverterPage::contextMenuEvent(QContextMenuEvent* event) {
    QMenu menu(this);
    QAction* browse = menu.addAction(QStringLiteral("选择文件…"));
    QAction* plugins = menu.addAction(QStringLiteral("插件中心…"));
    menu.addSeparator();
    QAction* clear = menu.addAction(QStringLiteral("清空队列"));
    clear->setEnabled(!m_items.isEmpty() && !m_batchRunning);
    QAction* chosen = menu.exec(event->globalPos());
    if (chosen == browse) {
        const QStringList files = QFileDialog::getOpenFileNames(this, QStringLiteral("选择要转换的文件"), QString(),
                                                               convert::FormatRegistry::openFilter());
        if (!files.isEmpty()) addFiles(files);
    } else if (chosen == plugins) {
        openPluginCenter();
    } else if (chosen == clear) {
        clearQueue();
    }
}

bool ConverterPage::eventFilter(QObject* watched, QEvent* event) {
    Q_UNUSED(watched);
    if (event->type() == QEvent::DragEnter) {
        auto* drag = static_cast<QDragEnterEvent*>(event);
        if (!localFilesFromMime(drag->mimeData()).isEmpty()) {
            drag->acceptProposedAction();
            return true;
        }
    } else if (event->type() == QEvent::DragMove) {
        auto* move = static_cast<QDragMoveEvent*>(event);
        if (!localFilesFromMime(move->mimeData()).isEmpty()) {
            move->acceptProposedAction();
            return true;
        }
    } else if (event->type() == QEvent::Drop) {
        auto* drop = static_cast<QDropEvent*>(event);
        const QStringList files = localFilesFromMime(drop->mimeData());
        if (!files.isEmpty()) {
            drop->acceptProposedAction();
            addFiles(files);
            return true;
        }
    }
    return QWidget::eventFilter(watched, event);
}

void ConverterPage::addFiles(const QStringList& paths) {
    if (m_batchRunning) {
        setStatus(QStringLiteral("转换进行中，等这一批结束再添加文件。"), true);
        return;
    }
    int added = 0;
    const int oldCount = m_items.size();
    if (oldCount == 0) m_targetUserChosen = false;
    for (const QString& path : paths) {
        const QFileInfo info(path);
        if (!info.exists()) continue;
        if (info.isDir()) {
            QDirIterator it(path, QDir::Files, QDirIterator::Subdirectories);
            int count = 0;
            while (it.hasNext() && count < 500) {
                addPath(it.next());
                ++count;
                ++added;
            }
            continue;
        }
        addPath(path);
        ++added;
    }
    if (added == 0) {
        if (m_items.size() == oldCount) setStatus(QStringLiteral("这些文件已经在队列里，或者读不到。"), true);
        return;
    }
    refreshTargets();
    refreshQueue();
    refreshDropState();
    refreshParticipation();
    setStatus(QStringLiteral("已加入 %1 个文件。").arg(added));
}

void ConverterPage::addPath(const QString& path, const QString& parentId) {
    const QString normalized = QDir::cleanPath(QFileInfo(path).absoluteFilePath());
    for (const Item& existing : m_items) {
        if (existing.parentId == parentId && QDir::cleanPath(existing.path) == normalized) return;
    }
    const QFileInfo info(normalized);
    if (!info.isFile()) return;
    Item item;
    item.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    item.path = normalized;
    item.displayName = info.fileName();
    item.parentId = parentId;
    item.category = convert::FormatRegistry::detectCategory(normalized);
    item.bytes = info.size();
    item.archive = item.category == Category::Archive && convert::ArchiveEngine::supportsInput(normalized);
    m_items.append(item);
    if (parentId.isEmpty() && item.archive) askExpandArchive(item.id);
}

void ConverterPage::askExpandArchive(const QString& id) {
    const Item* item = itemById(id);
    if (item == nullptr) return;
    auto* box = new QMessageBox(this);
    box->setWindowTitle(QStringLiteral("要展开这个压缩包吗？"));
    box->setIcon(QMessageBox::Question);
    box->setText(QStringLiteral("「%1」是个压缩包。要现在展开看看里面是什么类型吗？").arg(item->displayName));
    box->setInformativeText(QStringLiteral("展开的目的是判断里面哪些文件能参与当前目标（比如合并 PDF）。内容会临时解压到系统临时目录，转换结束或清空队列时删除；不展开也可以直接把它整个解压。"));
    auto* expand = box->addButton(QStringLiteral("展开检查"), QMessageBox::AcceptRole);
    box->addButton(QStringLiteral("先不解开"), QMessageBox::RejectRole);
    box->setAttribute(Qt::WA_DeleteOnClose);
    connect(box, &QMessageBox::finished, this, [this, box, expand, id](int) {
        if (box->clickedButton() == expand) expandArchive(id);
    });
    box->open();
}

QString ConverterPage::extractRootFor(const QString& id) const {
    return QDir(QDir(QDir::tempPath()).filePath(QStringLiteral("naiwa-convert"))).filePath(id);
}

void ConverterPage::expandArchive(const QString& id) {
    if (m_batchRunning) return;
    Item* item = itemById(id);
    if (item == nullptr || !item->archive) return;
    const QString root = extractRootFor(id);
    QDir(root).removeRecursively();
    if (!QDir().mkpath(root)) {
        setStatus(QStringLiteral("临时文件夹建不了，暂时不能展开这个压缩包。"), true);
        return;
    }
    QStringList entries;
    QString error;
    if (!convert::ArchiveEngine::listEntries(item->path, &entries, &error)) {
        QMessageBox::warning(this, QStringLiteral("展开失败"), error);
        return;
    }
    if (!convert::ArchiveEngine::extractTo(item->path, root, &error)) {
        QMessageBox::warning(this, QStringLiteral("展开失败"), error);
        QDir(root).removeRecursively();
        return;
    }
    for (int i = m_items.size() - 1; i >= 0; --i) {
        if (m_items.at(i).parentId == id) m_items.removeAt(i);
    }
    int count = 0;
    const int limit = 200;
    for (const QString& entry : entries) {
        if (count >= limit) break;
        if (entry.endsWith(QLatin1Char('/'))) continue;
        const QString path = QDir(root).filePath(entry);
        const QFileInfo info(path);
        if (!info.isFile()) continue;
        Item child;
        child.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
        child.path = QDir::cleanPath(path);
        child.displayName = entry;
        child.parentId = id;
        child.category = convert::FormatRegistry::detectCategory(child.path);
        child.bytes = info.size();
        m_items.append(child);
        ++count;
    }
    item = itemById(id);
    item->expanded = true;
    item->extractDir = root;
    if (!m_tempDirs.contains(root)) m_tempDirs << root;
    refreshTargets();
    refreshQueue();
    refreshDropState();
    refreshParticipation();
    setStatus(count >= limit ? QStringLiteral("压缩包前 %1 个文件已展开，更多的没有列出来。").arg(limit)
                             : QStringLiteral("压缩包已展开，共 %1 个文件。").arg(count));
}

void ConverterPage::collapseArchive(const QString& id) {
    if (m_batchRunning) return;
    Item* item = itemById(id);
    if (item == nullptr) return;
    const QString extractDir = item->extractDir;
    for (int i = m_items.size() - 1; i >= 0; --i) {
        if (m_items.at(i).parentId == id) m_items.removeAt(i);
    }
    item = itemById(id);
    if (item == nullptr) return;
    if (!extractDir.isEmpty()) {
        QDir(extractDir).removeRecursively();
        m_tempDirs.removeAll(extractDir);
        item->extractDir.clear();
    }
    item->expanded = false;
    refreshTargets();
    refreshQueue();
    refreshDropState();
    refreshParticipation();
}

QStringList ConverterPage::targetCandidates() const {
    QStringList targets;
    auto add = [&targets](const QString& target) {
        if (!target.isEmpty() && !targets.contains(target)) targets << target;
    };
    for (const Item& item : m_items) {
        if (!item.parentId.isEmpty()) continue;
        if (item.archive) {
            add(QStringLiteral("extract"));
            if (item.expanded) {
                for (const Item& child : m_items) {
                    if (child.parentId == item.id && (child.category == Category::Image
                                                      || child.category == Category::Document
                                                      || child.category == Category::Pdf)) {
                        add(QStringLiteral("pdf"));
                    }
                }
            }
            continue;
        }
        // PDF 自己不能再“转成 PDF”，但它可以参与“和图片合并成一个 PDF”。
        if (item.category == Category::Pdf) add(QStringLiteral("pdf"));
        const QStringList list = convert::FormatRegistry::targetsForPath(item.path);
        for (const QString& target : list) add(target);
    }
    return targets;
}

QString ConverterPage::recommendedTarget() const {
    bool hasArchive = false;
    bool archiveReady = false;
    bool hasDocument = false;
    bool hasImage = false;
    bool hasPdf = false;
    bool allImages = true;
    int topLevel = 0;
    for (const Item& item : m_items) {
        if (!item.parentId.isEmpty()) continue;
        ++topLevel;
        if (item.archive) {
            hasArchive = true;
            if (item.expanded) archiveReady = true;
            allImages = false;
            continue;
        }
        if (item.category == Category::Document) hasDocument = true;
        if (item.category == Category::Image) hasImage = true;
        if (item.category == Category::Pdf) hasPdf = true;
        if (item.category != Category::Image) allImages = false;
    }
    if (topLevel == 0) return QString();
    if (hasArchive && topLevel == 1 && !archiveReady) return QStringLiteral("extract");
    if (hasDocument) return QStringLiteral("pdf");
    // 图片和 PDF 混在一起时，用户真正要做的是合成一个 PDF，而不是把 PDF 拆成图片。
    if (hasPdf && hasImage) return QStringLiteral("pdf");
    // 压缩包展开后，里面的图片/文档只有合并 PDF 才能一起带走。
    if (hasArchive && archiveReady && (hasImage || hasPdf || hasDocument)) return QStringLiteral("pdf");
    if (allImages) return QStringLiteral("jpg");
    if (hasArchive && topLevel == 1) return QStringLiteral("pdf");
    for (const Item& item : m_items) {
        if (!item.parentId.isEmpty() || item.archive) continue;
        const QString fallback = convert::FormatRegistry::defaultTargetForPath(item.path);
        if (!fallback.isEmpty()) return fallback;
    }
    return targetCandidates().value(0);
}

bool ConverterPage::itemParticipates(const Item& item, const QString& target, QString* reason) const {
    auto setReason = [reason](const QString& text) {
        if (reason != nullptr) *reason = text;
    };
    setReason(QString());
    if (target.isEmpty()) return false;
    if (!item.parentId.isEmpty()) {
        if (target != QStringLiteral("pdf")) {
            setReason(QStringLiteral("压缩包里的文件只在合并 PDF 时参与"));
            return false;
        }
        if (item.category == Category::Image || item.category == Category::Document || item.category == Category::Pdf) {
            return true;
        }
        setReason(QStringLiteral("这个类型不能放进 PDF"));
        return false;
    }
    if (item.archive) {
        if (target == QStringLiteral("extract")) return true;
        if (target == QStringLiteral("pdf")) {
            if (!item.expanded) {
                setReason(QStringLiteral("先展开压缩包才能把里面的内容合并进 PDF"));
                return false;
            }
            for (const Item& child : m_items) {
                if (child.parentId != item.id) continue;
                if (child.category == Category::Image || child.category == Category::Document
                    || child.category == Category::Pdf) {
                    return true;
                }
            }
            setReason(QStringLiteral("压缩包里没有能放进 PDF 的文件"));
            return false;
        }
        setReason(QStringLiteral("压缩包只在解压或合并 PDF 时参与"));
        return false;
    }
    // PDF 不列在 targetsForPath 里（PDF→PDF 没意义），但它是合并 PDF 的来源之一。
    if (target == QStringLiteral("pdf") && item.category == Category::Pdf) return true;
    if (convert::FormatRegistry::targetsForPath(item.path).contains(target)) return true;
    setReason(QStringLiteral("这个类型不能转成 %1").arg(targetDisplayName(target)));
    return false;
}

bool ConverterPage::targetAvailable(const QString& target, int* count) const {
    int total = 0;
    for (const Item& item : m_items) {
        if (!item.parentId.isEmpty()) continue;
        if (itemParticipates(item, target)) ++total;
    }
    if (count != nullptr) *count = total;
    return total > 0;
}

QStringList ConverterPage::participatingPaths() const {
    const QString target = m_targetCombo != nullptr ? m_targetCombo->currentData().toString() : QString();
    QStringList paths;
    if (target.isEmpty()) return paths;
    for (const Item& item : m_items) {
        if (!item.parentId.isEmpty()) continue;
        if (item.archive) {
            if (target == QStringLiteral("extract")) {
                paths << item.path;
            } else if (target == QStringLiteral("pdf") && item.expanded) {
                for (const Item& child : m_items) {
                    if (child.parentId == item.id && itemParticipates(child, target)) paths << child.path;
                }
            }
            continue;
        }
        if (itemParticipates(item, target)) paths << item.path;
    }
    return paths;
}

void ConverterPage::refreshTargets() {
    if (m_targetCombo == nullptr) return;
    const QString previous = m_targetCombo->currentData().toString();
    const QStringList candidates = targetCandidates();
    m_choosingTarget = true;
    {
        const QSignalBlocker blocker(m_targetCombo);
        m_targetCombo->clear();
        if (candidates.isEmpty()) {
            m_targetCombo->addItem(QStringLiteral("先放入文件"), QString());
            m_targetCombo->setEnabled(false);
        } else {
            m_targetCombo->setEnabled(true);
            for (const QString& target : candidates) {
                int count = 0;
                targetAvailable(target, &count);
                if (count <= 0) continue;
                m_targetCombo->addItem(QStringLiteral("%1（%2 个）").arg(targetDisplayName(target)).arg(count), target);
            }
        }
        // 用户没亲手选过目标时，每次都跟着文件重新推荐，压缩包展开后才能自动切到合并 PDF。
        QString wanted = m_targetUserChosen ? previous : recommendedTarget();
        if (!candidates.contains(wanted)) wanted = recommendedTarget();
        int index = m_targetCombo->findData(wanted);
        if (index < 0 && m_targetCombo->count() > 0) index = 0;
        if (index >= 0) m_targetCombo->setCurrentIndex(index);
    }
    m_choosingTarget = false;
    onTargetChanged();
}

void ConverterPage::onTargetChanged() {
    if (m_choosingTarget) return;
    const QString target = m_targetCombo != nullptr ? m_targetCombo->currentData().toString() : QString();
    refreshParticipation();
    refreshSettings();
    refreshQueue();
    refreshButtons();
    Q_UNUSED(target);
}

void ConverterPage::refreshParticipation() {
    if (m_participationLabel == nullptr) return;
    const QString target = m_targetCombo != nullptr ? m_targetCombo->currentData().toString() : QString();
    if (m_items.isEmpty()) {
        m_participationLabel->setText(QStringLiteral("先放入文件，这里会自动列出可用的目标。"));
        m_skippedLabel->setVisible(false);
        return;
    }
    if (target.isEmpty()) {
        m_participationLabel->setText(QStringLiteral("还没有可用的转换目标。"));
        m_skippedLabel->setVisible(false);
        return;
    }
    int count = 0;
    targetAvailable(target, &count);
    QStringList skipped;
    for (const Item& item : m_items) {
        if (!item.parentId.isEmpty()) continue;
        QString reason;
        if (!itemParticipates(item, target, &reason)) {
            skipped << QStringLiteral("%1（%2）").arg(elideMiddle(item.displayName, 220, font()), reason);
        }
    }
    QString text = QStringLiteral("预计 <b>%1</b> 个参与").arg(count);
    if (!skipped.isEmpty()) text += QStringLiteral("，<b>%1</b> 个跳过").arg(skipped.size());
    text += QStringLiteral("。");
    if (target == QStringLiteral("pdf")) text += QStringLiteral(" 参与的文件会按队列顺序合并成一个 PDF。");
    m_participationLabel->setText(text);
    m_skippedLabel->setText(skipped.isEmpty() ? QString()
                                              : QStringLiteral("不能参与当前目标：%1").arg(skipped.join(QStringLiteral("、"))));
    m_skippedLabel->setVisible(!skipped.isEmpty());
}

void ConverterPage::refreshSettings() {
    const QString target = m_targetCombo != nullptr ? m_targetCombo->currentData().toString() : QString();
    applyTargetSettings(target);
    if (m_engineLabel == nullptr) return;
    QStringList parts;
    parts << QStringLiteral("图片：Qt 引擎已就绪");
    parts << (convert::FfmpegEngine::available() ? QStringLiteral("视频/音频：FFmpeg 已就绪")
                                                  : QStringLiteral("视频/音频：缺少 FFmpeg"));
    parts << (convert::ArchiveEngine::available() ? QStringLiteral("压缩包：Windows tar 已就绪")
                                                   : QStringLiteral("压缩包：缺少 tar"));
    parts << (convert::PdfEngine::qpdfAvailable() ? QStringLiteral("PDF 合并：qpdf 无损合并已就绪")
                                                   : QStringLiteral("PDF 合并：没装 qpdf 时按图片合并（文字不可选中）"));
    parts << (convert::OfficeEngine::available()
                  ? QStringLiteral("Office 文档：%1").arg(convert::OfficeEngine::engineName())
                  : QStringLiteral("Office 文档：需要本机 Office/WPS 或 LibreOffice"));
    m_engineLabel->setText(QStringLiteral("引擎：%1").arg(parts.join(QStringLiteral(" · "))));
    if (auto* officeText = m_officeNote != nullptr ? m_officeNote->findChild<QLabel*>(QStringLiteral("officeNoteText"))
                                                    : nullptr) {
        if (convert::OfficeEngine::available()) {
            officeText->setText(QStringLiteral("Office 文档会用 %1 转成 PDF。").arg(convert::OfficeEngine::engineName()));
        } else {
            officeText->setText(QStringLiteral("这台电脑没找到 Office/WPS，也没有 LibreOffice。Word/Excel/PPT 需要先装一个；TXT/MD 不需要。"));
        }
    }
}

void ConverterPage::refreshPresets() {
    if (m_presetRow == nullptr || m_presetCombo == nullptr) return;
    const QString target = m_targetCombo != nullptr ? m_targetCombo->currentData().toString() : QString();
    convert::Category category = convert::Category::Unsupported;
    if (target == QStringLiteral("pdf")) category = convert::Category::Pdf;
    else if (target == QStringLiteral("extract")) category = convert::Category::Archive;
    else if (convert::FormatRegistry::isImageTarget(target)) category = convert::Category::Image;
    else if (convert::FormatRegistry::isFrameTarget(target) || target == QStringLiteral("gif")
             || target == QStringLiteral("mp4") || target == QStringLiteral("webm")
             || target == QStringLiteral("mkv")) category = convert::Category::Video;
    else if (target == QStringLiteral("mp3") || target == QStringLiteral("wav")
             || target == QStringLiteral("m4a") || target == QStringLiteral("flac")
             || target == QStringLiteral("audio-mp3")) category = convert::Category::Audio;

    const QString key = category == convert::Category::Image ? QStringLiteral("image")
                        : category == convert::Category::Video ? QStringLiteral("video")
                        : category == convert::Category::Pdf ? QStringLiteral("pdf")
                        : category == convert::Category::Document ? QStringLiteral("document")
                        : category == convert::Category::Archive ? QStringLiteral("archive")
                        : QString();
    if (key.isEmpty() || m_config == nullptr) {
        m_presetRow->setVisible(false);
        m_presetCategoryKey.clear();
        return;
    }
    m_presetRow->setVisible(true);
    if (key == m_presetCategoryKey) {
        refreshNamePreview();
        return;
    }

    const QVector<convert::Preset> list = convert::presetsFor(category);
    m_loading = true;
    m_presetCombo->clear();
    for (const convert::Preset& preset : list) {
        m_presetCombo->addItem(preset.label, preset.id);
    }
    const QString saved = m_config->getString(QStringLiteral("convert.presets.%1").arg(key),
                                              convert::defaultPresetId(category));
    int index = m_presetCombo->findData(saved);
    if (index < 0) index = 0;
    m_presetCombo->setCurrentIndex(index);
    m_loading = false;
    m_presetCategoryKey = key;
    applyPreset(m_presetCombo->currentData().toString());
    refreshNamePreview();
}

void ConverterPage::applyPreset(const QString& id) {
    if (m_config == nullptr || m_presetCombo == nullptr) return;
    const QString target = m_targetCombo != nullptr ? m_targetCombo->currentData().toString() : QString();
    convert::Category category = convert::Category::Unsupported;
    if (target == QStringLiteral("pdf")) category = convert::Category::Pdf;
    else if (convert::FormatRegistry::isImageTarget(target)) category = convert::Category::Image;
    else if (convert::FormatRegistry::isFrameTarget(target) || target == QStringLiteral("gif")
             || target == QStringLiteral("mp4") || target == QStringLiteral("webm")
             || target == QStringLiteral("mkv")) category = convert::Category::Video;
    const convert::Preset preset = convert::presetById(category, id);
    if (preset.id.isEmpty()) return;

    m_loading = true;
    if (m_qualitySlider != nullptr) {
        m_qualitySlider->setValue(qBound(1, preset.quality, 100));
        if (m_qualityValue != nullptr) m_qualityValue->setText(QString::number(m_qualitySlider->value()));
    }
    if (m_sizeCombo != nullptr) {
        const int index = m_sizeCombo->findData(preset.maxDimension);
        m_sizeCombo->setCurrentIndex(index >= 0 ? index : 0);
    }
    if (m_stripBox != nullptr) m_stripBox->setChecked(preset.stripMetadata);
    if (m_dpiCombo != nullptr) {
        const int index = m_dpiCombo->findData(preset.dpi);
        if (index >= 0) m_dpiCombo->setCurrentIndex(index);
    }
    if (m_videoHeightCombo != nullptr) {
        const int index = m_videoHeightCombo->findData(preset.videoMaxHeight);
        m_videoHeightCombo->setCurrentIndex(index >= 0 ? index : 0);
    }
    if (m_videoCrfSlider != nullptr) {
        m_videoCrfSlider->setValue(qBound(18, preset.videoCrf, 32));
        if (m_videoCrfValue != nullptr) m_videoCrfValue->setText(QString::number(m_videoCrfSlider->value()));
    }
    if (m_videoTargetBox != nullptr) {
        m_videoTargetBox->setChecked(preset.videoTargetBytes > 0);
        if (m_videoTargetSpin != nullptr) {
            m_videoTargetSpin->setValue(preset.videoTargetBytes > 0
                                            ? qMax(1, int(preset.videoTargetBytes / (1024 * 1024)))
                                            : 100);
        }
    }
    if (m_presetExample != nullptr) {
        m_presetExample->setText(preset.qpdfPreferred ? QStringLiteral("合并时优先无损")
                                                      : QStringLiteral("已套用"));
    }
    m_loading = false;
    saveSettings();
}

void ConverterPage::refreshNamePreview() {
    if (m_namePreview == nullptr) return;
    const QString target = m_targetCombo != nullptr ? m_targetCombo->currentData().toString() : QString();
    const QString format = target.isEmpty() ? QStringLiteral("jpg") : target;
    QString base = QStringLiteral("照片");
    int total = 0;
    for (const Item& item : m_items) {
        if (!item.parentId.isEmpty()) continue;
        if (!itemParticipates(item, target)) continue;
        ++total;
        if (base == QStringLiteral("照片")) base = QFileInfo(item.path).completeBaseName();
    }
    if (total == 0) total = 1;
    const QString pattern = m_nameTemplateEdit != nullptr ? m_nameTemplateEdit->text() : QString();
    const QString name = convert::OutputNaming::outputName(pattern, base, format, 1, total);
    const QString ext = convert::OutputNaming::targetExtension(format);
    m_namePreview->setText(QStringLiteral("示例：%1.%2").arg(name, ext.isEmpty() ? QStringLiteral("jpg") : ext));
}

void ConverterPage::applyTargetSettings(const QString& target) {
    if (m_imageGroup == nullptr) return;
    m_imageGroup->setVisible(false);
    m_videoGroup->setVisible(false);
    m_audioGroup->setVisible(false);
    m_pdfGroup->setVisible(false);
    m_pdfImageGroup->setVisible(false);
    m_archiveGroup->setVisible(false);
    if (m_videoCompressGroup != nullptr) m_videoCompressGroup->setVisible(false);
    if (m_pdfSplitGroup != nullptr) m_pdfSplitGroup->setVisible(false);
    refreshPresets();
    if (target.isEmpty()) return;

    const bool imageTarget = convert::FormatRegistry::isImageTarget(target);
    const bool frameTarget = convert::FormatRegistry::isFrameTarget(target);
    const bool archiveTarget = target == QStringLiteral("extract");
    const bool pdfTarget = target == QStringLiteral("pdf");
    const bool splitTarget = target == QStringLiteral("pdf-split");
    bool rasterExport = false;
    if (target == QStringLiteral("png") || target == QStringLiteral("jpg")) {
        for (const Item& item : m_items) {
            if (!item.parentId.isEmpty()) continue;
            if (item.category == Category::Pdf || item.category == Category::Document) rasterExport = true;
        }
    }
    if (rasterExport) {
        m_pdfImageGroup->setVisible(true);
    } else if (imageTarget) {
        m_imageGroup->setVisible(true);
        const bool lossy = target == QStringLiteral("jpg") || target == QStringLiteral("jpeg")
                           || target == QStringLiteral("webp");
        if (m_imageTargetRow != nullptr) {
            m_imageTargetBox->setEnabled(lossy);
            const bool wantSize = lossy && m_imageTargetBox->isChecked();
            m_imageTargetSpin->setEnabled(wantSize);
            m_imageTargetUnit->setEnabled(wantSize);
            m_imageTargetHint->setVisible(!lossy || m_imageTargetBox->isChecked());
            if (!lossy) {
                m_imageTargetHint->setText(QStringLiteral("PNG 是无损格式，压不到指定大小，请选 JPG 或 WebP。"));
            } else if (m_imageTargetBox->isChecked()) {
                m_imageTargetHint->setText(QStringLiteral("质量会自动往下试，最多再小一点，不会超过你选的最长边。"));
            } else {
                m_imageTargetHint->clear();
            }
        }
        if (m_backgroundCombo != nullptr) {
            m_backgroundCombo->setEnabled(target == QStringLiteral("jpg") || target == QStringLiteral("jpeg")
                                          || target == QStringLiteral("bmp"));
        }
    } else if (target == QStringLiteral("gif")) {
        m_videoGroup->setVisible(true);
        if (m_frameIntervalRow != nullptr) m_frameIntervalRow->setVisible(false);
        if (m_frameLimitRow != nullptr) m_frameLimitRow->setVisible(false);
        if (m_gifFpsRow != nullptr) m_gifFpsRow->setVisible(true);
    } else if (frameTarget) {
        m_videoGroup->setVisible(true);
        if (m_frameIntervalRow != nullptr) m_frameIntervalRow->setVisible(true);
        if (m_frameLimitRow != nullptr) m_frameLimitRow->setVisible(true);
        if (m_gifFpsRow != nullptr) m_gifFpsRow->setVisible(false);
    } else if (target == QStringLiteral("mp4") || target == QStringLiteral("webm")
               || target == QStringLiteral("mkv")) {
        m_videoGroup->setVisible(true);
        if (m_videoCompressGroup != nullptr) m_videoCompressGroup->setVisible(true);
        if (m_frameIntervalRow != nullptr) m_frameIntervalRow->setVisible(false);
        if (m_frameLimitRow != nullptr) m_frameLimitRow->setVisible(false);
        if (m_gifFpsRow != nullptr) m_gifFpsRow->setVisible(false);
    } else if (target == QStringLiteral("mp3") || target == QStringLiteral("wav")
               || target == QStringLiteral("m4a") || target == QStringLiteral("flac")
               || target == QStringLiteral("audio-mp3")) {
        m_audioGroup->setVisible(true);
    } else if (pdfTarget) {
        m_pdfGroup->setVisible(true);
    } else if (splitTarget) {
        m_pdfSplitGroup->setVisible(true);
        refreshPdfSplit();
    } else if (archiveTarget) {
        m_archiveGroup->setVisible(true);
    } else if (target == QStringLiteral("png") || target == QStringLiteral("jpg")) {
        m_pdfImageGroup->setVisible(true);
    }
}

void ConverterPage::refreshPdfSplit() {
    if (m_pdfSplitGroup == nullptr) return;
    m_pdfPagePath.clear();
    m_pdfPageCount = 0;
    for (const Item& item : m_items) {
        if (!item.parentId.isEmpty()) continue;
        if (!itemParticipates(item, QStringLiteral("pdf-split"))) continue;
        if (item.category == Category::Pdf) {
            m_pdfPagePath = item.path;
            break;
        }
    }
    if (!m_pdfPagePath.isEmpty()) {
        QString error;
        m_pdfPageCount = convert::PdfRender::pageCount(m_pdfPagePath, &error);
    }
    validatePageRange(false);
}

bool ConverterPage::validatePageRange(bool showError) {
    if (m_pageRangeEdit == nullptr || m_splitCountLabel == nullptr) return true;
    const QString text = m_pageRangeEdit->text().trimmed();
    if (text.isEmpty()) {
        m_pageRangeEdit->setStyleSheet(QString());
        if (m_pageRangeHint != nullptr) {
            m_pageRangeHint->setText(m_pdfPageCount > 0
                                         ? QStringLiteral("留空就是全部 %1 页。").arg(m_pdfPageCount)
                                         : QStringLiteral("留空就是全部页。"));
        }
        m_splitCountLabel->setText(QString());
        return true;
    }
    if (m_pdfPageCount <= 0) {
        m_pageRangeEdit->setStyleSheet(QString());
        if (m_pageRangeHint != nullptr) {
            m_pageRangeHint->setText(QStringLiteral("页数要等开始转换时再确认。"));
        }
        m_splitCountLabel->clear();
        return true;
    }
    QVector<int> pages;
    QString error;
    QString warning;
    if (!convert::PdfEngine::parsePageRanges(text, m_pdfPageCount, &pages, &error, &warning)) {
        if (m_pageRangeHint != nullptr) m_pageRangeHint->setText(error);
        if (showError) {
            m_pageRangeEdit->setStyleSheet(QStringLiteral("QLineEdit{border:1px solid %1;border-radius:8px;}")
                                               .arg(theme::palette().danger.name()));
        }
        m_splitCountLabel->clear();
        return false;
    }
    m_pageRangeEdit->setStyleSheet(QString());
    if (m_pageRangeHint != nullptr) {
        if (!warning.isEmpty()) m_pageRangeHint->setText(warning);
        else m_pageRangeHint->setText(QStringLiteral("这个 PDF 共 %1 页。").arg(m_pdfPageCount));
    }
    const bool one = m_splitOneFileRadio == nullptr || m_splitOneFileRadio->isChecked();
    m_splitCountLabel->setText(one
                                   ? QStringLiteral("会输出 1 个 PDF，共 %1 页。").arg(pages.size())
                                   : QStringLiteral("会输出 %1 个 PDF，每个 1 页。").arg(pages.size()));
    return true;
}

qint64 ConverterPage::currentImageTargetBytes() const {
    if (m_imageTargetBox == nullptr || !m_imageTargetBox->isChecked()) return 0;
    if (m_imageTargetBox->isEnabled() == false) return 0;
    if (m_imageTargetSpin == nullptr || m_imageTargetUnit == nullptr) return 0;
    const qint64 unit = m_imageTargetUnit->currentData().toLongLong();
    return qint64(m_imageTargetSpin->value()) * qMax<qint64>(1, unit);
}

qint64 ConverterPage::currentVideoTargetBytes() const {
    if (m_videoTargetBox == nullptr || !m_videoTargetBox->isChecked()) return 0;
    if (m_videoTargetSpin == nullptr) return 0;
    return qint64(m_videoTargetSpin->value()) * 1024 * 1024;
}

void ConverterPage::refreshQueue() {
    if (m_table == nullptr) return;
    m_table->setRowCount(0);
    const QString target = m_targetCombo != nullptr ? m_targetCombo->currentData().toString() : QString();
    const theme::Palette& p = theme::palette();

    auto addRowFor = [this, target, &p](Item& item, int indent) {
        if (item.status == JobStatus::Pending || item.status == JobStatus::Skipped) {
            if (item.parentId.isEmpty()) {
                QString reason;
                const bool participates = itemParticipates(item, target, &reason);
                item.status = participates ? JobStatus::Pending : JobStatus::Skipped;
                item.skipReason = reason;
            } else {
                QString reason;
                const bool participates = itemParticipates(item, target, &reason);
                item.status = participates ? JobStatus::Pending : JobStatus::Skipped;
                item.skipReason = reason;
            }
        }
        const int row = m_table->rowCount();
        m_table->insertRow(row);
        m_table->setRowHeight(row, 52);
        QString name = item.displayName;
        if (indent > 0) name = QStringLiteral("    └ ") + name;
        auto* nameItem = new QTableWidgetItem(elideMiddle(name, 360, font()));
        nameItem->setData(Qt::UserRole, item.id);
        nameItem->setToolTip(QDir::toNativeSeparators(item.path));
        m_table->setItem(row, 0, nameItem);
        auto* typeItem = new QTableWidgetItem(shortCategory(item.category));
        typeItem->setToolTip(convert::categoryLabel(item.category));
        typeItem->setTextAlignment(Qt::AlignCenter);
        m_table->setItem(row, 1, typeItem);
        auto* sizeItem = new QTableWidgetItem(humanBytes(item.bytes));
        sizeItem->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
        m_table->setItem(row, 2, sizeItem);
        QString statusText = shortStatus(item.status, item.progress);
        if (item.archive && item.parentId.isEmpty() && target == QStringLiteral("pdf")) {
            statusText = item.expanded ? QStringLiteral("已展开") : QStringLiteral("未展开");
        }
        auto* statusItem = new QTableWidgetItem(statusText);
        statusItem->setTextAlignment(Qt::AlignCenter);
        if (!item.error.isEmpty()) statusItem->setToolTip(item.error);
        else if (!item.skipReason.isEmpty()) statusItem->setToolTip(item.skipReason);
        if (item.status == JobStatus::Done) statusItem->setForeground(p.success);
        else if (item.status == JobStatus::Failed) statusItem->setForeground(p.danger);
        else if (item.status == JobStatus::Skipped) statusItem->setForeground(p.faint);
        else if (item.status == JobStatus::Running) statusItem->setForeground(p.accent);
        m_table->setItem(row, 3, statusItem);
        if (indent > 0) {
            nameItem->setForeground(p.muted);
            typeItem->setForeground(p.muted);
            sizeItem->setForeground(p.muted);
        }

        auto* actions = new QWidget;
        auto* actionLayout = new QHBoxLayout(actions);
        actionLayout->setContentsMargins(0, 0, 0, 0);
        actionLayout->setSpacing(6);
        actionLayout->addStretch();
        if (item.status != JobStatus::Running) {
            if (item.parentId.isEmpty() && item.archive) {
                auto* toggle = new QPushButton(item.expanded ? QStringLiteral("收起") : QStringLiteral("展开"));
                toggle->setFixedHeight(theme::BTN_HEIGHT_SM);
                toggle->setMinimumWidth(54);
                const QString id = item.id;
                connect(toggle, &QPushButton::clicked, this, [this, id] {
                    const Item* current = itemById(id);
                    if (current != nullptr && current->expanded) collapseArchive(id);
                    else expandArchive(id);
                });
                actionLayout->addWidget(toggle);
            }
            if (item.status == JobStatus::Failed && !item.error.isEmpty()) {
                auto* detail = new QPushButton(QStringLiteral("详情"));
                detail->setFixedHeight(theme::BTN_HEIGHT_SM);
                detail->setMinimumWidth(54);
                const QString error = item.error;
                connect(detail, &QPushButton::clicked, this, [this, error] {
                    QMessageBox box(QMessageBox::Warning, QStringLiteral("转换失败"), error,
                                    QMessageBox::NoButton, this);
                    box.setTextInteractionFlags(Qt::TextSelectableByMouse);
                    QPushButton* copy = box.addButton(QStringLiteral("复制错误"), QMessageBox::ActionRole);
                    box.addButton(QMessageBox::Ok);
                    box.exec();
                    if (box.clickedButton() == copy) QGuiApplication::clipboard()->setText(error);
                });
                actionLayout->addWidget(detail);
            }
            if (item.hasView) {
                auto* view = new QPushButton(QStringLiteral("查看"));
                view->setFixedHeight(theme::BTN_HEIGHT_SM);
                view->setMinimumWidth(54);
                const QString path = item.viewPath;
                connect(view, &QPushButton::clicked, this, [this, path] { previewOutput(path); });
                actionLayout->addWidget(view);
            }
            auto* remove = new QPushButton(QStringLiteral("移除"));
            remove->setFixedHeight(theme::BTN_HEIGHT_SM);
            remove->setMinimumWidth(54);
            const QString id = item.id;
            connect(remove, &QPushButton::clicked, this, [this, id] {
                QTimer::singleShot(0, this, [this, id] { removeItem(id); });
            });
            actionLayout->addWidget(remove);
        }
        actionLayout->addStretch();
        m_table->setCellWidget(row, 4, actions);
    };

    for (Item& item : m_items) {
        if (!item.parentId.isEmpty()) continue;
        addRowFor(item, 0);
        if (!item.expanded) continue;
        for (Item& child : m_items) {
            if (child.parentId == item.id) addRowFor(child, 1);
        }
    }
    // 表格跟着行数收紧，否则两三个文件也会撑出一大片空白，把设置和输出推下去。
    int queueHeight = 40;
    for (int row = 0; row < m_table->rowCount(); ++row) queueHeight += qMax(52, m_table->rowHeight(row));
    m_table->setFixedHeight(qBound(160, queueHeight, 420));
    refreshDropState();
}

void ConverterPage::refreshDropState() {
    int topLevel = 0;
    int images = 0;
    int videos = 0;
    int audios = 0;
    int documents = 0;
    int pdfs = 0;
    int archives = 0;
    for (const Item& item : m_items) {
        if (!item.parentId.isEmpty()) continue;
        ++topLevel;
        switch (item.category) {
        case Category::Image: ++images; break;
        case Category::Video: ++videos; break;
        case Category::Audio: ++audios; break;
        case Category::Document: ++documents; break;
        case Category::Pdf: ++pdfs; break;
        case Category::Archive: ++archives; break;
        default: break;
        }
    }
    const bool empty = topLevel == 0;
    if (m_dropArea != nullptr) m_dropArea->setCompact(!empty);
    if (m_table != nullptr) m_table->setVisible(!empty);
    if (m_settingsPanel != nullptr) m_settingsPanel->setVisible(!empty);
    if (m_outputPanel != nullptr) m_outputPanel->setVisible(!empty);
    if (m_clearButton != nullptr) m_clearButton->setEnabled(!empty && !m_batchRunning);
    if (m_detectLabel != nullptr) {
        if (empty) {
            m_detectLabel->setVisible(false);
        } else {
            QStringList parts;
            if (images > 0) parts << QStringLiteral("图片 %1").arg(images);
            if (videos > 0) parts << QStringLiteral("视频 %1").arg(videos);
            if (audios > 0) parts << QStringLiteral("音频 %1").arg(audios);
            if (documents > 0) parts << QStringLiteral("文档 %1").arg(documents);
            if (pdfs > 0) parts << QStringLiteral("PDF %1").arg(pdfs);
            if (archives > 0) parts << QStringLiteral("压缩包 %1").arg(archives);
            QString text = QStringLiteral("已识别 %1 个文件：%2。").arg(topLevel).arg(parts.join(QStringLiteral("、")));
            if (archives > 0) text += QStringLiteral(" 压缩包可以点「展开」检查内部类型，能参与的话会一起合并进 PDF。");
            m_detectLabel->setText(text);
            m_detectLabel->setVisible(true);
        }
    }
    refreshButtons();
}

void ConverterPage::refreshButtons() {
    if (m_startButton == nullptr) return;
    const bool running = m_batchRunning;
    if (m_startButton != nullptr) {
        int count = 0;
        const QString target = m_targetCombo != nullptr ? m_targetCombo->currentData().toString() : QString();
        targetAvailable(target, &count);
        m_startButton->setEnabled(!running && count > 0);
        m_startButton->setText(running ? QStringLiteral("转换中…") : QStringLiteral("开始转换"));
    }
    if (m_targetCombo != nullptr) m_targetCombo->setEnabled(!running && m_targetCombo->count() > 0);
    if (m_clearButton != nullptr) m_clearButton->setEnabled(!running && !m_items.isEmpty());
    if (m_chooseOutputButton != nullptr) m_chooseOutputButton->setEnabled(!running);
    if (m_resetOutputButton != nullptr) m_resetOutputButton->setEnabled(!running && !currentOutputDir().isEmpty());
}

void ConverterPage::setStatus(const QString& text, bool error) {
    if (m_statusLabel == nullptr) return;
    m_statusLabel->setText(text);
    m_statusLabel->setStyleSheet(QStringLiteral("color:%1;")
                                     .arg(error ? theme::palette().danger.name() : theme::palette().muted.name()));
}

void ConverterPage::refreshOutputDirLabel() {
    if (m_outputDirLabel == nullptr) return;
    const QString dir = currentOutputDir();
    m_outputDirLabel->setText(elideMiddle(QDir::toNativeSeparators(dir), 420, font()));
    m_outputDirLabel->setToolTip(QDir::toNativeSeparators(dir));
}

QString ConverterPage::defaultOutputDir() const {
    return QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("输出"));
}

QString ConverterPage::currentOutputDir() const {
    const QString configured = m_config != nullptr ? m_config->getString(QStringLiteral("convert.output_dir"))
                                                    : QString();
    return configured.trimmed().isEmpty() ? defaultOutputDir() : configured.trimmed();
}

void ConverterPage::chooseOutputDir() {
    const QString dir = QFileDialog::getExistingDirectory(this, QStringLiteral("选择输出位置"), currentOutputDir());
    if (dir.isEmpty()) return;
    if (m_config != nullptr) {
        m_config->set(QStringLiteral("convert.output_dir"), QDir::cleanPath(dir));
        m_config->save();
    }
    refreshOutputDirLabel();
    refreshButtons();
    setStatus(QStringLiteral("输出位置已改为：%1").arg(QDir::toNativeSeparators(dir)));
}

void ConverterPage::resetOutputDir() {
    if (m_config != nullptr) {
        m_config->set(QStringLiteral("convert.output_dir"), QString());
        m_config->save();
    }
    refreshOutputDirLabel();
    refreshButtons();
    setStatus(QStringLiteral("输出位置已恢复为软件目录下的「输出」文件夹。"));
}

void ConverterPage::openOutputFolder() {
    const QString dir = currentOutputDir();
    QDir().mkpath(dir);
    QDesktopServices::openUrl(QUrl::fromLocalFile(dir));
}

void ConverterPage::refreshSendToState() {
    if (m_sendToButton == nullptr) return;
    if (send_to::installed()) {
        m_sendToButton->setText(QStringLiteral("移除「发送到」"));
        m_sendToHint->setText(QStringLiteral("资源管理器右键文件 → 发送到 → 奶娃转换，会直接预填到这里的队列，不会自动开始。"));
    } else {
        m_sendToButton->setText(QStringLiteral("创建「发送到」快捷方式"));
        m_sendToHint->setText(QStringLiteral("加一个「发送到」快捷方式，以后右键文件就能直接丢进转换队列。"));
    }
}

void ConverterPage::createSendToShortcut() {
    QString error;
    if (!send_to::create(&error)) {
        setStatus(error.isEmpty() ? QStringLiteral("「发送到」快捷方式创建失败。") : error, true);
        return;
    }
    refreshSendToState();
    setStatus(QStringLiteral("已创建「发送到」快捷方式。"));
}

void ConverterPage::removeSendToShortcut() {
    QString error;
    if (!send_to::remove(&error)) {
        setStatus(error.isEmpty() ? QStringLiteral("移除失败。") : error, true);
        return;
    }
    refreshSendToState();
    setStatus(QStringLiteral("已移除「发送到」快捷方式。"));
}

void ConverterPage::removeItem(const QString& id) {
    if (m_batchRunning) return;
    const Item* item = itemById(id);
    if (item == nullptr) return;
    const QString extractDir = item->extractDir;
    item = nullptr;
    for (int i = m_items.size() - 1; i >= 0; --i) {
        if (m_items.at(i).parentId == id) m_items.removeAt(i);
    }
    if (!extractDir.isEmpty()) {
        QDir(extractDir).removeRecursively();
        m_tempDirs.removeAll(extractDir);
    }
    for (int i = m_items.size() - 1; i >= 0; --i) {
        if (m_items.at(i).id == id) m_items.removeAt(i);
    }
    if (m_items.isEmpty()) m_targetUserChosen = false;
    refreshTargets();
    refreshQueue();
    refreshDropState();
    refreshParticipation();
}

void ConverterPage::removeSelected() {
    if (m_table == nullptr || m_batchRunning) return;
    const int row = m_table->currentRow();
    if (row < 0) return;
    const QTableWidgetItem* cell = m_table->item(row, 0);
    if (cell == nullptr) return;
    removeItem(cell->data(Qt::UserRole).toString());
}

void ConverterPage::clearQueue() {
    if (m_batchRunning) {
        setStatus(QStringLiteral("转换进行中，等这一批结束再清空。"), true);
        return;
    }
    if (m_items.isEmpty()) return;
    const QMessageBox::StandardButton answer = QMessageBox::question(
        this, QStringLiteral("清空队列"), QStringLiteral("确定把队列里的 %1 个文件都拿走吗？").arg(m_items.size()));
    if (answer != QMessageBox::Yes) return;
    for (const QString& dir : m_tempDirs) {
        if (!dir.isEmpty()) QDir(dir).removeRecursively();
    }
    m_tempDirs.clear();
    m_items.clear();
    m_targetUserChosen = false;
    m_lastOutputs.clear();
    m_lastOutputPath.clear();
    if (m_lastResultLabel != nullptr) m_lastResultLabel->clear();
    if (m_viewLastButton != nullptr) m_viewLastButton->setVisible(false);
    refreshTargets();
    refreshQueue();
    refreshDropState();
    refreshParticipation();
    setStatus(QStringLiteral("队列已清空。"));
}

ConverterPage::Item* ConverterPage::itemById(const QString& id) {
    for (Item& item : m_items) {
        if (item.id == id) return &item;
    }
    return nullptr;
}

const ConverterPage::Item* ConverterPage::itemById(const QString& id) const {
    for (const Item& item : m_items) {
        if (item.id == id) return &item;
    }
    return nullptr;
}

int ConverterPage::rowOf(const QString& id) const {
    if (m_table == nullptr) return -1;
    for (int row = 0; row < m_table->rowCount(); ++row) {
        const QTableWidgetItem* cell = m_table->item(row, 0);
        if (cell != nullptr && cell->data(Qt::UserRole).toString() == id) return row;
    }
    return -1;
}

void ConverterPage::updateItemRow(const QString& id) {
    const int row = rowOf(id);
    if (row < 0 || m_table == nullptr) return;
    const Item* item = itemById(id);
    if (item == nullptr) return;
    if (auto* status = m_table->item(row, 3)) status->setText(shortStatus(item->status, item->progress));
}

ConversionJob ConverterPage::buildJobForItem(const Item& item, const QString& target,
                                           int index, int total) const {
    ConversionJob job;
    job.id = item.id;
    job.inputPath = item.path;
    job.displayName = item.displayName;
    job.categoryType = item.category;
    job.operation = convert::FormatRegistry::operationForTarget(item.category, target);
    job.options.targetFormat = target;
    job.options.outputDir = currentOutputDir();
    job.options.quality = m_qualitySlider != nullptr ? m_qualitySlider->value() : 85;
    job.options.maxDimension = m_sizeCombo != nullptr ? m_sizeCombo->currentData().toInt() : 0;
    job.options.stripMetadata = m_stripBox == nullptr || m_stripBox->isChecked();
    job.options.backgroundColor = m_backgroundCombo != nullptr ? m_backgroundCombo->currentData().toString()
                                                               : QStringLiteral("#FFFFFF");
    job.options.frameInterval = m_frameIntervalSpin != nullptr ? m_frameIntervalSpin->value() : 1.0;
    job.options.frameLimit = m_frameLimitSpin != nullptr ? m_frameLimitSpin->value() : 30;
    job.options.gifFps = m_gifFpsSpin != nullptr ? m_gifFpsSpin->value() : 10;
    job.options.dpi = m_dpiCombo != nullptr ? m_dpiCombo->currentData().toInt() : 150;

    const QString outputDir = job.options.outputDir;
    const QString extension = convert::FormatRegistry::outputExtension(target);
    const QString nameTemplate = m_nameTemplateEdit != nullptr ? m_nameTemplateEdit->text() : QString();
    job.options.nameTemplate = nameTemplate;
    job.options.targetBytes = currentImageTargetBytes();
    job.options.videoMaxHeight = m_videoHeightCombo != nullptr ? m_videoHeightCombo->currentData().toInt() : 0;
    job.options.videoCrf = m_videoCrfSlider != nullptr ? m_videoCrfSlider->value() : 0;
    job.options.videoTargetBytes = currentVideoTargetBytes();
    const QString baseName = QFileInfo(item.path).completeBaseName();
    if (item.category == Category::Image) {
        job.outputPath = convert::OutputNaming::outputPath(item.path, extension, outputDir,
                                                           nameTemplate, index, total);
    } else if (item.category == Category::Video) {
        if (!extension.isEmpty()) job.outputPath = convert::OutputNaming::outputPath(item.path, extension, outputDir,
                                                                                    nameTemplate, index, total);
    } else if (item.category == Category::Audio) {
        job.outputPath = convert::OutputNaming::outputPath(item.path, extension, outputDir,
                                                           nameTemplate, index, total);
    } else if (item.category == Category::Pdf) {
        if (target == QStringLiteral("pdf-split")) {
            job.operation = convert::Operation::SplitPdf;
            job.options.pdfSplitOneFile = m_splitOneFileRadio == nullptr || m_splitOneFileRadio->isChecked();
            QString rangeError;
            QString pageCountError;
            const int pageCount = convert::PdfRender::pageCount(item.path, &pageCountError);
            if (pageCount > 0) {
                convert::PdfEngine::parsePageRanges(m_pageRangeEdit != nullptr ? m_pageRangeEdit->text() : QString(),
                                                    pageCount, &job.options.pdfPages, &rangeError);
            }
            if (job.options.pdfSplitOneFile) {
                job.outputPath = convert::OutputNaming::outputPath(item.path, QStringLiteral("pdf"), outputDir,
                                                                   nameTemplate, 1, 1);
            }
        } else {
            job.outputPath = convert::OutputNaming::uniquePath(QDir(outputDir).filePath(baseName));
            job.operation = convert::Operation::ExportImages;
        }
    } else if (item.category == Category::Document) {
        if (target == QStringLiteral("pdf")) {
            job.outputPath = convert::OutputNaming::outputPath(item.path, QStringLiteral("pdf"), outputDir,
                                                               nameTemplate, index, total);
            job.operation = convert::Operation::ToPdf;
        } else {
            job.outputPath = convert::OutputNaming::uniquePath(QDir(outputDir).filePath(baseName));
            job.operation = convert::Operation::DocumentToImages;
        }
    } else if (item.category == Category::Archive) {
        job.operation = convert::Operation::ExtractArchive;
    }
    return job;
}

QVector<ConversionJob> ConverterPage::buildJobs(const QString& target) {
    QVector<ConversionJob> jobs;
    m_jobItems.clear();
    const QString outputDir = currentOutputDir();
    if (target == QStringLiteral("pdf")) {
        const QStringList paths = participatingPaths();
        if (paths.isEmpty()) return jobs;
        ConversionJob job;
        job.id = QStringLiteral("group-pdf");
        job.inputPaths = paths;
        job.inputPath = paths.first();
        job.displayName = paths.size() == 1 ? QFileInfo(paths.first()).fileName()
                                            : QStringLiteral("合并 PDF（%1 个文件）").arg(paths.size());
        job.categoryType = Category::Pdf;
        job.operation = convert::Operation::MergePdf;
        job.options.targetFormat = QStringLiteral("pdf");
        job.options.outputDir = outputDir;
        const QString base = paths.size() == 1 ? QFileInfo(paths.first()).completeBaseName()
                                               : QStringLiteral("合并");
        const QString nameTemplate = m_nameTemplateEdit != nullptr ? m_nameTemplateEdit->text() : QString();
        job.outputPath = paths.size() == 1
                             ? convert::OutputNaming::outputPath(paths.first(), QStringLiteral("pdf"), outputDir, nameTemplate, 1, 1)
                             : convert::OutputNaming::outputPathForBase(base, QStringLiteral("pdf"), outputDir, nameTemplate, 1, 1);
        QStringList ids;
        for (const Item& item : m_items) {
            if (!item.parentId.isEmpty()) continue;
            if (itemParticipates(item, target)) ids << item.id;
        }
        m_jobItems.insert(job.id, ids);
        jobs << job;
        return jobs;
    }
    int total = 0;
    for (const Item& item : m_items) {
        if (!item.parentId.isEmpty()) continue;
        if (itemParticipates(item, target)) ++total;
    }
    int index = 0;
    for (const Item& item : m_items) {
        if (!item.parentId.isEmpty()) continue;
        if (!itemParticipates(item, target)) continue;
        ++index;
        ConversionJob job = buildJobForItem(item, target, index, total);
        m_jobItems.insert(job.id, QStringList{ item.id });
        jobs << job;
    }
    return jobs;
}

void ConverterPage::startBatch() {
    if (m_batchRunning) return;
    const auto fail = [this](const QString& message) {
        setStatus(message, true);
        Toast::notify(this, message, Toast::Warning, 3000);
    };
    const QString target = m_targetCombo != nullptr ? m_targetCombo->currentData().toString() : QString();
    if (target.isEmpty()) {
        fail(QStringLiteral("先放入文件，选一个转换目标。"));
        return;
    }
    const QStringList paths = participatingPaths();
    if (paths.isEmpty()) {
        fail(QStringLiteral("当前目标没有能参与的文件。"));
        return;
    }
    if (target == QStringLiteral("pdf-split")) {
        if (!convert::PdfEngine::qpdfAvailable()) {
            fail(QStringLiteral("拆分 PDF 需要 qpdf，先去插件中心装上。"));
            openPluginCenter(QStringLiteral("qpdf"));
            return;
        }
        if (!validatePageRange(true)) {
            fail(QStringLiteral("页码写法不对，先改一下再开始。"));
            return;
        }
    }
    bool needsOffice = false;
    bool allImages = true;
    for (const QString& path : paths) {
        const Category category = convert::FormatRegistry::detectCategory(path);
        if (category == Category::Document && !isTextDocument(path)) needsOffice = true;
        if (category != Category::Image) allImages = false;
    }
    if (needsOffice && !convert::OfficeEngine::available()) {
        fail(QStringLiteral("Word/Excel/PPT 需要本机 Office/WPS 或 LibreOffice，先装一个。"));
        openPluginCenter(QStringLiteral("libreoffice"));
        return;
    }
    if ((convert::FormatRegistry::isFrameTarget(target) || target == QStringLiteral("gif")
         || target == QStringLiteral("mp4") || target == QStringLiteral("webm") || target == QStringLiteral("mkv")
         || target == QStringLiteral("mp3") || target == QStringLiteral("wav") || target == QStringLiteral("m4a")
         || target == QStringLiteral("flac") || target == QStringLiteral("audio-mp3"))
        && !convert::FfmpegEngine::available()) {
        fail(QStringLiteral("音视频转换需要 FFmpeg，先在插件中心装上。"));
        openPluginCenter(QStringLiteral("ffmpeg"));
        return;
    }
    if (target == QStringLiteral("extract") && !convert::ArchiveEngine::available()) {
        fail(QStringLiteral("解压需要系统里的 tar.exe，这个 Windows 版本似乎没有。"));
        return;
    }
    if (target == QStringLiteral("pdf") && !convert::PdfEngine::qpdfAvailable()
        && !convert::PdfRender::available()) {
        fail(QStringLiteral("合并 PDF 需要 qpdf 或系统 PDF 渲染，这台电脑两样都没有，先去插件中心装 qpdf。"));
        openPluginCenter(QStringLiteral("qpdf"));
        return;
    }
    const QString outputDir = currentOutputDir();
    if (!QDir().mkpath(outputDir)) {
        fail(QStringLiteral("输出文件夹建不了：%1。换一个位置试试。").arg(QDir::toNativeSeparators(outputDir)));
        return;
    }
    QVector<ConversionJob> jobs = buildJobs(target);
    if (jobs.isEmpty()) {
        fail(QStringLiteral("没有可以开始的转换。"));
        return;
    }
    m_runQueue = jobs;
    m_batchTotal = 0;
    for (const ConversionJob& job : jobs) m_batchTotal += m_jobItems.value(job.id).size();
    m_batchDone = 0;
    m_batchFailed = 0;
    m_batchRunning = true;
    m_lastOutputs.clear();
    for (QVector<ConversionJob>::iterator it = m_runQueue.begin(); it != m_runQueue.end(); ++it) {
        for (const QString& id : m_jobItems.value(it->id)) {
            if (Item* item = itemById(id)) {
                item->status = JobStatus::Pending;
                item->error.clear();
                item->progress = 0;
            }
        }
    }
    refreshQueue();
    refreshButtons();
    setStatus(QStringLiteral("开始转换 %1 个文件…").arg(m_batchTotal));
    Toast::notify(this, QStringLiteral("开始转换：共 %1 个文件。").arg(m_batchTotal), Toast::Info, 2200);
    launchNext();
}

void ConverterPage::launchNext() {
    if (m_runQueue.isEmpty()) {
        m_batchRunning = false;
        refreshQueue();
        refreshButtons();
        refreshParticipation();
        const QString outputDir = currentOutputDir();
        if (m_batchFailed == 0) {
            setStatus(QStringLiteral("已完成 %1 个，全部成功。输出在：%2")
                          .arg(m_batchDone)
                          .arg(QDir::toNativeSeparators(outputDir)));
        } else {
            setStatus(QStringLiteral("已完成 %1 个，失败 %2 个。输出在：%3")
                          .arg(m_batchDone)
                          .arg(m_batchFailed)
                          .arg(QDir::toNativeSeparators(outputDir)),
                      true);
        }
        Toast::notify(this,
                      m_batchFailed == 0
                          ? QStringLiteral("转换完成：%1 个文件，全部成功。").arg(m_batchDone)
                          : QStringLiteral("转换完成：成功 %1 个，失败 %2 个。").arg(m_batchDone).arg(m_batchFailed),
                      m_batchFailed == 0 ? Toast::Success : Toast::Warning, 2800);
        if (m_lastResultLabel != nullptr && !m_lastOutputPath.isEmpty()) {
            m_lastResultLabel->setText(QStringLiteral("上次结果：%1").arg(QDir::toNativeSeparators(m_lastOutputPath)));
            m_viewLastButton->setVisible(true);
        }
        return;
    }
    const ConversionJob job = m_runQueue.takeFirst();
    m_currentJobId = job.id;
    for (const QString& id : m_jobItems.value(job.id)) {
        if (Item* item = itemById(id)) {
            item->status = JobStatus::Running;
            item->progress = 0;
            item->error.clear();
            // 上一次成功留下的「查看」不能带到这一次失败上。
            item->hasView = false;
            item->viewPath.clear();
        }
    }
    refreshQueue();
    if (m_watcher == nullptr) {
        m_watcher = new QFutureWatcher<convert::ConversionResult>(this);
        connect(m_watcher, &QFutureWatcher<convert::ConversionResult>::finished, this, &ConverterPage::finishJob);
    }
    m_watcher->setFuture(QtConcurrent::run([job] { return runJob(job); }));
}

void ConverterPage::finishJob() {
    if (m_watcher == nullptr) return;
    const ConversionResult result = m_watcher->result();
    const QStringList ids = m_jobItems.value(m_currentJobId);
    for (const QString& id : ids) {
        if (Item* item = itemById(id)) {
            item->status = result.ok ? JobStatus::Done : JobStatus::Failed;
            item->progress = 100;
            item->error = result.errorMessage;
            if (result.ok) {
                item->hasView = true;
                item->viewPath = result.outputPath;
            } else {
                // 失败时要把上一次成功的结果清掉，否则「查看」会打开旧文件。
                item->hasView = false;
                item->viewPath.clear();
            }
        }
    }
    if (result.ok) {
        m_batchDone += ids.size();
        if (!result.outputPath.isEmpty()) {
            m_lastOutputs << result.outputPath;
            m_lastOutputPath = result.outputPath;
        }
    } else {
        m_batchFailed += ids.size();
        if (m_lastResultLabel != nullptr) {
            m_lastResultLabel->setText(QStringLiteral("失败原因：%1").arg(result.errorMessage));
        }
    }
    m_currentJobId.clear();
    refreshQueue();
    launchNext();
}

void ConverterPage::openPluginCenter(const QString& highlightId) {
    PluginCenterDialog dialog(this, m_config, highlightId);
    dialog.onChanged = [this] {
        refreshSettings();
        refreshParticipation();
        refreshButtons();
    };
    dialog.exec();
    refreshSettings();
    refreshButtons();
}

void ConverterPage::previewOutput(const QString& path) {
    if (path.isEmpty()) return;
    const QFileInfo info(path);
    if (info.isDir()) {
        QDesktopServices::openUrl(QUrl::fromLocalFile(info.absoluteFilePath()));
        return;
    }
    if (!info.exists()) {
        setStatus(QStringLiteral("结果文件不在了：%1").arg(QDir::toNativeSeparators(path)), true);
        return;
    }
    PreviewDialog dialog(this, info.absoluteFilePath());
    dialog.exec();
}

void ConverterPage::loadSettings() {
    if (m_config == nullptr) return;
    m_loading = true;
    if (m_qualitySlider != nullptr) {
        const int quality = m_config->getInt(QStringLiteral("convert.image_quality"), 85);
        m_qualitySlider->setValue(qBound(1, quality, 100));
        if (m_qualityValue != nullptr) m_qualityValue->setText(QString::number(m_qualitySlider->value()));
    }
    if (m_sizeCombo != nullptr) {
        const int dimension = m_config->getInt(QStringLiteral("convert.image_max_dimension"), 0);
        const int index = m_sizeCombo->findData(dimension);
        m_sizeCombo->setCurrentIndex(index >= 0 ? index : 0);
    }
    if (m_stripBox != nullptr) m_stripBox->setChecked(m_config->getBool(QStringLiteral("convert.strip_metadata"), true));
    if (m_backgroundCombo != nullptr) {
        const QString color = m_config->getString(QStringLiteral("convert.background"), QStringLiteral("#FFFFFF"));
        const int index = m_backgroundCombo->findData(color);
        m_backgroundCombo->setCurrentIndex(index >= 0 ? index : 0);
    }
    if (m_frameIntervalSpin != nullptr) {
        double interval = 1.0;
        const QJsonValue value = m_config->get(QStringLiteral("convert.frame_interval"));
        if (value.isDouble()) interval = value.toDouble();
        m_frameIntervalSpin->setValue(qBound(0.1, interval, 600.0));
    }
    if (m_frameLimitSpin != nullptr) {
        m_frameLimitSpin->setValue(qBound(1, m_config->getInt(QStringLiteral("convert.frame_limit"), 30), 2000));
    }
    if (m_gifFpsSpin != nullptr) {
        m_gifFpsSpin->setValue(qBound(2, m_config->getInt(QStringLiteral("convert.gif_fps"), 10), 30));
    }
    if (m_dpiCombo != nullptr) {
        const int dpi = m_config->getInt(QStringLiteral("convert.dpi"), 150);
        const int index = m_dpiCombo->findData(dpi);
        m_dpiCombo->setCurrentIndex(index >= 0 ? index : 0);
    }
    if (m_imageTargetBox != nullptr) {
        const qint64 bytes = m_config->getInt(QStringLiteral("convert.image_target_bytes"), 0);
        const QString unit = m_config->getString(QStringLiteral("convert.image_target_unit"), QStringLiteral("KB"));
        const int unitIndex = m_imageTargetUnit != nullptr ? m_imageTargetUnit->findText(unit) : -1;
        if (m_imageTargetUnit != nullptr) m_imageTargetUnit->setCurrentIndex(unitIndex >= 0 ? unitIndex : 0);
        if (bytes > 0 && m_imageTargetSpin != nullptr) {
            const qint64 scale = m_imageTargetUnit != nullptr ? qMax<qint64>(1, m_imageTargetUnit->currentData().toLongLong()) : 1024;
            m_imageTargetSpin->setValue(qBound(1, int(bytes / scale), 10240));
            m_imageTargetBox->setChecked(true);
        }
    }
    if (m_videoHeightCombo != nullptr) {
        const int height = m_config->getInt(QStringLiteral("convert.video_max_height"), 0);
        const int index = m_videoHeightCombo->findData(height);
        m_videoHeightCombo->setCurrentIndex(index >= 0 ? index : 0);
    }
    if (m_videoCrfSlider != nullptr) {
        const int crf = qBound(18, m_config->getInt(QStringLiteral("convert.video_crf"), 23), 32);
        m_videoCrfSlider->setValue(crf);
        if (m_videoCrfValue != nullptr) m_videoCrfValue->setText(QString::number(crf));
    }
    if (m_videoTargetBox != nullptr) {
        const qint64 bytes = m_config->getInt(QStringLiteral("convert.video_target_bytes"), 0);
        if (bytes > 0 && m_videoTargetSpin != nullptr) {
            m_videoTargetSpin->setValue(qBound(1, int(bytes / (1024 * 1024)), 10240));
            m_videoTargetBox->setChecked(true);
        }
    }
    if (m_pageRangeEdit != nullptr) {
        m_pageRangeEdit->setText(m_config->getString(QStringLiteral("convert.pdf_page_range"), QString()));
    }
    if (m_splitOneFileRadio != nullptr && m_splitEachPageRadio != nullptr) {
        const bool one = m_config->getBool(QStringLiteral("convert.pdf_split_one_file"), false);
        m_splitOneFileRadio->setChecked(one);
        m_splitEachPageRadio->setChecked(!one);
    }
    if (m_nameTemplateEdit != nullptr) {
        m_nameTemplateEdit->setText(m_config->getString(QStringLiteral("convert.name_template"),
                                                       QStringLiteral("{name}")));
    }
    m_loading = false;
    refreshNamePreview();
}

void ConverterPage::saveSettings() {
    if (m_config == nullptr || m_loading) return;
    if (m_qualitySlider != nullptr) m_config->set(QStringLiteral("convert.image_quality"), m_qualitySlider->value());
    if (m_sizeCombo != nullptr) {
        m_config->set(QStringLiteral("convert.image_max_dimension"), m_sizeCombo->currentData().toInt());
    }
    if (m_stripBox != nullptr) m_config->set(QStringLiteral("convert.strip_metadata"), m_stripBox->isChecked());
    if (m_backgroundCombo != nullptr) {
        m_config->set(QStringLiteral("convert.background"), m_backgroundCombo->currentData().toString());
    }
    if (m_frameIntervalSpin != nullptr) {
        m_config->set(QStringLiteral("convert.frame_interval"), m_frameIntervalSpin->value());
    }
    if (m_frameLimitSpin != nullptr) m_config->set(QStringLiteral("convert.frame_limit"), m_frameLimitSpin->value());
    if (m_gifFpsSpin != nullptr) m_config->set(QStringLiteral("convert.gif_fps"), m_gifFpsSpin->value());
    if (m_dpiCombo != nullptr) m_config->set(QStringLiteral("convert.dpi"), m_dpiCombo->currentData().toInt());
    if (m_imageTargetBox != nullptr && m_imageTargetSpin != nullptr && m_imageTargetUnit != nullptr) {
        const qint64 unit = qMax<qint64>(1, m_imageTargetUnit->currentData().toLongLong());
        const bool on = m_imageTargetBox->isChecked();
        m_config->set(QStringLiteral("convert.image_target_bytes"), on ? qint64(m_imageTargetSpin->value()) * unit : qint64(0));
        m_config->set(QStringLiteral("convert.image_target_unit"), m_imageTargetUnit->currentText());
    }
    if (m_videoHeightCombo != nullptr) {
        m_config->set(QStringLiteral("convert.video_max_height"), m_videoHeightCombo->currentData().toInt());
    }
    if (m_videoCrfSlider != nullptr) m_config->set(QStringLiteral("convert.video_crf"), m_videoCrfSlider->value());
    if (m_videoTargetBox != nullptr && m_videoTargetSpin != nullptr) {
        m_config->set(QStringLiteral("convert.video_target_bytes"),
                      m_videoTargetBox->isChecked() ? qint64(m_videoTargetSpin->value()) * 1024 * 1024 : qint64(0));
    }
    if (m_pageRangeEdit != nullptr) m_config->set(QStringLiteral("convert.pdf_page_range"), m_pageRangeEdit->text().trimmed());
    if (m_splitOneFileRadio != nullptr) {
        m_config->set(QStringLiteral("convert.pdf_split_one_file"), m_splitOneFileRadio->isChecked());
    }
    if (m_nameTemplateEdit != nullptr) {
        m_config->set(QStringLiteral("convert.name_template"), m_nameTemplateEdit->text().trimmed());
    }
    if (m_presetCombo != nullptr && !m_presetCategoryKey.isEmpty()) {
        const QString presetId = m_presetCombo->currentData().toString();
        if (!presetId.isEmpty()) {
            m_config->set(QStringLiteral("convert.presets.%1").arg(m_presetCategoryKey), presetId);
        }
    }
    m_config->save();
}

void ConverterPage::onShown() {
    refreshSettings();
    refreshOutputDirLabel();
    refreshSendToState();
    refreshParticipation();
    refreshButtons();
}
