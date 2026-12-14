// 备忘：工作台设置只放“壳”的选项；加速球专属项留在加速球页，避免两处打架。
#include <QDir>
#include <QDesktopServices>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QImageReader>
#include <QSlider>
#include <QStandardPaths>
#include <QUrl>
#include <QVersionNumber>
#include "ui/settings_page.h"

#include "ui/page_header.h"
#include "ui/toast.h"
#include "ui/update_dialog.h"

#include "core/autostart.h"
#include "core/backup.h"
#include "core/clip_store.h"
#include "core/config.h"
#include "core/paths.h"
#include "core/update_checker.h"
#include "core/version.h"

#include "core/theme.h"
#include "core/window_effects.h"

#include <QCheckBox>
#include <QComboBox>
#include <QFrame>
#include <QHBoxLayout>
#include <QKeySequence>
#include <QKeySequenceEdit>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QGridLayout>
#include <QSpinBox>
#include <QVBoxLayout>

namespace {

QFrame* makePanel(QWidget* parent, QVBoxLayout** layoutOut) {
    auto* panel = new QFrame(parent);
    panel->setObjectName(QStringLiteral("Panel"));
    auto* layout = new QVBoxLayout(panel);
    layout->setContentsMargins(20, 18, 20, 18);
    layout->setSpacing(12);
    *layoutOut = layout;
    return panel;
}

QHBoxLayout* makeRow(const QString& label, const QString& hint, QWidget* value, QWidget* parent) {
    auto* row = new QHBoxLayout;
    auto* text = new QVBoxLayout;
    text->setSpacing(2);
    auto* name = new QLabel(label, parent);
    text->addWidget(name);
    if (!hint.isEmpty()) {
        auto* desc = new QLabel(hint, parent);
        desc->setObjectName(QStringLiteral("Tiny"));
        desc->setWordWrap(true);
        text->addWidget(desc);
    }
    row->addLayout(text, 1);
    row->addWidget(value);
    return row;
}

} // namespace

