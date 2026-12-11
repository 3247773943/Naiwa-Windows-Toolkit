// 备忘：下载完成先问“现在安装吗”，默认稍后；用户关窗只当作取消下载，不偷偷安装。
#include "ui/update_dialog.h"

#include "core/config.h"
#include "core/paths.h"
#include "core/version.h"
#include "ui/theme.h"

#include <QApplication>
#include <QCheckBox>
#include <QCloseEvent>
#include <QDesktopServices>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPointer>
#include <QProgressBar>
#include <QPushButton>
#include <QRegularExpression>
#include <QTextEdit>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>
#include <QtConcurrent>

namespace {

QString latestDisplay(const QString& latest) {
    QString text = latest.trimmed();
    while (text.startsWith(QLatin1Char('v')) || text.startsWith(QLatin1Char('V'))) text.remove(0, 1);
    return text;
}

QString expectedSha256FromNotes(const QString& notes) {
    static const QRegularExpression re(QStringLiteral("(?i)sha256\\s*[:：]\\s*([0-9a-f]{64})"));
    const auto match = re.match(notes);
    return match.hasMatch() ? match.captured(1) : QString();
}

}  // namespace

UpdateDialog::UpdateDialog(Config* config, const updater::UpdateInfo& info, QWidget* parent)
    : QDialog(parent), m_config(config), m_info(info) {
    setWindowTitle(QStringLiteral("发现新版本"));
    setMinimumWidth(620);
    resize(680, 520);
    setStyleSheet(theme::style("background: {bg};"));
    setAttribute(Qt::WA_DeleteOnClose, true);
    buildUi();
}

void UpdateDialog::buildUi() {
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(20, 16, 20, 14);
    root->setSpacing(10);

    auto* title = new QLabel(QStringLiteral("发现新版本"), this);
    title->setStyleSheet(theme::titleStyle());
    root->addWidget(title);
    m_subtitle = new QLabel(QStringLiteral("%1 v%2 有新版本：v%3 → v%4")
                                .arg(app::APP_NAME, QString::fromLatin1(app::VERSION),
                                     QString::fromLatin1(app::VERSION), latestDisplay(m_info.latest)), this);
    m_subtitle->setWordWrap(true);
    m_subtitle->setStyleSheet(theme::subtitleStyle());
    root->addWidget(m_subtitle);

    m_notes = new QTextEdit(this);
    m_notes->setReadOnly(true);
    m_notes->setPlainText(m_info.notes.isEmpty() ? QStringLiteral("这个版本没有附带更新说明。") : m_info.notes);
    m_notes->setFixedHeight(168);
    m_notes->setStyleSheet(theme::style("background: {alt}; border: 1px solid {border}; border-radius: 6px;"));
    root->addWidget(m_notes);

    m_note = new QLabel(this);
    m_note->setWordWrap(true);
    m_note->setStyleSheet(theme::style("color: {muted}; font-size: 11px;"));
    m_note->setText(QStringLiteral("下载后会覆盖安装到原来的目录，设置、剪贴板历史、日志都会保留。"));
    root->addWidget(m_note);

    m_progress = new QProgressBar(this);
    m_progress->setRange(0, 0);
    m_progress->setTextVisible(true);
    m_progress->setFormat(QStringLiteral("准备下载…"));
    m_progress->setFixedHeight(18);
    m_progress->setVisible(false);
    const theme::Palette& palette = theme::palette();
    m_progress->setStyleSheet(QStringLiteral(
        "QProgressBar { background: %1; border: 1px solid %2; border-radius: 9px; "
        "text-align: center; font-size: 11px; color: %3; }"
        "QProgressBar::chunk { border-radius: 9px; "
        "background: qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 %4, stop:1 %5); }")
        .arg(palette.alt.name(), palette.border.name(), palette.text.name(),
             palette.accent.name(), palette.success.name()));
    root->addWidget(m_progress);

    m_status = new QLabel(QString(), this);
    m_status->setWordWrap(true);
    m_status->setStyleSheet(theme::style("color: {muted}; font-size: 12px;"));
    m_status->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    root->addWidget(m_status);

    m_skip = new QCheckBox(QStringLiteral("下次不再提示 v%1 这个版本（出现更新版本时仍会提醒）")
                               .arg(latestDisplay(m_info.latest)), this);
    root->addWidget(m_skip);

    auto* row = new QHBoxLayout();
    m_pageButton = new QPushButton(QStringLiteral("打开发行版页面"), this);
    m_pageButton->setMinimumHeight(theme::BTN_MIN_HEIGHT);
    m_laterButton = new QPushButton(QStringLiteral("以后再说"), this);
    m_laterButton->setMinimumHeight(theme::BTN_MIN_HEIGHT);
    m_updateButton = new QPushButton(QStringLiteral("立即更新"), this);
    m_updateButton->setMinimumHeight(theme::BTN_MIN_HEIGHT);
    m_updateButton->setDefault(true);
    row->addWidget(m_pageButton);
    row->addStretch(1);
    row->addWidget(m_laterButton);
    row->addWidget(m_updateButton);
    root->addLayout(row);

    connect(m_updateButton, &QPushButton::clicked, this, [this] {
        if (m_downloading) {
            if (m_cancel) m_cancel->store(true);
            m_updateButton->setEnabled(false);
            setStatus(QStringLiteral("正在取消下载…"));
            return;
        }
        if (!m_installer.isEmpty()) {
            installNow();
            return;
        }
        if (m_info.assetUrl.trimmed().isEmpty()) {
            openPage();
            return;
        }
        startDownload();
    });
    connect(m_laterButton, &QPushButton::clicked, this, [this] {
        applySkip();
        reject();
    });
    connect(m_pageButton, &QPushButton::clicked, this, &UpdateDialog::openPage);
    refreshButtonState();
    if (m_info.assetUrl.trimmed().isEmpty()) {
        m_note->setText(QStringLiteral("这个版本没有附带 .exe 安装包，请到发行版页面手动下载。"));
        m_note->setStyleSheet(theme::style("color: {warnText}; font-size: 11px;"));
    }
}

