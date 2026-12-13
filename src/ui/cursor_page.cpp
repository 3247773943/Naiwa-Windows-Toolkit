// 备忘：光标只改当前用户 HKCU，安装前先备份原来的 17 个值。
#include "ui/cursor_page.h"

#include "ui/page_header.h"

#include "core/theme.h"
#include "ui/toast.h"

#include "core/config.h"
#include "core/cursor_theme.h"
#include "core/cursor_update.h"
#include "core/paths.h"

#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFrame>
#include <QFutureWatcher>
#include <QtConcurrent>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollArea>
#include <QSlider>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>

namespace {

QFrame* makePanel(QWidget* parent, QVBoxLayout** layoutOut) {
    auto* panel = new QFrame(parent);
    panel->setObjectName(QStringLiteral("Panel"));
    auto* layout = new QVBoxLayout(panel);
    layout->setContentsMargins(20, 18, 20, 18);
    layout->setSpacing(10);
    *layoutOut = layout;
    return panel;
}

QString cursorBaseName(const cursor_theme::Role& role) {
    return QFileInfo(role.file).completeBaseName();
}

struct CursorWorkResult {
    bool ok = false;
    QString error;
};

}  // namespace

CursorPage::CursorPage(Config* config, QWidget* parent)
    : QWidget(parent)
    , m_config(config) {
    buildUi();
    m_updateUrl = QStringLiteral("https://github.com/WUCEYWE/naiwa-cursors/releases");

    if (m_config->getBool(QStringLiteral("cursor.enabled"))) {
        QString error;
        if (!cursor_theme::install(&error, m_config->getInt(QStringLiteral("cursor.size"), 32))) {
            QMessageBox::warning(this, QStringLiteral("奶娃鼠标"), error);
        }
    }
    refreshStatus();

    if (m_config->getBool(QStringLiteral("cursor.update_auto"), true)) {
        QTimer::singleShot(m_config->getInt(QStringLiteral("cursor.update_delay_ms"), 30000),
                           this, [this] { checkUpdate(true); });
    }
}