SettingsPage::SettingsPage(Config* config, ClipStore* clipStore, QWidget* parent)
    : QWidget(parent)
    , m_config(config)
    , m_clipStore(clipStore) {
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    m_scroll = new QScrollArea(this);
    m_scroll->setWidgetResizable(true);
    m_scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    root->addWidget(m_scroll);

    auto* content = new QWidget(m_scroll);
    auto* layout = new QVBoxLayout(content);
    layout->setContentsMargins(theme::PAGE_MARGIN, theme::PAGE_MARGIN_TOP,
                               theme::PAGE_MARGIN, theme::PAGE_MARGIN_BOTTOM);
    layout->setSpacing(theme::SECTION_GAP);

    layout->addWidget(new PageHeader(QStringLiteral("设置与关于"),
                                     QStringLiteral("工作台自己的选项；加速球设置在加速球页。"),
                                     QString(), content));

    QVBoxLayout* generalLayout = nullptr;
    auto* general = makePanel(content, &generalLayout);
    auto* generalTitle = new QLabel(QStringLiteral("工作台"), general);
    generalTitle->setObjectName(QStringLiteral("SectionTitle"));
    generalLayout->addWidget(generalTitle);

    m_userName = new QLineEdit(general);
    m_userName->setMaxLength(24);
    m_userName->setPlaceholderText(QStringLiteral("书写晴天"));
    generalLayout->addLayout(makeRow(QStringLiteral("你的称呼"),
                                     QStringLiteral("总览问候和其他界面会显示这个名字。"),
                                     m_userName, general));

    m_autostart = new QCheckBox(QStringLiteral("开机自动启动（进托盘）"), general);
    generalLayout->addLayout(makeRow(QStringLiteral("开机自启"),
                                     QStringLiteral("只启动工作台，悬浮球是否出现由加速球页决定。"),
                                     m_autostart, general));

    m_closeAction = new QComboBox(general);
    m_closeAction->addItem(QStringLiteral("关闭到托盘（销毁界面）"), QStringLiteral("destroy_ui"));
    m_closeAction->addItem(QStringLiteral("隐藏到托盘（保留界面）"), QStringLiteral("hide"));
    m_closeAction->addItem(QStringLiteral("退出工作台"), QStringLiteral("quit"));
    generalLayout->addLayout(makeRow(QStringLiteral("关闭窗口时"),
                                     QStringLiteral("点右上角关闭按钮的行为。"), m_closeAction, general));

    m_startPage = new QComboBox(general);
    m_startPage->addItem(QStringLiteral("总览"), QStringLiteral("overview"));
    m_startPage->addItem(QStringLiteral("加速球"), QStringLiteral("ball"));
    m_startPage->addItem(QStringLiteral("C 盘清理"), QStringLiteral("clean"));
    m_startPage->addItem(QStringLiteral("剪贴板"), QStringLiteral("clipboard"));
    m_startPage->addItem(QStringLiteral("奶娃鼠标"), QStringLiteral("cursor"));
    m_startPage->addItem(QStringLiteral("校园网"), QStringLiteral("network"));
    m_startPage->addItem(QStringLiteral("投屏器"), QStringLiteral("projector"));
    m_startPage->addItem(QStringLiteral("文件转换"), QStringLiteral("converter"));
    generalLayout->addLayout(makeRow(QStringLiteral("启动页"),
                                     QStringLiteral("下次打开工作台时先显示哪一页。"), m_startPage, general));
    layout->addWidget(general);

    QVBoxLayout* privacyLayout = nullptr;
    auto* privacy = makePanel(content, &privacyLayout);
    auto* privacyTitle = new QLabel(QStringLiteral("隐私与联网"), privacy);
    privacyTitle->setObjectName(QStringLiteral("SectionTitle"));
    privacyLayout->addWidget(privacyTitle);
    auto* privacyText = new QLabel(QStringLiteral("所有功能都在本机运行；只有“连接校园网”和“检查更新”会联网。校园网账号只交给你选择的学校门户，离线放心使用。"),
                                   privacy);
    privacyText->setWordWrap(true);
    privacyText->setStyleSheet(QStringLiteral("color:%1;font-weight:600;").arg(theme::palette().success.name()));
    privacyLayout->addWidget(privacyText);
    layout->addWidget(privacy);

    QVBoxLayout* appearanceLayout = nullptr;
    auto* appearance = makePanel(content, &appearanceLayout);
    auto* appearanceTitle = new QLabel(QStringLiteral("外观"), appearance);
    appearanceTitle->setObjectName(QStringLiteral("SectionTitle"));
    appearanceLayout->addWidget(appearanceTitle);

    auto* backgroundValue = new QWidget(appearance);
    auto* backgroundValueLayout = new QHBoxLayout(backgroundValue);
    backgroundValueLayout->setContentsMargins(0, 0, 0, 0);
    backgroundValueLayout->setSpacing(8);
    m_backgroundName = new QLabel(backgroundValue);
    m_backgroundName->setObjectName(QStringLiteral("Faint"));
    m_backgroundName->setMaximumWidth(190);
    backgroundValueLayout->addWidget(m_backgroundName);
    m_pickBackground = new QPushButton(QStringLiteral("选择图片…"), backgroundValue);
    m_pickBackground->setObjectName(QStringLiteral("Ghost"));
    backgroundValueLayout->addWidget(m_pickBackground);
    m_resetBackground = new QPushButton(QStringLiteral("恢复默认"), backgroundValue);
    m_resetBackground->setObjectName(QStringLiteral("Ghost"));
    backgroundValueLayout->addWidget(m_resetBackground);
    appearanceLayout->addLayout(makeRow(QStringLiteral("背景图片"),
                                        QStringLiteral("支持 PNG / JPG / WebP。图片会复制到本地数据目录，原图移动也不影响。"),
                                        backgroundValue, appearance));

    auto* dimValue = new QWidget(appearance);
    auto* dimValueLayout = new QHBoxLayout(dimValue);
    dimValueLayout->setContentsMargins(0, 0, 0, 0);
    dimValueLayout->setSpacing(10);
    m_backgroundDim = new QSlider(Qt::Horizontal, dimValue);
    m_backgroundDim->setRange(0, 90);
    m_backgroundDim->setFixedWidth(170);
    dimValueLayout->addWidget(m_backgroundDim);
    m_backgroundDimValue = new QLabel(QStringLiteral("45%"), dimValue);
    m_backgroundDimValue->setObjectName(QStringLiteral("Tiny"));
    m_backgroundDimValue->setFixedWidth(38);
    m_backgroundDimValue->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    dimValueLayout->addWidget(m_backgroundDimValue);
    appearanceLayout->addLayout(makeRow(QStringLiteral("背景暗度"),
                                        QStringLiteral("遮罩越深，文字越清楚；0% 为原图。"),
                                        dimValue, appearance));

    m_theme = new QComboBox(appearance);
    m_theme->addItem(QStringLiteral("夜间模式（深色）"), QStringLiteral("dark"));
    m_theme->addItem(QStringLiteral("白天模式（浅色）"), QStringLiteral("light"));
    m_theme->addItem(QStringLiteral("跟随时间（7:00–19:00 浅色）"), QStringLiteral("auto"));
    appearanceLayout->addLayout(makeRow(QStringLiteral("颜色模式"),
                                        QStringLiteral("白天用暖白配色；跟随时间会在早上 7 点切浅色、晚上 7 点切深色。"),
                                        m_theme, appearance));

    m_mica = new QCheckBox(QStringLiteral("Win11 圆角与云母（试验）"), appearance);
    const bool micaReady = window_effects::supported();
    m_mica->setEnabled(micaReady);
    if (!micaReady) {
        m_mica->setText(QStringLiteral("Win11 圆角与云母（需要 Windows 11）"));
    }
    connect(m_mica, &QCheckBox::toggled, this, [this](bool checked) {
        if (m_syncing) {
            return;
        }
        m_config->set(QStringLiteral("workbench.mica"), checked);
        m_config->save();
        emit settingsChanged();
        Toast::notify(this, checked ? QStringLiteral("Win11 圆角与云母已开启（试验）。")
                                     : QStringLiteral("Win11 圆角与云母已关闭。"),
                     Toast::Info, 2200);
    });
    appearanceLayout->addLayout(makeRow(QStringLiteral("窗口效果"),
                                        QStringLiteral("Win11 上给窗口加圆角和云母材质；背景图片模式下只留圆角。"),
                                        m_mica, appearance));
    layout->addWidget(appearance);

    QVBoxLayout* clipboardLayout = nullptr;
    m_clipboardPanel = makePanel(content, &clipboardLayout);
    QWidget* clipboardPanel = m_clipboardPanel;
    auto* clipboardTitle = new QLabel(QStringLiteral("剪贴板设置"), clipboardPanel);
    clipboardTitle->setObjectName(QStringLiteral("SectionTitle"));
    clipboardLayout->addWidget(clipboardTitle);

    m_clipMax = new QSpinBox(clipboardPanel);
    m_clipMax->setRange(100, 20000);
    m_clipMax->setSingleStep(100);
    m_clipMax->setSuffix(QStringLiteral(" 条"));
    m_clipMax->setKeyboardTracking(false);
    m_clipMax->setFixedWidth(150);

    // 提醒（界面）：设置常用项排两列，别把剪贴板列表挤出屏幕。
    auto* clipboardGrid = new QGridLayout;
    clipboardGrid->setHorizontalSpacing(28);
    clipboardGrid->setVerticalSpacing(10);
    clipboardGrid->setColumnStretch(0, 1);
    clipboardGrid->setColumnStretch(1, 1);
    clipboardGrid->addLayout(makeRow(QStringLiteral("历史上限"),
                                     QStringLiteral("默认 2000 条；超出时先清理最旧的非收藏、非置顶记录。"),
                                     m_clipMax, clipboardPanel), 0, 0, 1, 2);

    auto* hotkeyValue = new QWidget(clipboardPanel);
    auto* hotkeyLayout = new QHBoxLayout(hotkeyValue);
    hotkeyLayout->setContentsMargins(0, 0, 0, 0);
    hotkeyLayout->setSpacing(8);
    m_hotkeyMode = new QComboBox(hotkeyValue);
    m_hotkeyMode->addItem(QStringLiteral("开启召唤快捷键"), true);
    m_hotkeyMode->addItem(QStringLiteral("关闭召唤快捷键"), false);
    m_hotkeyMode->setFixedWidth(156);
    hotkeyLayout->addWidget(m_hotkeyMode);
    m_hotkeyEdit = new QKeySequenceEdit(hotkeyValue);
    m_hotkeyEdit->setMaximumSequenceLength(1);
    m_hotkeyEdit->setFixedWidth(190);
    hotkeyLayout->addWidget(m_hotkeyEdit);
    m_hotkeyReset = new QPushButton(QStringLiteral("恢复默认"), hotkeyValue);
    m_hotkeyReset->setObjectName(QStringLiteral("Ghost"));
    hotkeyLayout->addWidget(m_hotkeyReset);
    clipboardGrid->addLayout(makeRow(QStringLiteral("召唤快捷键"),
                                     QStringLiteral("先选开启或关闭；开启后点输入框按组合键，至少要有 Ctrl / Alt / Shift / Win 之一。"),
                                     hotkeyValue, clipboardPanel), 1, 0, 1, 2);

    m_hotkeyTarget = new QComboBox(clipboardPanel);
    m_hotkeyTarget->addItem(QStringLiteral("小剪切板（最近 20 条）"), QStringLiteral("small"));
    m_hotkeyTarget->addItem(QStringLiteral("工作台剪贴板页"), QStringLiteral("workbench"));
    clipboardGrid->addLayout(makeRow(QStringLiteral("召唤方式"),
                                     QStringLiteral("小剪切板更轻，只加载最近 20 条；工作台页能搜索和筛选。"),
                                     m_hotkeyTarget, clipboardPanel), 2, 0);

    m_popupPosition = new QComboBox(clipboardPanel);
    m_popupPosition->addItem(QStringLiteral("鼠标位置（左上角靠近鼠标）"), QStringLiteral("mouse"));
    m_popupPosition->addItem(QStringLiteral("屏幕右下角"), QStringLiteral("bottom-right"));
    clipboardGrid->addLayout(makeRow(QStringLiteral("小窗位置"),
                                     QStringLiteral("只影响小剪切板；召唤后仍可按住标题条拖动。"),
                                     m_popupPosition, clipboardPanel), 2, 1);

    m_hotkeyState = new QLabel(clipboardPanel);
    m_hotkeyState->setObjectName(QStringLiteral("Tiny"));
    m_hotkeyState->setWordWrap(true);
    clipboardGrid->addWidget(m_hotkeyState, 3, 0, 1, 2);

    m_clipOcr = new QCheckBox(QStringLiteral("自动识别图片里的文字（本机）"), clipboardPanel);
    clipboardGrid->addLayout(makeRow(QStringLiteral("图片文字"),
                                     QStringLiteral("只用 Windows 自带的文字识别，图片不出本机；大图会慢一点。"),
                                     m_clipOcr, clipboardPanel), 4, 0, 1, 2);

    m_ballMenu = new QCheckBox(QStringLiteral("在加速球右键菜单显示剪贴板"), clipboardPanel);
    clipboardGrid->addLayout(makeRow(QStringLiteral("加速球入口"),
                                     QStringLiteral("默认开启；勾选后右键奶娃加速球可直接打开小剪切板。"),
                                     m_ballMenu, clipboardPanel), 5, 0, 1, 2);

    m_clipPlain = new QCheckBox(QStringLiteral("允许纯文本粘贴"), clipboardPanel);
    clipboardGrid->addLayout(makeRow(QStringLiteral("纯文本粘贴"),
                                     QStringLiteral("默认开启；关掉后只复制文字，不会替你按 Ctrl+V。"),
                                     m_clipPlain, clipboardPanel), 6, 0, 1, 2);
    clipboardLayout->addLayout(clipboardGrid);
    layout->addWidget(clipboardPanel);

    QVBoxLayout* dataLayout = nullptr;
    auto* dataPanel = makePanel(content, &dataLayout);
    auto* dataTitle = new QLabel(QStringLiteral("数据与备份"), dataPanel);
    dataTitle->setObjectName(QStringLiteral("SectionTitle"));
    dataLayout->addWidget(dataTitle);
    auto* dataText = new QLabel(
        QStringLiteral("配置和剪贴板历史可以打包带走。恢复会覆盖当前配置，导入前会先留一份旧配置。"),
        dataPanel);
    dataText->setObjectName(QStringLiteral("Muted"));
    dataText->setWordWrap(true);
    dataLayout->addWidget(dataText);
    m_backupClipboard = new QCheckBox(QStringLiteral("连同剪贴板历史一起备份（可能比较大）"), dataPanel);
    m_backupClipboard->setChecked(true);
    dataLayout->addWidget(m_backupClipboard);
    auto* dataButtons = new QHBoxLayout;
    dataButtons->setSpacing(8);
    auto* exportButton = new QPushButton(QStringLiteral("导出备份…"), dataPanel);
    exportButton->setObjectName(QStringLiteral("Ghost"));
    auto* restoreButton = new QPushButton(QStringLiteral("恢复备份…"), dataPanel);
    restoreButton->setObjectName(QStringLiteral("Ghost"));
    dataButtons->addWidget(exportButton);
    dataButtons->addWidget(restoreButton);
    dataButtons->addStretch();
    dataLayout->addLayout(dataButtons);
    m_dataStatus = new QLabel(QStringLiteral("数据目录：%1").arg(QDir::toNativeSeparators(paths::dataDir())),
                              dataPanel);
    m_dataStatus->setObjectName(QStringLiteral("Tiny"));
    m_dataStatus->setWordWrap(true);
    m_dataStatus->setTextInteractionFlags(Qt::TextSelectableByMouse);
    dataLayout->addWidget(m_dataStatus);
    auto* portableHint = new QLabel(
        paths::portable()
            ? QStringLiteral("当前是便携版，数据就在程序旁边的 data 目录。")
            : QStringLiteral("当前是安装版，数据在 LocalAppData；便携版会放在程序旁边的 data 目录。"),
        dataPanel);
    portableHint->setObjectName(QStringLiteral("Tiny"));
    portableHint->setWordWrap(true);
    dataLayout->addWidget(portableHint);
    layout->addWidget(dataPanel);

    connect(exportButton, &QPushButton::clicked, this, [this] {
        const QString start = QDir(QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation))
                                  .filePath(backup::defaultFileName());
        QString path = QFileDialog::getSaveFileName(this, QStringLiteral("导出工作台备份"), start,
                                                    QStringLiteral("压缩包 (*.zip)"));
        if (path.isEmpty()) {
            return;
        }
        if (!path.endsWith(QStringLiteral(".zip"), Qt::CaseInsensitive)) {
            path += QStringLiteral(".zip");
        }
        if (m_clipStore != nullptr) {
            m_clipStore->checkpoint();
        }
        const backup::Result result = backup::exportData(path, m_backupClipboard->isChecked());
        m_dataStatus->setText(result.message);
        Toast::notify(this, result.message, result.ok ? Toast::Success : Toast::Warning, 3200);
    });
    connect(restoreButton, &QPushButton::clicked, this, [this] {
        const QString path = QFileDialog::getOpenFileName(
            this, QStringLiteral("选择工作台备份"),
            QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation),
            QStringLiteral("压缩包 (*.zip)"));
        if (path.isEmpty()) {
            return;
        }
        const auto answer = QMessageBox::question(
            this, QStringLiteral("恢复备份"),
            QStringLiteral("恢复会覆盖当前配置和剪贴板历史。\n原配置会先留一份备份，恢复完需要重启工作台。继续？"),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
        if (answer != QMessageBox::Yes) {
            return;
        }
        m_dataStatus->setText(QStringLiteral("正在恢复…"));
        emit restoreRequested(path);
    });

    QVBoxLayout* updateLayout = nullptr;
    auto* updatePanel = makePanel(content, &updateLayout);
    auto* updateTitle = new QLabel(QStringLiteral("版本更新"), updatePanel);
    updateTitle->setObjectName(QStringLiteral("SectionTitle"));
    updateLayout->addWidget(updateTitle);
    m_updateStatus = new QLabel(QStringLiteral("当前版本 v%1；还没检查过。").arg(QString::fromLatin1(app::VERSION)),
                                updatePanel);
    m_updateStatus->setObjectName(QStringLiteral("Muted"));
    m_updateStatus->setWordWrap(true);
    updateLayout->addWidget(m_updateStatus);
    m_updatePending = new QLabel(updatePanel);
    m_updatePending->setObjectName(QStringLiteral("Muted"));
    m_updatePending->setWordWrap(true);
    m_updatePending->setVisible(false);
    updateLayout->addWidget(m_updatePending);
    auto* updateButtons = new QHBoxLayout;
    updateButtons->setSpacing(8);
    m_checkUpdate = new QPushButton(QStringLiteral("检查更新"), updatePanel);
    m_checkUpdate->setObjectName(QStringLiteral("Ghost"));
    m_checkUpdate->setCursor(Qt::PointingHandCursor);
    updateButtons->addWidget(m_checkUpdate);
    m_openReleases = new QPushButton(QStringLiteral("打开发布页"), updatePanel);
    m_openReleases->setObjectName(QStringLiteral("Ghost"));
    m_openReleases->setCursor(Qt::PointingHandCursor);
    updateButtons->addWidget(m_openReleases);
    updateButtons->addStretch();
    updateLayout->addLayout(updateButtons);
    auto* updateHint = new QLabel(QStringLiteral("每次打开会自动查一次，也可以点“检查更新”手动查。只读取发布页的版本号，不上传本机信息。"), updatePanel);
    updateHint->setObjectName(QStringLiteral("Tiny"));
    updateHint->setWordWrap(true);
    updateLayout->addWidget(updateHint);
    layout->addWidget(updatePanel);

    QVBoxLayout* aboutLayout = nullptr;
    auto* about = makePanel(content, &aboutLayout);
    auto* aboutTitle = new QLabel(QStringLiteral("关于"), about);
    aboutTitle->setObjectName(QStringLiteral("SectionTitle"));
    aboutLayout->addWidget(aboutTitle);

    auto* appName = new QLabel(QStringLiteral("奶娃工作台 · Naiwa Workbench"), about);
    appName->setStyleSheet(QStringLiteral("font-size:18px;font-weight:700;color:%1;").arg(theme::palette().accent.name()));
    aboutLayout->addWidget(appName);

    auto* version = new QLabel(
        QStringLiteral("v%1 · C++17 / Qt 6.8 Widgets").arg(QString::fromLatin1(app::VERSION)),
        about);
    version->setObjectName(QStringLiteral("Muted"));
    aboutLayout->addWidget(version);

    auto* author = new QLabel(QStringLiteral("作者：书写晴天"), about);
    author->setObjectName(QStringLiteral("Tiny"));
    author->setWordWrap(true);
    aboutLayout->addWidget(author);

    auto* dataHint = new QLabel(QStringLiteral("数据目录：%1").arg(QDir::toNativeSeparators(paths::dataDir())), about);
    dataHint->setObjectName(QStringLiteral("Tiny"));
    dataHint->setTextInteractionFlags(Qt::TextSelectableByMouse);
    aboutLayout->addWidget(dataHint);

    auto* openData = new QPushButton(QStringLiteral("打开数据目录"), about);
    openData->setObjectName(QStringLiteral("Ghost"));
    connect(openData, &QPushButton::clicked, this, [] {
        QDesktopServices::openUrl(QUrl::fromLocalFile(paths::dataDir()));
    });
    aboutLayout->addWidget(openData, 0, Qt::AlignLeft);
    layout->addWidget(about);

    m_hint = new QLabel(QStringLiteral("改动即时保存。"), content);
    m_hint->setObjectName(QStringLiteral("Tiny"));
    layout->addWidget(m_hint);
    layout->addStretch();
    m_scroll->setWidget(content);

    connect(m_userName, &QLineEdit::editingFinished, this, [this] {
        if (m_syncing) {
            return;
        }
        QString name = m_userName->text().trimmed();
        if (name.isEmpty()) {
            name = QStringLiteral("书写晴天");
        }
        m_userName->setText(name);
        m_config->set(QStringLiteral("workbench.user_name"), name);
        m_config->save();
        emit settingsChanged();
    });

    connect(m_autostart, &QCheckBox::toggled, this, [this](bool checked) {
        if (m_syncing) {
            return;
        }
        QString error;
        if (!autostart::setEnabled(checked, &error)) {
            m_syncing = true;
            m_autostart->setChecked(!checked);
            m_syncing = false;
            m_hint->setText(error);
            Toast::notify(this, QStringLiteral("开机自启设置失败，稍后再试一次。"), Toast::Warning, 2600);
            return;
        }
        m_config->set(QStringLiteral("workbench.autostart"), checked);
        m_config->save();
        m_hint->setText(QStringLiteral("开机自启：%1").arg(checked ? QStringLiteral("已开启") : QStringLiteral("已关闭")));
        emit settingsChanged();
        Toast::notify(this, checked ? QStringLiteral("开机自启已开启，登录后会进托盘。")
                                     : QStringLiteral("开机自启已关闭。"),
                      checked ? Toast::Success : Toast::Info, 2400);
    });

    connect(m_closeAction, &QComboBox::currentIndexChanged, this, [this](int) {
        if (m_syncing) {
            return;
        }
        m_config->set(QStringLiteral("workbench.close_action"), m_closeAction->currentData().toString());
        m_config->save();
        emit settingsChanged();
    });

    connect(m_startPage, &QComboBox::currentIndexChanged, this, [this](int) {
        if (m_syncing) {
            return;
        }
        m_config->set(QStringLiteral("workbench.start_page"), m_startPage->currentData().toString());
        m_config->save();
        emit settingsChanged();
    });

    connect(m_theme, &QComboBox::currentIndexChanged, this, [this](int) {
        if (m_syncing) {
            return;
        }
        m_config->set(QStringLiteral("workbench.theme"), m_theme->currentData().toString());
        m_config->save();
        emit settingsChanged();
    });

    connect(m_checkUpdate, &QPushButton::clicked, this, &SettingsPage::checkUpdate);
    connect(m_openReleases, &QPushButton::clicked, this, [] {
        QDesktopServices::openUrl(QUrl(QStringLiteral("https://github.com/SXQT-KING/Naiwa-Windows-Toolkit/releases")));
    });

    connect(m_pickBackground, &QPushButton::clicked, this, &SettingsPage::pickBackground);
    connect(m_resetBackground, &QPushButton::clicked, this, &SettingsPage::resetBackground);
    connect(m_backgroundDim, &QSlider::valueChanged, this, [this](int value) {
        m_backgroundDimValue->setText(QStringLiteral("%1%").arg(value));
        if (m_syncing) {
            return;
        }
        m_config->set(QStringLiteral("workbench.background_dim"), value);
        m_config->save();
        emit settingsChanged();
    });

    connect(m_clipMax, &QSpinBox::valueChanged, this, [this](int) { applyClipLimit(); });
    connect(m_clipOcr, &QCheckBox::toggled, this, [this](bool on) {
        if (m_syncing) {
            return;
        }
        m_config->set(QStringLiteral("clipboard.ocr_images"), on);
        m_config->save();
        m_hint->setText(on ? QStringLiteral("图片文字识别已打开，新复制的图片会慢慢识别。")
                           : QStringLiteral("图片文字识别已关闭，已识别的内容还留着。"));
        emit clipboardSettingsChanged();
        Toast::notify(this, on ? QStringLiteral("图片文字识别已开启。")
                               : QStringLiteral("图片文字识别已关闭，已有文字还留着。"),
                      Toast::Info, 2400);
    });
    connect(m_clipPlain, &QCheckBox::toggled, this, [this](bool on) {
        if (m_syncing) {
            return;
        }
        m_config->set(QStringLiteral("clipboard.plain_text_paste"), on);
        m_config->save();
        m_hint->setText(on ? QStringLiteral("纯文本粘贴已打开，点按钮会顺手按 Ctrl+V。")
                           : QStringLiteral("纯文本粘贴已关闭，只复制文字。") );
        emit clipboardSettingsChanged();
        Toast::notify(this, on ? QStringLiteral("纯文本粘贴已开启。")
                               : QStringLiteral("纯文本粘贴已关闭，只复制文字。"),
                      Toast::Info, 2200);
    });
    connect(m_hotkeyMode, &QComboBox::currentIndexChanged, this, [this](int) { saveHotkey(); });
    connect(m_ballMenu, &QCheckBox::toggled, this, [this](bool on) {
        if (m_syncing) {
            return;
        }
        m_config->set(QStringLiteral("clipboard.ball_menu"), on);
        m_config->save();
        m_hint->setText(on ? QStringLiteral("加速球右键菜单已显示剪贴板。")
                           : QStringLiteral("加速球右键菜单已隐藏剪贴板。"));
        Toast::notify(this, on ? QStringLiteral("加速球右键已显示剪贴板。")
                               : QStringLiteral("加速球右键已隐藏剪贴板。"),
                      Toast::Info, 2200);
    });
    connect(m_hotkeyEdit, &QKeySequenceEdit::editingFinished, this, &SettingsPage::saveHotkey);
    connect(m_hotkeyTarget, &QComboBox::currentIndexChanged, this, [this](int) { saveHotkey(); });
    connect(m_popupPosition, &QComboBox::currentIndexChanged, this, [this](int) { saveHotkey(); });
    connect(m_hotkeyReset, &QPushButton::clicked, this, [this] {
        m_hotkeyEdit->setKeySequence(QKeySequence(QStringLiteral("Ctrl+Alt+V")));
        saveHotkey();
    });

    refresh();
}

