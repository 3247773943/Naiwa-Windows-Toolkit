#include "ui/update_dialog.h"
#include "ui/toast.h"

#include "core/config.h"
#include "core/paths.h"
#include "core/theme.h"
#include "core/update_install.h"
#include "core/version.h"

#include <QApplication>
#include <QCheckBox>
#include <QCryptographicHash>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProcess>
#include <QProgressBar>
#include <QPushButton>
#include <QStandardPaths>
#include <QTextBrowser>
#include <QUrl>
#include <QVBoxLayout>

namespace {

QString sizeText(qint64 bytes) {
    if (bytes >= 1024LL * 1024 * 1024) return QStringLiteral("%1 GB").arg(bytes / 1024.0 / 1024.0 / 1024.0, 0, 'f', 2);
    if (bytes >= 1024 * 1024) return QStringLiteral("%1 MB").arg(bytes / 1024.0 / 1024.0, 0, 'f', 1);
    return QStringLiteral("%1 KB").arg(bytes / 1024.0, 0, 'f', 0);
}

}  // namespace

UpdateDialog::UpdateDialog(QWidget* parent, Config* config, const UpdateInfo& info)
    : QDialog(parent), m_config(config), m_info(info) {
    setWindowTitle(QStringLiteral("发现新版本"));
    setModal(false);
    resize(600, 500);

    m_asset = update_install::chooseAsset(m_info, update_install::portableMode());
    const theme::Palette palette = theme::palette();
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(22, 20, 22, 18);
    layout->setSpacing(12);

    auto* title = new QLabel(QStringLiteral("奶娃工作台有新版本"), this);
    title->setStyleSheet(theme::titleStyle());
    layout->addWidget(title);

    auto* version = new QLabel(QStringLiteral("当前 v%1 · 最新 %2")
                                   .arg(QString::fromLatin1(app::VERSION), info.tag),
                               this);
    version->setStyleSheet(QStringLiteral("color:%1;").arg(palette.muted.name()));
    layout->addWidget(version);

    auto* body = new QTextBrowser(this);
    QString text = info.notes.trimmed();
    if (text.isEmpty()) {
        body->setPlainText(QStringLiteral("发布页上写了这个版本的改动，点下面的按钮去看看。"));
    } else {
        text = text.left(1600);
        const QStringList lines = text.split(QLatin1Char('\n'));
        if (!lines.isEmpty() && lines.first().startsWith(QStringLiteral("# "))) {
            text = lines.mid(1).join(QLatin1Char('\n')).trimmed();
        }
        body->setMarkdown(text);
    }
    body->setOpenExternalLinks(false);
    body->setStyleSheet(QStringLiteral("QTextBrowser{background:%1;border:1px solid %2;border-radius:10px;"
                                       "padding:10px;color:%3;}")
                            .arg(palette.surfaceAlt.name(), palette.border.name(), palette.text.name()));
    layout->addWidget(body, 1);

    m_progress = new QProgressBar(this);
    m_progress->setRange(0, 100);
    m_progress->setValue(0);
    m_progress->setTextVisible(false);
    m_progress->setFixedHeight(8);
    m_progress->hide();
    layout->addWidget(m_progress);

    m_status = new QLabel(this);
    m_status->setObjectName(QStringLiteral("Muted"));
    m_status->setWordWrap(true);
    layout->addWidget(m_status);
    if (m_asset != nullptr) {
        setStatus(QStringLiteral("找到 %1（%2）。下载完成后会校验 SHA-256，再启动安装程序。")
                      .arg(m_asset->name, sizeText(m_asset->size)));
    } else if (!m_info.assets.isEmpty()) {
        setStatus(QStringLiteral("这个版本的附件没有提供 SHA-256 校验值，或没有匹配当前安装方式的包，请打开发布页手动下载。"));
    } else {
        setStatus(QStringLiteral("发布页没有可直接下载的附件，请打开发布页看看。"));
    }

    m_skip = new QCheckBox(QStringLiteral("这个版本先不提醒"), this);
    m_skip->setStyleSheet(QStringLiteral("color:%1;").arg(palette.muted.name()));
    layout->addWidget(m_skip);

    auto* buttons = new QHBoxLayout;
    buttons->setSpacing(8);
    m_open = new QPushButton(QStringLiteral("打开发布页"), this);
    m_open->setObjectName(QStringLiteral("Ghost"));
    m_open->setCursor(Qt::PointingHandCursor);
    buttons->addWidget(m_open);
    buttons->addStretch();
    m_later = new QPushButton(QStringLiteral("以后再说"), this);
    m_later->setObjectName(QStringLiteral("Ghost"));
    m_later->setCursor(Qt::PointingHandCursor);
    buttons->addWidget(m_later);
    m_primary = new QPushButton(this);
    m_primary->setObjectName(QStringLiteral("Primary"));
    m_primary->setCursor(Qt::PointingHandCursor);
    m_primary->setText(m_asset == nullptr
                           ? QStringLiteral("打开发布页")
                           : (update_install::portableMode() ? QStringLiteral("下载便携包")
                                                             : QStringLiteral("下载并安装")));
    buttons->addWidget(m_primary);
    layout->addLayout(buttons);

    connect(m_primary, &QPushButton::clicked, this, &UpdateDialog::onPrimary);
    connect(m_open, &QPushButton::clicked, this, &UpdateDialog::openReleasePage);
    connect(m_later, &QPushButton::clicked, this, [this] {
        if (m_downloading) {
            cancelDownload();
        } else {
            reject();
        }
    });

    connect(this, &QDialog::rejected, this, [this] {
        if (m_downloading) cancelDownload();
        if (m_skip != nullptr && m_skip->isChecked() && m_config != nullptr) {
            m_config->set(QStringLiteral("update.skipped_version"), m_info.tag);
            m_config->save();
        }
    });
}