void CursorPage::buildUi() {
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    auto* scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    root->addWidget(scroll);

    auto* content = new QWidget(scroll);
    auto* layout = new QVBoxLayout(content);
    layout->setContentsMargins(theme::PAGE_MARGIN, theme::PAGE_MARGIN_TOP,
                               theme::PAGE_MARGIN, theme::PAGE_MARGIN_BOTTOM);
    layout->setSpacing(theme::SECTION_GAP);

    layout->addWidget(new PageHeader(QStringLiteral("奶娃鼠标"),
                                     QStringLiteral("17 个状态一套换掉；只改当前用户，随时可以还原。"),
                                     QString(), content));

    QVBoxLayout* statusLayout = nullptr;
    auto* statusPanel = makePanel(content, &statusLayout);
    auto* statusTitle = new QLabel(QStringLiteral("光标主题"), statusPanel);
    statusTitle->setObjectName(QStringLiteral("SectionTitle"));
    statusLayout->addWidget(statusTitle);

    m_status = new QLabel(statusPanel);
    m_status->setObjectName(QStringLiteral("BigNumber"));
    statusLayout->addWidget(m_status);

    m_detail = new QLabel(statusPanel);
    m_detail->setObjectName(QStringLiteral("Tiny"));
    m_detail->setWordWrap(true);
    statusLayout->addWidget(m_detail);

    auto* buttons = new QHBoxLayout;
    m_toggle = new QPushButton(statusPanel);
    m_toggle->setObjectName(QStringLiteral("Primary"));
    m_toggle->setCursor(Qt::PointingHandCursor);
    connect(m_toggle, &QPushButton::clicked, this, &CursorPage::toggle);
    buttons->addWidget(m_toggle);

    auto* note = new QLabel(QStringLiteral("素材来自上游 naiwa-cursors（WUCEYWE），"
                                           "安装只写 HKCU\\Control Panel\\Cursors，不调用旧 bat/INF，也不改系统目录。"),
                            statusPanel);
    note->setObjectName(QStringLiteral("Tiny"));
    note->setWordWrap(true);
    statusLayout->addWidget(note);
    buttons->addStretch();
    statusLayout->addLayout(buttons);

    auto* sizeRow = new QHBoxLayout;
    auto* sizeText = new QVBoxLayout;
    sizeText->setSpacing(2);
    auto* sizeName = new QLabel(QStringLiteral("光标大小"), statusPanel);
    sizeText->addWidget(sizeName);
    auto* sizeHint = new QLabel(QStringLiteral("32–192 px；还没启用也可以先调，启用时按这个尺寸生成。"), statusPanel);
    sizeHint->setObjectName(QStringLiteral("Tiny"));
    sizeText->addWidget(sizeHint);
    sizeRow->addLayout(sizeText, 1);
    m_size = new QSlider(Qt::Horizontal, statusPanel);
    m_size->setRange(cursor_theme::kMinSize, cursor_theme::kMaxSize);
    m_size->setSingleStep(4);
    m_size->setPageStep(8);
    m_size->setTracking(true);
    m_size->setFixedWidth(190);
    sizeRow->addWidget(m_size);
    m_sizeValue = new QLabel(QStringLiteral("32 px"), statusPanel);
    m_sizeValue->setObjectName(QStringLiteral("Tiny"));
    m_sizeValue->setFixedWidth(52);
    m_sizeValue->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    sizeRow->addWidget(m_sizeValue);
    statusLayout->addLayout(sizeRow);

    QVBoxLayout* gridLayout = nullptr;
    auto* gridPanel = makePanel(content, &gridLayout);
    auto* gridTitle = new QLabel(QStringLiteral("17 个光标状态"), gridPanel);
    gridTitle->setObjectName(QStringLiteral("SectionTitle"));
    gridLayout->addWidget(gridTitle);
    auto* gridHint = new QLabel(QStringLiteral("点“启用奶娃光标”后，Windows 的鼠标指针会整体换成下面这套。"),
                                gridPanel);
    gridHint->setObjectName(QStringLiteral("Tiny"));
    gridHint->setWordWrap(true);
    gridLayout->addWidget(gridHint);

    auto* grid = new QGridLayout;
    grid->setHorizontalSpacing(10);
    grid->setVerticalSpacing(10);
    int index = 0;
    for (const cursor_theme::Role& role : cursor_theme::roles()) {
        auto* card = new QFrame(gridPanel);
        card->setObjectName(QStringLiteral("Card"));
        auto* cardLayout = new QVBoxLayout(card);
        cardLayout->setContentsMargins(8, 8, 8, 8);
        cardLayout->setSpacing(2);

        auto* image = new QLabel(card);
        image->setAlignment(Qt::AlignCenter);
        const QString preview = QStringLiteral(":/cursors/preview/")
                                    + cursorBaseName(role) + QStringLiteral(".png");
        QPixmap pixmap(preview);
        if (!pixmap.isNull()) {
            image->setPixmap(pixmap.scaled(64, 64, Qt::KeepAspectRatio, Qt::SmoothTransformation));
        }
        image->setMinimumHeight(68);
        cardLayout->addWidget(image);

        auto* name = new QLabel(role.label, card);
        name->setAlignment(Qt::AlignCenter);
        name->setObjectName(QStringLiteral("Muted"));
        cardLayout->addWidget(name);

        auto* key = new QLabel(role.key, card);
        key->setAlignment(Qt::AlignCenter);
        key->setObjectName(QStringLiteral("Tiny"));
        cardLayout->addWidget(key);

        grid->addWidget(card, index / 4, index % 4);
        ++index;
    }
    gridLayout->addLayout(grid);

    QVBoxLayout* updateLayout = nullptr;
    auto* updatePanel = makePanel(content, &updateLayout);
    auto* updateTitle = new QLabel(QStringLiteral("上游更新"), updatePanel);
    updateTitle->setObjectName(QStringLiteral("SectionTitle"));
    updateLayout->addWidget(updateTitle);

    m_updateStatus = new QLabel(QStringLiteral("上游仓库：WUCEYWE/naiwa-cursors。工作台打开 30 秒后自动检查一次，"
                                               "之后可以手动检查；只读版本号，不上传本机信息。"),
                                updatePanel);
    m_updateStatus->setObjectName(QStringLiteral("Muted"));
    m_updateStatus->setWordWrap(true);
    updateLayout->addWidget(m_updateStatus);

    auto* updateButtons = new QHBoxLayout;
    m_check = new QPushButton(QStringLiteral("检查更新"), updatePanel);
    m_check->setObjectName(QStringLiteral("Ghost"));
    m_check->setCursor(Qt::PointingHandCursor);
    connect(m_check, &QPushButton::clicked, this, [this] { checkUpdate(false); });
    updateButtons->addWidget(m_check);

    m_open = new QPushButton(QStringLiteral("打开上游仓库"), updatePanel);
    m_open->setObjectName(QStringLiteral("Link"));
    m_open->setCursor(Qt::PointingHandCursor);
    connect(m_open, &QPushButton::clicked, this, &CursorPage::openUpstream);
    updateButtons->addWidget(m_open);
    updateButtons->addStretch();
    updateLayout->addLayout(updateButtons);

    layout->addWidget(statusPanel);
    layout->addWidget(gridPanel);
    layout->addWidget(updatePanel);
    layout->addStretch();
    scroll->setWidget(content);

    m_applyTimer = new QTimer(this);
    m_applyTimer->setSingleShot(true);
    m_applyTimer->setInterval(220);
    connect(m_applyTimer, &QTimer::timeout, this, [this] { applySizeValue(m_pendingSize); });

    connect(m_size, &QSlider::valueChanged, this, [this](int value) {
        m_sizeValue->setText(QStringLiteral("%1 px").arg(value));
        if (m_sizeSyncing) {
            return;
        }
        m_pendingSize = value;
        if (!cursor_theme::isInstalled()) {
            m_detail->setText(QStringLiteral("大小已记下，点“启用奶娃光标”时按 %1 px 生成。").arg(value));
        }
        // 拖动时只改数字，停止拖动 220 ms 后才写文件和换系统光标，避免滑块一顿一顿。
        m_applyTimer->start();
    });
    connect(m_size, &QSlider::sliderReleased, this, [this] {
        m_applyTimer->stop();
        applySizeValue(m_pendingSize);
    });

    m_updater = new CursorUpdater(this);
    connect(m_updater, &CursorUpdater::finished, this,
            [this](bool ok, const QString& latest, const QString& url, const QString& message) {
                Q_UNUSED(latest);
                m_busy = false;
                m_check->setEnabled(true);
                m_updateStatus->setText(message);
                if (ok && !url.isEmpty()) {
                    m_updateUrl = url;
                }
                m_open->setEnabled(!m_updateUrl.isEmpty());
            });
}