void SettingsPage::checkUpdate() {
    runUpdateCheck(false);
}

void SettingsPage::checkUpdateSilently() {
    runUpdateCheck(true);
}

void SettingsPage::runUpdateCheck(bool automatic) {
    if (m_checkUpdate == nullptr || m_updateStatus == nullptr || m_updateChecking) {
        return;
    }
    m_updateChecking = true;
    m_updateAutomatic = automatic;
    m_checkUpdate->setEnabled(false);
    if (!automatic) {
        m_updateStatus->setText(QStringLiteral("正在检查…"));
    }
    if (m_updater == nullptr) {
        m_updater = new UpdateChecker(this);
        connect(m_updater, &UpdateChecker::finished, this, [this](const UpdateInfo& info) {
            m_updateChecking = false;
            if (m_checkUpdate != nullptr) {
                m_checkUpdate->setEnabled(true);
            }
            if (m_updateStatus == nullptr) {
                return;
            }
            if (!info.ok) {
                m_updateStatus->setText(m_updateAutomatic
                                            ? QStringLiteral("自动检查没成功，稍后可以在设置里手动检查。")
                                            : QStringLiteral("检查失败：%1。").arg(info.error));
                return;
            }
            const QString current = QString::fromLatin1(app::VERSION);
            if (info.newer) {
                m_updateStatus->setText(QStringLiteral("发现新版本 %1（当前 v%2）。")
                                            .arg(info.tag, current));
                if (m_updateAutomatic) {
                    emit updateFound(info);
                } else {
                    auto* dialog = new UpdateDialog(this, m_config, info);
                    dialog->setAttribute(Qt::WA_DeleteOnClose);
                    dialog->show();
                    dialog->raise();
                    dialog->activateWindow();
                }
            } else {
                m_updateStatus->setText(QStringLiteral("已是最新版本（v%1）；发布页最新为 %2。")
                                            .arg(current, info.tag));
            }
        });
    }
    m_updater->check();
}