UpdateDialog::~UpdateDialog() {
    if (m_reply != nullptr) {
        m_reply->abort();
        m_reply->deleteLater();
        m_reply = nullptr;
    }
    if (m_file != nullptr) {
        if (m_file->isOpen()) m_file->close();
        delete m_file;
        m_file = nullptr;
    }
    delete m_hash;
    m_hash = nullptr;
    if (m_downloading && !m_downloadedPath.isEmpty()) QFile::remove(m_downloadedPath + QStringLiteral(".part"));
}

void UpdateDialog::onPrimary() {
    if (m_asset == nullptr) {
        Toast::notify(this, QStringLiteral("正在打开发布页…"), Toast::Info, 1800);
        openReleasePage();
        return;
    }
    if (!m_downloadedPath.isEmpty()) {
        Toast::notify(this,
                      update_install::portableMode() ? QStringLiteral("正在打开下载文件夹…")
                                                     : QStringLiteral("准备安装更新…"),
                      Toast::Info, 1800);
        installDownloaded();
        return;
    }
    Toast::notify(this, QStringLiteral("开始下载更新…"), Toast::Info, 1800);
    startDownload();
}

QString UpdateDialog::targetDirectory() const {
    const QString root = QStandardPaths::writableLocation(QStandardPaths::TempLocation);
    return QDir(root).filePath(QStringLiteral("NaiwaWorkbench/update/%1").arg(m_info.tag));
}

QString UpdateDialog::targetFile() const {
    if (m_asset == nullptr) return QString();
    return QDir(targetDirectory()).filePath(QFileInfo(m_asset->name).fileName());
}

void UpdateDialog::startDownload() {
    if (m_asset == nullptr || m_downloading) return;
    const QString target = targetFile();
    if (target.isEmpty()) return;
    if (!QDir().mkpath(targetDirectory())) {
        setStatus(QStringLiteral("临时目录建不出来，请打开发布页手动下载。"));
        return;
    }
    if (QFileInfo::exists(target)) {
        QString error;
        if (update_install::verifyFile(target, *m_asset, &error)) {
            m_downloadedPath = target;
            setStatus(QStringLiteral("上次已经下载好了，校验通过。"));
            m_primary->setText(update_install::portableMode() ? QStringLiteral("打开所在文件夹")
                                                              : QStringLiteral("安装并重启"));
            return;
        }
        QFile::remove(target);
    }
    if (!update_install::allowedUrl(m_asset->url)) {
        setStatus(QStringLiteral("下载地址不是 GitHub 官方地址，已拒绝。"));
        return;
    }

    const QString part = target + QStringLiteral(".part");
    QFile::remove(part);
    m_file = new QFile(part, this);
    if (!m_file->open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        delete m_file;
        m_file = nullptr;
        setStatus(QStringLiteral("临时文件写不出来，请打开发布页手动下载。"));
        return;
    }
    m_hash = new QCryptographicHash(QCryptographicHash::Sha256);
    m_received = 0;
    m_canceled = false;
    m_downloading = true;
    m_progress->setValue(0);
    m_progress->show();
    m_primary->setEnabled(false);
    m_primary->setText(QStringLiteral("正在下载…"));
    m_later->setText(QStringLiteral("取消下载"));
    setStatus(QStringLiteral("正在下载 %1…").arg(m_asset->name));

    if (m_network == nullptr) m_network = new QNetworkAccessManager(this);
    QNetworkRequest request(QUrl(m_asset->url));
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    request.setHeader(QNetworkRequest::UserAgentHeader,
                      QStringLiteral("NaiwaWorkbench/%1").arg(QString::fromLatin1(app::VERSION)));
    m_reply = m_network->get(request);

    connect(m_reply, &QNetworkReply::readyRead, this, [this] {
        if (m_reply == nullptr || m_file == nullptr || m_hash == nullptr) return;
        const QByteArray chunk = m_reply->readAll();
        if (chunk.isEmpty()) return;
        m_file->write(chunk);
        m_hash->addData(chunk);
        m_received += chunk.size();
    });
    connect(m_reply, &QNetworkReply::downloadProgress, this, [this](qint64 received, qint64 total) {
        if (total > 0) {
            m_progress->setValue(static_cast<int>(qMin<qint64>(100, received * 100 / total)));
        } else if (m_asset != nullptr && m_asset->size > 0) {
            m_progress->setValue(static_cast<int>(qMin<qint64>(100, received * 100 / m_asset->size)));
        }
    });
    connect(m_reply, &QNetworkReply::finished, this, &UpdateDialog::finishDownload);
}