void CursorPage::applySizeValue(int value) {
    if (m_sizeSyncing || m_size->isSliderDown()) {
        return;
    }
    m_config->set(QStringLiteral("cursor.size"), value);
    m_config->save();
    if (!cursor_theme::isInstalled()) {
        emit settingsChanged();
        return;
    }
    if (m_busy) {
        return;
    }
    // 生成 17 个 .cur 并逐项 SetSystemCursor 放到工作线程，拖动松手时不冻结界面。
    startWork(Work::Resize, value);
}

void CursorPage::startWork(Work work, int targetSize) {
    if (m_busy) {
        return;
    }
    m_busy = true;
    m_toggle->setText(QStringLiteral("处理中…"));
    // 不禁用 toggle：禁用当前焦点会让焦点跳到页尾的“检查更新”，滚动区随之滚到底；
    // toggle() 已有 m_busy 守卫，处理中再点也不会重复启动。
    m_size->setEnabled(false);
    m_detail->setText(work == Work::Restore ? QStringLiteral("正在恢复系统光标…")
                                            : QStringLiteral("正在应用 %1 px 光标…").arg(targetSize));

    auto* watcher = new QFutureWatcher<CursorWorkResult>(this);
    connect(watcher, &QFutureWatcher<CursorWorkResult>::finished, this, [this, watcher, work] {
        const CursorWorkResult result = watcher->result();
        watcher->deleteLater();
        m_busy = false;
        if (!result.ok) {
            QMessageBox::warning(this, QStringLiteral("奶娃鼠标"),
                                 result.error.isEmpty() ? QStringLiteral("操作失败") : result.error);
            refreshStatus();
            return;
        }
        if (work == Work::Install) {
            m_config->set(QStringLiteral("cursor.enabled"), true);
        } else if (work == Work::Restore) {
            m_config->set(QStringLiteral("cursor.enabled"), false);
        }
        m_config->save();
        refreshStatus();
        emit settingsChanged();
        Toast::notify(this, work == Work::Restore ? QStringLiteral("已恢复系统光标")
                                                  : QStringLiteral("奶娃光标已启用"));
    });
    watcher->setFuture(QtConcurrent::run([work, targetSize] {
        CursorWorkResult result;
        result.ok = work == Work::Restore ? cursor_theme::restore(&result.error)
                                          : cursor_theme::install(&result.error, targetSize);
        return result;
    }));
}