void UpdateDialog::refreshButtonState() {
    if (m_downloading) {
        m_updateButton->setText(QStringLiteral("取消下载"));
        m_updateButton->setEnabled(true);
        m_laterButton->setEnabled(false);
    } else if (!m_installer.isEmpty()) {
        m_updateButton->setText(QStringLiteral("立即安装"));
        m_updateButton->setEnabled(true);
        m_laterButton->setEnabled(true);
    } else if (m_info.assetUrl.trimmed().isEmpty()) {
        m_updateButton->setText(QStringLiteral("打开发行版页面"));
        m_updateButton->setEnabled(true);
        m_laterButton->setEnabled(true);
    } else {
        m_updateButton->setText(QStringLiteral("立即更新"));
        m_updateButton->setEnabled(true);
        m_laterButton->setEnabled(true);
    }
}

void UpdateDialog::startDownload() {
    m_cancel = std::make_shared<std::atomic_bool>(false);
    m_downloading = true;
    m_progress->setVisible(true);
    m_progress->setRange(0, 0);
    m_progress->setFormat(QStringLiteral("准备下载…"));
    m_status->setText(QStringLiteral("正在连接 Gitee 下载安装包…"));
    m_status->setStyleSheet(theme::style("color: {muted}; font-size: 12px;"));
    refreshButtonState();

    const QString url = m_info.assetUrl;
    const QString dir = paths::cacheDir() + QStringLiteral("/updates");
    const QString expected = expectedSha256FromNotes(m_info.notes);
    QPointer<UpdateDialog> guard(this);
    m_downloadWatcher = new QFutureWatcher<QString>(this);
    connect(m_downloadWatcher, &QFutureWatcher<QString>::finished, this, &UpdateDialog::onDownloadFinished);
    m_downloadWatcher->setFuture(QtConcurrent::run([guard, url, dir, expected, cancel = m_cancel] {
        QString error;
        const QString path = updater::downloadInstaller(
            url, dir,
            [guard](qint64 done, qint64 total) {
                if (guard.isNull()) return;
                QMetaObject::invokeMethod(guard.data(), [guard, done, total] {
                    if (!guard.isNull()) guard->onProgress(done, total);
                }, Qt::QueuedConnection);
            },
            cancel.get(), expected, &error);
        return path.isEmpty() ? QStringLiteral("ERROR:") + error : path;
    }));
}

void UpdateDialog::onProgress(qint64 done, qint64 total) {
    if (total > 0) {
        m_progress->setRange(0, static_cast<int>(qMin<qint64>(total, 2147483647)));
        m_progress->setValue(static_cast<int>(qMin(done, total)));
        m_progress->setFormat(QStringLiteral("下载中 %p%（%1 / %2 MB）")
                                  .arg(done / 1024.0 / 1024.0, 0, 'f', 1)
                                  .arg(total / 1024.0 / 1024.0, 0, 'f', 1));
    } else {
        m_progress->setRange(0, 0);
        m_progress->setFormat(QStringLiteral("已下载 %1 MB").arg(done / 1024.0 / 1024.0, 0, 'f', 1));
    }
}