void UpdateDialog::cancelDownload() {
    if (!m_downloading || m_reply == nullptr) return;
    m_canceled = true;
    m_primary->setEnabled(false);
    m_later->setEnabled(false);
    setStatus(QStringLiteral("正在取消下载…"));
    m_reply->abort();
}

void UpdateDialog::finishDownload() {
    if (m_reply == nullptr) return;
    const QNetworkReply::NetworkError error = m_reply->error();
    const QString errorText = m_reply->errorString();
    const QString finalUrl = m_reply->url().toString();
    m_reply->deleteLater();
    m_reply = nullptr;
    if (m_file != nullptr) {
        m_file->close();
        delete m_file;
        m_file = nullptr;
    }
    delete m_hash;
    m_hash = nullptr;
    m_downloading = false;
    m_progress->hide();
    m_later->setText(QStringLiteral("以后再说"));
    m_later->setEnabled(true);
    m_primary->setEnabled(true);

    const QString target = targetFile();
    const QString part = target + QStringLiteral(".part");
    if (m_canceled || error == QNetworkReply::OperationCanceledError) {
        QFile::remove(part);
        setStatus(QStringLiteral("已取消下载。"));
        m_primary->setText(QStringLiteral("重新下载"));
        return;
    }
    if (error != QNetworkReply::NoError || !update_install::allowedUrl(finalUrl)) {
        QFile::remove(part);
        setStatus(QStringLiteral("下载失败：%1").arg(errorText));
        m_primary->setText(QStringLiteral("重新下载"));
        return;
    }
    QString verifyError;
    if (!update_install::verifyFile(part, *m_asset, &verifyError)) {
        QFile::remove(part);
        setStatus(QStringLiteral("下载文件校验失败（%1），请重试或打开发布页。").arg(verifyError));
        m_primary->setText(QStringLiteral("重新下载"));
        return;
    }
    QFile::remove(target);
    if (!QFile::rename(part, target)) {
        QFile::remove(part);
        setStatus(QStringLiteral("下载完成，但临时文件改名失败，请打开发布页手动下载。"));
        m_primary->setText(QStringLiteral("重新下载"));
        return;
    }
    m_downloadedPath = target;
    m_progress->setValue(100);
    setStatus(update_install::portableMode()
                  ? QStringLiteral("便携包下载完成并通过校验。点下面的按钮打开所在文件夹。")
                  : QStringLiteral("安装包下载完成并通过校验。点下面的按钮开始安装。"));
    m_primary->setText(update_install::portableMode() ? QStringLiteral("打开所在文件夹")
                                                      : QStringLiteral("安装并重启"));
}

void UpdateDialog::installDownloaded() {
    if (m_downloadedPath.isEmpty()) return;
    if (update_install::portableMode()) {
        QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(m_downloadedPath).absolutePath()));
        QMessageBox::information(this, QStringLiteral("便携包已下载"),
                                 QStringLiteral("关闭奶娃工作台后，把压缩包里的文件解压覆盖到当前目录即可。\n\n"
                                                "不要删掉同目录的 portable.flag。"));
        setStatus(QStringLiteral("已打开下载所在文件夹。"));
        return;
    }
    const auto answer = QMessageBox::question(
        this, QStringLiteral("安装更新"),
        QStringLiteral("安装会关闭工作台，安装完成后需要手动打开。继续？"),
        QMessageBox::Yes | QMessageBox::No, QMessageBox::Yes);
    if (answer != QMessageBox::Yes) return;

    QString error;
    const QString logFile = QDir(paths::logDir()).filePath(QStringLiteral("update.log"));
    const QString script = update_install::writeInstallScript(m_downloadedPath, logFile, &error);
    if (script.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("安装失败"), error);
        return;
    }
    if (m_config != nullptr) {
        m_config->set(QStringLiteral("update.pending_version"), m_info.tag);
        m_config->save();
    }
    if (!QProcess::startDetached(QStringLiteral("cmd.exe"), QStringList{"/c", script})) {
        QMessageBox::warning(this, QStringLiteral("安装失败"),
                             QStringLiteral("安装脚本没启动起来。安装包还在：\n%1")
                                 .arg(QDir::toNativeSeparators(m_downloadedPath)));
        return;
    }
    QApplication::quit();
}

void UpdateDialog::openReleasePage() {
    QDesktopServices::openUrl(QUrl(m_info.url));
    accept();
}

void UpdateDialog::setStatus(const QString& text) {
    if (m_status != nullptr) m_status->setText(text);
}