void CursorPage::refreshStatus() {
    const bool installed = cursor_theme::isInstalled();
    m_status->setText(installed ? QStringLiteral("已启用奶娃光标")
                                : QStringLiteral("当前使用系统光标"));
    m_toggle->setText(installed ? QStringLiteral("恢复系统光标")
                                : QStringLiteral("启用奶娃光标"));
    m_toggle->setEnabled(!m_busy);
    const int targetSize = installed ? cursor_theme::size()
                                     : m_config->getInt(QStringLiteral("cursor.size"), 32);
    m_sizeSyncing = true;
    m_size->setValue(targetSize);
    m_pendingSize = targetSize;
    m_sizeValue->setText(QStringLiteral("%1 px").arg(targetSize));
    m_size->setEnabled(!m_busy);
    m_sizeSyncing = false;

    if (installed) {
        m_detail->setText(QStringLiteral("正在使用：%1").arg(QDir::toNativeSeparators(cursor_theme::installDir())));
    } else if (QFile::exists(cursor_theme::backupFile())) {
        m_detail->setText(QStringLiteral("原光标已备份，点“启用”会直接复用这份备份。"));
    } else {
        m_detail->setText(QStringLiteral("启用前会自动备份原来的 17 个光标值，之后可以在本页一键还原。"));
    }
}

void CursorPage::toggle() {
    if (m_busy) {
        return;
    }
    const bool wasInstalled = cursor_theme::isInstalled();
    const int targetSize = m_size->value();
    if (!wasInstalled) {
        m_config->set(QStringLiteral("cursor.size"), targetSize);
        m_config->save();
    }
    startWork(wasInstalled ? Work::Restore : Work::Install, targetSize);
}

void CursorPage::checkUpdate(bool automatic) {
    if (m_busy) {
        return;
    }
    m_busy = true;
    m_check->setEnabled(false);
    m_updateStatus->setText(automatic ? QStringLiteral("正在自动检查上游版本…")
                                      : QStringLiteral("正在检查上游版本…"));
    m_updater->check();
}

void CursorPage::openUpstream() {
    if (m_updateUrl.isEmpty()) {
        m_updateUrl = QStringLiteral("https://github.com/WUCEYWE/naiwa-cursors/releases");
    }
    QDesktopServices::openUrl(QUrl(m_updateUrl));
}