void SettingsPage::pickBackground() {
    const QString start = QStandardPaths::writableLocation(QStandardPaths::PicturesLocation);
    const QString source = QFileDialog::getOpenFileName(this, QStringLiteral("选择工作台背景"), start,
                                                        QStringLiteral("图片 (*.png *.jpg *.jpeg *.webp *.bmp)"));
    if (source.isEmpty()) {
        return;
    }

    QImageReader reader(source);
    reader.setAutoTransform(true);
    if (!reader.canRead() || !reader.size().isValid()) {
        m_hint->setText(QStringLiteral("这张图读不出来，换一张 PNG / JPG / WebP 试试。"));
        return;
    }

    QDir().mkpath(paths::backgroundDir());
    const QString suffix = QFileInfo(source).suffix().toLower();
    const QString destination = QDir(paths::backgroundDir())
                                    .filePath(QStringLiteral("background.%1")
                                                  .arg(suffix.isEmpty() ? QStringLiteral("png") : suffix));
    const QString sourceAbs = QFileInfo(source).absoluteFilePath();
    const QString destinationAbs = QFileInfo(destination).absoluteFilePath();

    if (sourceAbs.compare(destinationAbs, Qt::CaseInsensitive) != 0) {
        const QFileInfoList oldFiles = QDir(paths::backgroundDir()).entryInfoList(
            {QStringLiteral("background.*")}, QDir::Files);
        for (const QFileInfo& file : oldFiles) {
            if (file.absoluteFilePath().compare(sourceAbs, Qt::CaseInsensitive) != 0) {
                QFile::remove(file.absoluteFilePath());
            }
        }
        if (!QFile::copy(sourceAbs, destination)) {
            m_hint->setText(QStringLiteral("复制图片失败：%1").arg(QDir::toNativeSeparators(destination)));
            return;
        }
    }

    m_config->set(QStringLiteral("workbench.background"), QDir::fromNativeSeparators(destination));
    m_config->save();
    refresh();
    emit settingsChanged();
    m_hint->setText(QStringLiteral("背景已保存，立即生效。"));
}