void UpdateDialog::onDownloadFinished() {
    m_downloading = false;
    const QString result = m_downloadWatcher->result();
    m_downloadWatcher->deleteLater();
    m_downloadWatcher = nullptr;
    m_cancel.reset();
    if (result.startsWith(QStringLiteral("ERROR:"))) {
        const QString message = result.mid(6);
        m_progress->setVisible(false);
        if (message == QStringLiteral("已取消下载")) {
            setStatus(QStringLiteral("已取消下载，没有安装任何东西；需要更新时随时可以再点「立即更新」。"));
            refreshButtonState();
            return;
        }
        setStatus(QStringLiteral("更新没有完成：%1").arg(message), true);
        refreshButtonState();
        QMessageBox box(this);
        box.setIcon(QMessageBox::Warning);
        box.setWindowTitle(QStringLiteral("更新没有完成"));
        box.setText(QStringLiteral("%1\n\n要打开发行版页面手动下载吗？").arg(message));
        box.setStandardButtons(QMessageBox::Yes | QMessageBox::No);
        box.setDefaultButton(QMessageBox::Yes);
        if (box.exec() == QMessageBox::Yes) openPage();
        return;
    }
    m_installer = result;
    m_progress->setVisible(true);
    m_progress->setRange(0, 100);
    m_progress->setValue(100);
    m_progress->setFormat(QStringLiteral("下载完成"));
    setStatus(QStringLiteral("安装包已下载：%1").arg(QFileInfo(m_installer).fileName()));
    refreshButtonState();
    askInstall();
}

void UpdateDialog::askInstall() {
    if (m_installer.isEmpty() || !QFileInfo::exists(m_installer)) {
        m_installer.clear();
        setStatus(QStringLiteral("下载的安装包不见了（可能被杀毒软件删掉），请重试。"), true);
        refreshButtonState();
        return;
    }
    QMessageBox box(this);
    box.setIcon(QMessageBox::Question);
    box.setWindowTitle(QStringLiteral("安装包已下载"));
    box.setText(QStringLiteral("安装包已经下载好，现在安装吗？"));
    box.setInformativeText(QStringLiteral("安装时加速球会先退出，再把新版本覆盖到原来的目录；"
                                          "你的设置、剪贴板历史、日志都会保留。\n\n"
                                          "如果手头正好在用加速球，可以先点「稍后安装」，等手头的事做完再点「立即安装」。"));
    auto* nowButton = box.addButton(QStringLiteral("现在安装"), QMessageBox::AcceptRole);
    auto* laterButton = box.addButton(QStringLiteral("稍后安装"), QMessageBox::RejectRole);
    box.setDefaultButton(laterButton);
    box.exec();
    if (box.clickedButton() == nowButton) {
        installNow();
    } else {
        setStatus(QStringLiteral("安装包已下载：%1\n点「立即安装」会马上装（不会重新下载）。")
                      .arg(QFileInfo(m_installer).fileName()));
    }
}

void UpdateDialog::installNow() {
    if (m_installing || m_installer.isEmpty()) return;
    m_installing = true;
    setStatus(QStringLiteral("正在安装：程序马上会自动关闭，安装会覆盖到原来的目录，数据保留。"));
    m_updateButton->setEnabled(false);
    m_laterButton->setEnabled(false);
    m_skip->setEnabled(false);
    if (!updater::startSilentInstall(m_installer)) {
        m_installing = false;
        setStatus(QStringLiteral("启动安装程序失败，请稍后重试，或到发行版页面手动下载。"), true);
        m_updateButton->setEnabled(true);
        m_laterButton->setEnabled(true);
        m_skip->setEnabled(true);
        return;
    }
    updater::prepareNoticeAfterUpdate(m_config);
    QTimer::singleShot(1500, qApp, &QCoreApplication::quit);
}

void UpdateDialog::openPage() {
    QDesktopServices::openUrl(QUrl(m_info.pageUrl));
}

void UpdateDialog::applySkip() {
    if (m_skip != nullptr && m_skip->isChecked() && m_config != nullptr) {
        updater::markSkipped(m_config, m_info);
    }
}

void UpdateDialog::setStatus(const QString& text, bool error) {
    m_status->setText(text);
    m_status->setStyleSheet(error ? theme::style("color: {danger}; font-size: 12px;")
                                  : theme::style("color: {muted}; font-size: 12px;"));
}

void UpdateDialog::closeEvent(QCloseEvent* event) {
    if (m_downloading && m_cancel) m_cancel->store(true);
    applySkip();
    QDialog::closeEvent(event);
}