void SettingsPage::resetBackground() {
    m_config->set(QStringLiteral("workbench.background"), QString());
    m_config->save();

    const QFileInfoList oldFiles = QDir(paths::backgroundDir()).entryInfoList(
        {QStringLiteral("background.*")}, QDir::Files);
    for (const QFileInfo& file : oldFiles) {
        QFile::remove(file.absoluteFilePath());
    }

    refresh();
    emit settingsChanged();
    m_hint->setText(QStringLiteral("已恢复内置奶娃背景。"));
}

void SettingsPage::refresh() {
    m_syncing = true;
    m_userName->setText(m_config->getString(QStringLiteral("workbench.user_name"), QStringLiteral("书写晴天")));
    m_autostart->setChecked(autostart::isEnabled());

    const int closeIndex = m_closeAction->findData(m_config->getString(QStringLiteral("workbench.close_action"),
                                                                       QStringLiteral("destroy_ui")));
    m_closeAction->setCurrentIndex(closeIndex >= 0 ? closeIndex : 0);

    const int startIndex = m_startPage->findData(m_config->getString(QStringLiteral("workbench.start_page"),
                                                                      QStringLiteral("overview")));
    m_startPage->setCurrentIndex(startIndex >= 0 ? startIndex : 0);

    const int themeIndex = m_theme->findData(m_config->getString(QStringLiteral("workbench.theme"),
                                                                  QStringLiteral("dark")));
    m_theme->setCurrentIndex(themeIndex >= 0 ? themeIndex : 0);
    m_mica->setChecked(m_config->getBool(QStringLiteral("workbench.mica"), false));

    const QString background = m_config->getString(QStringLiteral("workbench.background"));
    const bool hasPath = !background.isEmpty();
    const bool exists = hasPath && QFileInfo::exists(background);
    if (!hasPath) {
        m_backgroundName->setText(QStringLiteral("奶娃默认背景"));
        m_backgroundName->setToolTip(QStringLiteral("内置奶娃背景；点“选择图片…”可以换成自己的图。"));
    } else if (!exists) {
        m_backgroundName->setText(QStringLiteral("图片不存在"));
        m_backgroundName->setToolTip(QDir::toNativeSeparators(background));
    } else {
        m_backgroundName->setText(QFileInfo(background).fileName());
        m_backgroundName->setToolTip(QDir::toNativeSeparators(background));
    }
    m_resetBackground->setEnabled(hasPath);
    m_backgroundDim->setEnabled(!hasPath || exists);

    const int dim = qBound(0, m_config->getInt(QStringLiteral("workbench.background_dim"), 45), 90);
    m_backgroundDim->setValue(dim);
    m_backgroundDimValue->setText(QStringLiteral("%1%").arg(dim));

    const int clipMax = qBound(100, m_config->getInt(QStringLiteral("clipboard.max_items"), 2000), 20000);
    m_clipMax->setValue(clipMax);
    const int hotkeyMode = m_hotkeyMode->findData(
        m_config->getBool(QStringLiteral("clipboard.hotkey_enabled"), true));
    m_hotkeyMode->setCurrentIndex(hotkeyMode >= 0 ? hotkeyMode : 0);
    m_clipOcr->setChecked(m_config->getBool(QStringLiteral("clipboard.ocr_images"), true));
    m_ballMenu->setChecked(m_config->getBool(QStringLiteral("clipboard.ball_menu"), true));
    m_clipPlain->setChecked(m_config->getBool(QStringLiteral("clipboard.plain_text_paste"), true));
    m_hotkeyEdit->setKeySequence(QKeySequence::fromString(
        m_config->getString(QStringLiteral("clipboard.hotkey"), QStringLiteral("Ctrl+Alt+V")),
        QKeySequence::PortableText));
    const int targetIndex = m_hotkeyTarget->findData(
        m_config->getString(QStringLiteral("clipboard.hotkey_target"), QStringLiteral("small")));
    m_hotkeyTarget->setCurrentIndex(targetIndex >= 0 ? targetIndex : 0);
    const int positionIndex = m_popupPosition->findData(
        m_config->getString(QStringLiteral("clipboard.popup_position"), QStringLiteral("mouse")));
    m_popupPosition->setCurrentIndex(positionIndex >= 0 ? positionIndex : 0);
    m_syncing = false;
    updateHotkeyState();

    const QString pending = m_config->getString(QStringLiteral("update.pending_version"));
    if (pending.isEmpty() || m_updatePending == nullptr) {
        if (m_updatePending != nullptr) {
            m_updatePending->clear();
            m_updatePending->setVisible(false);
        }
        return;
    }
    auto parseVersion = [](QString text) {
        text = text.trimmed();
        if (text.startsWith(QLatin1Char('v'), Qt::CaseInsensitive)) {
            text.remove(0, 1);
        }
        return QVersionNumber::fromString(text);
    };
    const QVersionNumber pendingVersion = parseVersion(pending);
    const QVersionNumber currentVersion = parseVersion(QString::fromLatin1(app::VERSION));
    if (pendingVersion.isNull() || (!currentVersion.isNull() && currentVersion >= pendingVersion)) {
        m_config->set(QStringLiteral("update.pending_version"), QString());
        m_config->save();
        m_updatePending->clear();
        m_updatePending->setVisible(false);
        return;
    }
    m_updatePending->setText(QStringLiteral("上次更新到 %1 没有装完。可以点“检查更新”再试，或者打开发布页手动下载。")
                                 .arg(pending));
    m_updatePending->setVisible(true);
}

QWidget* SettingsPage::takeClipboardPanel() {
    if (m_clipboardPanel == nullptr) {
        return nullptr;
    }
    QWidget* panel = m_clipboardPanel;
    m_clipboardPanel = nullptr;
    if (panel->parentWidget() != nullptr && panel->parentWidget()->layout() != nullptr) {
        panel->parentWidget()->layout()->removeWidget(panel);
    }
    panel->setParent(nullptr);
    return panel;
}

void SettingsPage::scrollToClipboard() {
    if (m_clipboardPanel == nullptr || m_scroll == nullptr || m_clipMax == nullptr
        || m_scroll->widget() == nullptr) {
        return;
    }
    // 备忘：截图和跳转时把剪贴板面板送到上方，而不是只保证控件露一角。
    const int y = m_clipMax->mapTo(m_scroll->widget(), QPoint(0, 0)).y();
    m_scroll->verticalScrollBar()->setValue(qMax(0, y - 110));
}

void SettingsPage::applyClipLimit() {
    if (m_syncing) {
        return;
    }
    const int limit = qBound(100, m_clipMax->value(), 20000);
    m_config->set(QStringLiteral("clipboard.max_items"), limit);
    m_config->save();
    m_hint->setText(QStringLiteral("剪贴板上限已改为 %1 条，超出时会先清理最旧的非收藏记录。").arg(limit));
    emit clipboardSettingsChanged();
}

void SettingsPage::saveHotkey() {
    if (m_syncing) {
        return;
    }
    QString sequence = m_hotkeyEdit->keySequence().toString(QKeySequence::PortableText).trimmed();
    if (sequence.isEmpty()) {
        sequence = QStringLiteral("Ctrl+Alt+V");
        m_syncing = true;
        m_hotkeyEdit->setKeySequence(QKeySequence(sequence));
        m_syncing = false;
    }
    QString target = m_hotkeyTarget->currentData().toString();
    if (target.isEmpty()) {
        target = QStringLiteral("small");
    }
    QString position = m_popupPosition->currentData().toString();
    if (position.isEmpty()) {
        position = QStringLiteral("mouse");
    }
    const bool enabled = m_hotkeyMode->currentData().toBool();
    m_config->set(QStringLiteral("clipboard.hotkey_enabled"), enabled);
    m_config->set(QStringLiteral("clipboard.hotkey"), sequence);
    m_config->set(QStringLiteral("clipboard.hotkey_target"), target);
    m_config->set(QStringLiteral("clipboard.popup_position"), position);
    m_config->save();

    m_hotkeyRegistered = false;
    m_hotkeyDetail.clear();
    updateHotkeyState();
    m_hint->setText(enabled ? QStringLiteral("快捷键设置已保存。")
                            : QStringLiteral("召唤快捷键已关闭，仍可从总览、侧栏或加速球右键打开剪贴板。"));
    emit clipboardSettingsChanged();
}

void SettingsPage::updateHotkeyState() {
    if (m_hotkeyState == nullptr || m_hotkeyMode == nullptr) {
        return;
    }
    const bool enabled = m_hotkeyMode->currentData().toBool();
    if (m_hotkeyEdit != nullptr) {
        m_hotkeyEdit->setEnabled(enabled);
    }
    if (m_hotkeyReset != nullptr) {
        m_hotkeyReset->setEnabled(enabled);
    }
    if (m_hotkeyTarget != nullptr) {
        m_hotkeyTarget->setEnabled(enabled);
    }

    QString text;
    QString color;
    if (!enabled) {
        text = QStringLiteral("召唤快捷键已关闭；仍可从总览、侧栏或加速球右键打开剪贴板。");
        color = theme::palette().muted.name();
    } else if (m_hotkeyRegistered) {
        text = QStringLiteral("已启用：%1").arg(m_hotkeyDetail);
        color = theme::palette().success.name();
    } else if (m_hotkeyDetail.isEmpty()) {
        text = QStringLiteral("快捷键已保存，正在注册…");
        color = theme::palette().muted.name();
    } else {
        text = QStringLiteral("未注册：%1").arg(m_hotkeyDetail);
        color = theme::palette().danger.name();
    }
    m_hotkeyState->setText(text);
    m_hotkeyState->setStyleSheet(QStringLiteral("color:%1;").arg(color));
}

void SettingsPage::setHotkeyState(bool registered, bool enabled, const QString& detail) {
    m_hotkeyRegistered = registered;
    m_hotkeyDetail = detail;
    if (m_hotkeyMode != nullptr) {
        const int index = m_hotkeyMode->findData(enabled);
        if (index >= 0 && m_hotkeyMode->currentIndex() != index) {
            m_syncing = true;
            m_hotkeyMode->setCurrentIndex(index);
            m_syncing = false;
        }
    }
    updateHotkeyState();
}
