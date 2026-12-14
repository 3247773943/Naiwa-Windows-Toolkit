// 备忘：工作台壳只做导航、托盘和页面路由；业务尽量下沉到模块页，避免主窗口越来越胖。
#include "ui/workbench_window.h"

#include "core/backup.h"
#include "core/campus_watch.h"
#include "core/clip_hotkey.h"
#include "core/clip_import.h"
#include "core/clip_store.h"
#include "core/config.h"
#include "core/memory_monitor.h"
#include "core/version.h"
#include "core/log.h"
#include "core/meminfo.h"
#include "core/theme.h"
#include "core/storage_scan.h"
#include "core/window_effects.h"
#include "services/campus.h"
#include "services/clip_listener.h"
#include "services/clip_ocr.h"
#include "services/deep_client.h"
#include "ui/background_widget.h"
#include "ui/ball_settings_dialog.h"
#include "ui/ball_page.h"
#include "ui/clean_window.h"
#include "ui/clip_popup.h"
#include "ui/clip_window.h"
#include "ui/campus_page.h"
#include "ui/converter_page.h"
#include "ui/cursor_page.h"
#include "ui/brand.h"
#include "ui/floating_ball.h"
#include "ui/nav_icon.h"
#include "ui/overview_page.h"
#include "ui/projector_page.h"
#include "ui/rounded_menu.h"
#include "ui/settings_page.h"
#include "ui/update_dialog.h"
#include "ui/simple_pages.h"
#include "ui/toast.h"

#ifdef Q_OS_WIN
#include <windows.h>
#endif

#include <QAction>
#include <QApplication>
#include <QCloseEvent>
#include <QCursor>
#include <QDateTime>
#include <QDrag>
#include <QDragEnterEvent>
#include <QDragLeaveEvent>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QMimeData>
#include <QMouseEvent>
#include <QMimeData>
#include <QEventLoop>
#include <QJsonObject>
#include <QKeySequence>
#include <QShortcut>
#include <QtConcurrent/QtConcurrentRun>
#include <QFileInfo>
#include <QFrame>
#include <QGraphicsOpacityEffect>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QParallelAnimationGroup>
#include <QPropertyAnimation>
#include <QSet>
#include <QProcess>
#include <QPushButton>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QSystemTrayIcon>
#include <QTime>
#include <QUrl>
#include <QTimer>
#include <QVBoxLayout>

#include <functional>
#include <utility>

namespace {
// 备忘：侧栏固定项既要点击跳转，也要能拖动排序/拖出移除；
// 用独立按钮而不是给 QPushButton 装事件过滤器，避免和默认点击状态打架。
class PinnedNavButton : public QPushButton {
public:
    using DropCallback = std::function<void(const QString&, const QPoint&)>;

    PinnedNavButton(const QString& text, const QString& id, DropCallback callback,
                    QWidget* parent = nullptr)
        : QPushButton(text, parent)
        , m_id(id)
        , m_callback(std::move(callback)) {
    }

protected:
    void mousePressEvent(QMouseEvent* event) override {
        if (event->button() == Qt::LeftButton) {
            m_press = event->pos();
            m_dragging = false;
            m_ignoreRelease = false;
        }
        QPushButton::mousePressEvent(event);
    }

    void mouseMoveEvent(QMouseEvent* event) override {
        if (m_id.isEmpty() || m_dragging || !(event->buttons() & Qt::LeftButton) ||
            (event->pos() - m_press).manhattanLength() < QApplication::startDragDistance()) {
            QPushButton::mouseMoveEvent(event);
            return;
        }

        m_dragging = true;
        setDown(false);
        auto* drag = new QDrag(this);
        auto* mime = new QMimeData;
        mime->setData(QStringLiteral("application/x-naiwa-pinned"), m_id.toUtf8());
        drag->setMimeData(mime);
        const QPixmap preview = grab();
        if (!preview.isNull()) {
            drag->setPixmap(preview.scaled(180, 36, Qt::KeepAspectRatio, Qt::SmoothTransformation));
            drag->setHotSpot(QPoint(drag->pixmap().width() / 2, drag->pixmap().height() / 2));
        }
        drag->exec(Qt::MoveAction);
        drag->deleteLater();
        m_dragging = false;
        m_ignoreRelease = true;
        if (m_callback) {
            m_callback(m_id, QCursor::pos());
        }
        event->accept();
    }

    void mouseReleaseEvent(QMouseEvent* event) override {
        if (m_ignoreRelease) {
            m_ignoreRelease = false;
            m_dragging = false;
            event->accept();
            return;
        }
        QPushButton::mouseReleaseEvent(event);
    }

private:
    QString m_id;
    DropCallback m_callback;
    QPoint m_press;
    bool m_dragging = false;
    bool m_ignoreRelease = false;
};
}  // namespace

WorkbenchWindow::WorkbenchWindow(Config* config, QWidget* parent)
    : QMainWindow(parent)
    , m_config(config) {
    setWindowTitle(QStringLiteral("奶娃工作台"));
    setWindowIcon(makeBrandIcon(64));
    setAcceptDrops(true);
    resize(m_config->getInt(QStringLiteral("window.width"), 1280),
           m_config->getInt(QStringLiteral("window.height"), 820));
    setMinimumSize(1080, 700);

    int clipLimit = qBound(100, m_config->getInt(QStringLiteral("clipboard.max_items"), 2000), 20000);
    if (!m_config->getBool(QStringLiteral("clipboard.max_items_migrated"), false) && clipLimit == 500) {
        // 备忘：旧版默认 500，第一次升到 2000；用户自己调过就不覆盖。
        clipLimit = 2000;
        m_config->set(QStringLiteral("clipboard.max_items"), clipLimit);
        m_config->set(QStringLiteral("clipboard.max_items_migrated"), true);
        m_config->save();
    }
    m_clipStore = new ClipStore(QString(), clipLimit,
                                m_config->getBool(QStringLiteral("clipboard.mark_sensitive"), true));
    const clip_import::Result imported = clip_import::importLegacy(m_config, m_clipStore);
    if (!imported.ok) {
        applog::warn(QStringLiteral("旧剪贴板导入失败：") + imported.message);
    }
    m_clipListener = new ClipListener(m_clipStore, m_config, this);
    m_clipOcr = new ClipOcr(m_clipStore, m_config, this);
    connect(m_clipListener, &ClipListener::imageStored, m_clipOcr, &ClipOcr::enqueue);
    connect(m_clipOcr, &ClipOcr::finished, this, [this](qint64) {
        if (m_clipPage != nullptr && m_clipPage->isVisible()) {
            m_clipPage->reload();
        }
    });
    m_clipHotkey = new ClipHotkey(this);
    connect(m_clipHotkey, &ClipHotkey::activated, this, &WorkbenchWindow::showClipboardQuick);

    theme::setMode(m_config->getString(QStringLiteral("workbench.theme"), QStringLiteral("dark")));
    buildUi();
    m_campusWatch = new CampusWatch(m_config, this);
    buildTray();
    wirePages();
    applyClipboardSettings();
    m_clipOcr->start();
    m_memoryMonitor = new MemoryMonitor(this);
    connect(m_memoryMonitor, &MemoryMonitor::sampled, this,
            [this](int percent, quint64 usedMB, quint64 totalMB) {
                handleMemorySample(percent, usedMB, totalMB);
            });
    m_memoryMonitor->start(5000);
    if (m_settingsPage != nullptr) {
        connect(m_settingsPage, &SettingsPage::clipboardSettingsChanged,
                m_clipOcr, &ClipOcr::reloadConfig);
    }
    showDefaultPage();

    // 备忘：自动重连的状态只落在校园网页那一行，不弹窗、不抢焦点。
    const auto noteReconnect = [this](const QString& result) {
        if (m_campusPage != nullptr) {
            m_campusPage->setReconnectStatus(QStringLiteral("最近一次自动重连：%1 · %2")
                                                 .arg(QTime::currentTime().toString(QStringLiteral("HH:mm")), result));
        }
    };
    connect(m_campusWatch, &CampusWatch::reconnected, this,
            [this, noteReconnect](const campus::LoginResult& result) {
                noteReconnect(QStringLiteral("成功（%1）").arg(result.message));
                if (m_tray != nullptr) {
                    m_tray->showMessage(QStringLiteral("校园网已自动重连"), result.message,
                                        QSystemTrayIcon::Information, 4000);
                }
                if (m_campusPage != nullptr) m_campusPage->refreshStatus();
            });
    connect(m_campusWatch, &CampusWatch::gaveUp, this, [this, noteReconnect](const QString& reason) {
        noteReconnect(QStringLiteral("暂停：%1").arg(reason));
        if (m_tray != nullptr) {
            m_tray->showMessage(QStringLiteral("校园网自动重连暂停"), reason,
                                QSystemTrayIcon::Warning, 6000);
        }
    });

    auto* themeTimer = new QTimer(this);
    themeTimer->setInterval(5 * 60 * 1000);
    connect(themeTimer, &QTimer::timeout, this, [this] {
        if (theme::refreshAuto()) {
            applyTheme();
        }
    });
    themeTimer->start();

    // 备忘：开机先把自己的界面搭好，几秒后安静地看一眼发布页；失败不打扰，有新版本才提示。
    if (m_config->getBool(QStringLiteral("update.auto_check"), true)) {
        const int delay = qBound(3000, m_config->getInt(QStringLiteral("update.check_delay_ms"), 8000), 10000);
        QTimer::singleShot(delay, this, [this] {
            if (m_settingsPage != nullptr) {
                m_settingsPage->checkUpdateSilently();
            }
        });
    }

    if (m_config->getBool(QStringLiteral("ball.enabled"))) {
        setBallVisible(true, false);
    }

    // 备忘：校园网自动登录只在启动时试一次；成功与否都写日志，页面切回来自会读到结果。
    if (m_config->getBool(QStringLiteral("campus.auto_login")) && campus::autoLoginReady(*m_config)) {
        QTimer::singleShot(9000, this, [this] {
            auto* watcher = new QFutureWatcher<campus::LoginResult>(this);
            connect(watcher, &QFutureWatcher<campus::LoginResult>::finished, this, [this, watcher] {
                const campus::LoginResult result = watcher->result();
                watcher->deleteLater();
                applog::info(QStringLiteral("校园网自动登录：%1").arg(result.message));
                if (m_tray != nullptr) {
                    m_tray->showMessage(result.ok ? QStringLiteral("校园网已连接")
                                                  : QStringLiteral("校园网自动登录没成功"),
                                        result.message, QSystemTrayIcon::Information, 4000);
                }
                if (m_campusPage != nullptr) {
                    m_campusPage->refreshStatus();
                }
                // 自动登录先跑完，再让自动重连接手，避免两边同时切 WiFi。
                QTimer::singleShot(10000, this, [this] {
                    if (m_campusWatch != nullptr) m_campusWatch->start();
                });
            });
            Config* config = m_config;
            watcher->setFuture(QtConcurrent::run([config] { return campus::runOnce(config, false); }));
        });
    } else {
        QTimer::singleShot(10000, this, [this] {
            if (m_campusWatch != nullptr) m_campusWatch->start();
        });
    }

    QTimer::singleShot(0, this, [this] {
        const bool mica = m_config->getBool(QStringLiteral("workbench.mica"), false)
            && m_config->getString(QStringLiteral("workbench.background")).isEmpty();
        window_effects::apply(this, mica, theme::isDark());
    });
}

WorkbenchWindow::~WorkbenchWindow() {
    if (m_memoryMonitor != nullptr) {
        m_memoryMonitor->stop();
    }
    if (m_campusWatch != nullptr) {
        m_campusWatch->stop();
        m_campusWatch = nullptr;
    }
    if (m_ball != nullptr) {
        m_ball->savePosition();
        delete m_ball;
        m_ball = nullptr;
    }
    if (m_clipPopup != nullptr) {
        delete m_clipPopup;
        m_clipPopup = nullptr;
    }
    if (m_clipHotkey != nullptr) {
        delete m_clipHotkey;
        m_clipHotkey = nullptr;
    }
    if (m_clipListener != nullptr) {
        m_clipListener->stop();
        delete m_clipListener;
        m_clipListener = nullptr;
    }
    delete m_clipStore;
    m_clipStore = nullptr;
}

QPushButton* WorkbenchWindow::makeNavButton(const QString& id, const QString& text) {
    auto* button = new QPushButton(text, this);
    button->setObjectName(QStringLiteral("NavButton"));
    button->setCheckable(true);
    button->setCursor(Qt::PointingHandCursor);
    button->setMinimumHeight(42);
    button->setProperty("fullText", text);
    button->setIcon(makeNavIcon(id, theme::palette().muted, theme::palette().accent));
    button->setIconSize(QSize(18, 18));
    button->setToolTip(text);
    connect(button, &QPushButton::clicked, this, [this, id] { showPage(id); });
    m_navButtons.insert(id, button);
    return button;
}

void WorkbenchWindow::buildUi() {
    m_background = new BackgroundWidget(this);
    auto* root = m_background;
    setCentralWidget(root);

    auto* layout = new QHBoxLayout(root);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    m_sidebar = new QFrame(root);
    m_sidebar->setObjectName(QStringLiteral("Sidebar"));
    m_sidebar->setFixedWidth(272);
    m_sideLayout = new QVBoxLayout(m_sidebar);
    m_sideLayout->setContentsMargins(18, 20, 18, 18);
    m_sideLayout->setSpacing(6);

    auto* brandRow = new QHBoxLayout;
    auto* icon = new QLabel(m_sidebar);
    icon->setPixmap(makeBrandPixmap(44));
    icon->setFixedSize(44, 44);
    brandRow->addWidget(icon);
    m_brandTextBox = new QWidget(m_sidebar);
    auto* brandText = new QVBoxLayout(m_brandTextBox);
    brandText->setContentsMargins(0, 0, 0, 0);
    brandText->setSpacing(0);
    auto* brandTitle = new QLabel(QStringLiteral("奶娃工作台"), m_brandTextBox);
    brandTitle->setObjectName(QStringLiteral("BrandTitle"));
    brandText->addWidget(brandTitle);
    auto* brandSub = new QLabel(QStringLiteral("NAIWA WORKBENCH"), m_brandTextBox);
    brandSub->setObjectName(QStringLiteral("BrandSub"));
    brandText->addWidget(brandSub);
    brandRow->addWidget(m_brandTextBox, 1);

    m_collapseButton = new QPushButton(QStringLiteral("«"), m_sidebar);
    m_collapseButton->setObjectName(QStringLiteral("SidebarToggle"));
    m_collapseButton->setCursor(Qt::PointingHandCursor);
    m_collapseButton->setFixedSize(28, 28);
    m_collapseButton->setFocusPolicy(Qt::NoFocus);
    m_collapseButton->setToolTip(QStringLiteral("收起侧栏"));
    connect(m_collapseButton, &QPushButton::clicked, this, &WorkbenchWindow::toggleSidebar);
    brandRow->addWidget(m_collapseButton, 0, Qt::AlignTop);
    m_sideLayout->addLayout(brandRow);

    m_brandVersion = new QLabel(QStringLiteral("v%1 · W5.1").arg(QString::fromLatin1(app::VERSION)), m_sidebar);
    m_brandVersion->setObjectName(QStringLiteral("BrandVersion"));
    m_sideLayout->addWidget(m_brandVersion);
    m_sideLayout->addSpacing(16);

    m_sideLayout->addWidget(makeNavButton(QStringLiteral("overview"), QStringLiteral("总览")));
    m_sideLayout->addSpacing(10);
    m_pinnedLabel = new QLabel(QStringLiteral("固定"), m_sidebar);
    m_pinnedLabel->setObjectName(QStringLiteral("Faint"));
    m_sideLayout->addWidget(m_pinnedLabel);

    m_pinnedHost = new QWidget(m_sidebar);
    m_pinnedHost->setAcceptDrops(true);
    m_pinnedHost->installEventFilter(this);
    m_pinnedLayout = new QVBoxLayout(m_pinnedHost);
    m_pinnedLayout->setContentsMargins(0, 0, 0, 0);
    m_pinnedLayout->setSpacing(4);
    m_sideLayout->addWidget(m_pinnedHost);
    m_pinDropLine = new QFrame(m_pinnedHost);
    m_pinDropLine->setObjectName(QStringLiteral("PinDropLine"));
    m_pinDropLine->setFixedHeight(2);
    m_pinDropLine->hide();
    m_sideLayout->addStretch();
    m_sideLayout->addWidget(makeNavButton(QStringLiteral("settings"), QStringLiteral("设置与关于")));

    m_sidebarFooter = new QLabel(QStringLiteral("书写晴天 · 奶娃黄\n本地运行 · 校园网/更新联网"), m_sidebar);
    m_sidebarFooter->setObjectName(QStringLiteral("Tiny"));
    m_sidebarFooter->setWordWrap(true);
    m_sidebarFooter->setToolTip(QStringLiteral("所有功能都在本机运行；只有连接校园网和检查更新会联网。"));
    m_sideLayout->addWidget(m_sidebarFooter);

    auto* content = new QWidget(root);
    auto* contentLayout = new QVBoxLayout(content);
    contentLayout->setContentsMargins(0, 0, 0, 0);
    contentLayout->setSpacing(0);

    m_backBar = new QWidget(content);
    auto* backLayout = new QHBoxLayout(m_backBar);
    backLayout->setContentsMargins(28, 10, 28, 0);
    backLayout->setSpacing(0);
    m_backButton = new QPushButton(QStringLiteral("←  返回"), m_backBar);
    m_backButton->setObjectName(QStringLiteral("BackButton"));
    m_backButton->setCursor(Qt::PointingHandCursor);
    m_backButton->setFixedHeight(26);
    m_backButton->setToolTip(QStringLiteral("返回上一页（Esc）"));
    connect(m_backButton, &QPushButton::clicked, this, &WorkbenchWindow::goBack);
    backLayout->addWidget(m_backButton);
    backLayout->addStretch(1);
    contentLayout->addWidget(m_backBar);

    m_stack = new QStackedWidget(content);
    contentLayout->addWidget(m_stack, 1);
    layout->addWidget(m_sidebar);
    layout->addWidget(content, 1);

    auto* backShortcut = new QShortcut(QKeySequence(Qt::Key_Escape), this);
    connect(backShortcut, &QShortcut::activated, this, &WorkbenchWindow::goBack);
    m_backBar->setVisible(false);

    m_dropOverlay = new QFrame(root);
    m_dropOverlay->setObjectName(QStringLiteral("WorkbenchDropOverlay"));
    m_dropOverlay->setAttribute(Qt::WA_TransparentForMouseEvents);
    auto* overlayLayout = new QVBoxLayout(m_dropOverlay);
    overlayLayout->setContentsMargins(24, 24, 24, 24);
    overlayLayout->addStretch();
    m_dropOverlayLabel = new QLabel(QStringLiteral("松手放到文件转换"), m_dropOverlay);
    m_dropOverlayLabel->setAlignment(Qt::AlignCenter);
    m_dropOverlayLabel->setAttribute(Qt::WA_TransparentForMouseEvents);
    overlayLayout->addWidget(m_dropOverlayLabel);
    overlayLayout->addStretch();
    m_dropOverlay->hide();

    m_overview = new OverviewPage(m_config, m_stack);
    m_pages.insert(QStringLiteral("overview"), m_overview);
    m_stack->addWidget(m_overview);

    m_ballPage = new BallPage(m_config, m_stack);
    m_pages.insert(QStringLiteral("ball"), m_ballPage);
    m_stack->addWidget(m_ballPage);

    m_ballDialog = new BallSettingsDialog(m_config, deep_client::diagnose(), m_stack);
    m_ballDialog->prepareAsPage();
    // 备忘：QDialog 转成页面后，窗口显示时会忽略自己已被隐藏的状态，非当前页也会露出来
    // （就是文件转换页那条 560x30 的黑杠）。外面套一层普通 QWidget 当页面，
    // 可见性交给 QStackedWidget 管，QDialog 只在容器里排布。
    auto* ballSettingsPage = new QWidget(m_stack);
    auto* ballSettingsLayout = new QVBoxLayout(ballSettingsPage);
    ballSettingsLayout->setContentsMargins(0, 0, 0, 0);
    ballSettingsLayout->setSpacing(0);
    ballSettingsLayout->addWidget(m_ballDialog);
    m_pages.insert(QStringLiteral("ball-settings"), ballSettingsPage);
    m_stack->addWidget(ballSettingsPage);

    m_cleanPage = new CleanWindow(m_config, m_stack);
    m_pages.insert(QStringLiteral("clean"), m_cleanPage);
    m_stack->addWidget(m_cleanPage);

    m_clipPage = new ClipWindow(m_clipStore, m_clipListener, m_stack);
    m_pages.insert(QStringLiteral("clipboard"), m_clipPage);
    m_stack->addWidget(m_clipPage);

    m_cursorPage = new CursorPage(m_config, m_stack);
    m_pages.insert(QStringLiteral("cursor"), m_cursorPage);
    m_stack->addWidget(m_cursorPage);

    m_campusPage = new CampusPage(m_config, m_stack);
    m_pages.insert(QStringLiteral("network"), m_campusPage);
    m_stack->addWidget(m_campusPage);

    m_projectorPage = new ProjectorPage(m_config, m_stack);
    m_pages.insert(QStringLiteral("projector"), m_projectorPage);
    m_stack->addWidget(m_projectorPage);

    m_converterPage = new ConverterPage(m_config, m_stack);
    m_pages.insert(QStringLiteral("converter"), m_converterPage);
    m_stack->addWidget(m_converterPage);

    m_settingsPage = new SettingsPage(m_config, m_clipStore, m_stack);
    m_pages.insert(QStringLiteral("settings"), m_settingsPage);
    connect(m_settingsPage, &SettingsPage::restoreRequested, this, &WorkbenchWindow::restoreBackup);
    m_stack->addWidget(m_settingsPage);

    // 提醒（界面）：剪贴板的上限和快捷键只属于剪贴板，设置面板从设置页搬到剪贴板页。
    m_clipPage->adoptSettingsPanel(m_settingsPage->takeClipboardPanel());

    rebuildPinnedNav();
    applySidebar();
    applyBackground();
}

void WorkbenchWindow::ensureUi() {
    if (m_stack != nullptr) {
        return;
    }
    buildUi();
    wirePages();
    applyClipboardSettings();
    setBallVisible(m_config->getBool(QStringLiteral("ball.enabled")), false);
    showDefaultPage();
    if (m_campusWatch != nullptr) m_campusWatch->start();
}

void WorkbenchWindow::destroyUi() {
    if (m_stack == nullptr) {
        return;
    }
    if (m_projectorPage != nullptr) {
        m_projectorPage->shutdown();
    }
    if (m_campusWatch != nullptr) m_campusWatch->stop();
    QWidget* root = takeCentralWidget();
    delete root;
    m_background = nullptr;
    m_stack = nullptr;
    m_sidebar = nullptr;
    m_sideLayout = nullptr;
    m_brandTextBox = nullptr;
    m_brandVersion = nullptr;
    m_pinnedLabel = nullptr;
    m_pinnedHost = nullptr;
    m_pinnedLayout = nullptr;
    m_pinnedHint = nullptr;
    m_collapseButton = nullptr;
    m_sidebarFooter = nullptr;
    m_backBar = nullptr;
    m_backButton = nullptr;
    m_currentPage.clear();
    m_history.clear();
    m_pinnedButtons.clear();
    m_dropOverlay = nullptr;
    m_dropOverlayLabel = nullptr;
    m_ballDialog = nullptr;
    m_overview = nullptr;
    m_ballPage = nullptr;
    m_cursorPage = nullptr;
    m_campusPage = nullptr;
    m_projectorPage = nullptr;
    m_converterPage = nullptr;
    m_clipPage = nullptr;
    m_settingsPage = nullptr;
    m_pages.clear();
    m_navButtons.clear();
    applog::info(QStringLiteral("工作台界面已销毁，进程留在托盘"));
}

void WorkbenchWindow::wirePages() {
    connect(m_overview, &OverviewPage::boostRequested, this, &WorkbenchWindow::runBoost);
    connect(m_overview, &OverviewPage::ballRequested, this, [this] { setBallVisible(true, true); });
    connect(m_overview, &OverviewPage::moduleRequested, this, [this](const QString& id) {
        showPage(id == QStringLiteral("settings") ? QStringLiteral("settings") : id);
    });
    connect(m_overview, &OverviewPage::pinsChanged, this, &WorkbenchWindow::rebuildPinnedNav);
    connect(m_overview, &OverviewPage::moduleDragged, this,
            [this](const QString& id, const QPoint& globalPos) {
                handleModuleDrop(id, globalPos, false);
            });
    connect(m_overview, &OverviewPage::diskRequested, this, [this] { showPage(QStringLiteral("clean")); });
    connect(m_overview, &OverviewPage::clipboardRequested, this,
            [this] { showPage(QStringLiteral("clipboard")); });
    connect(m_overview, &OverviewPage::updateRequested, this, [this] {
        showPage(QStringLiteral("settings"));
        if (m_settingsPage != nullptr) m_settingsPage->checkUpdate();
    });

    connect(m_ballPage, &BallPage::boostRequested, this, &WorkbenchWindow::runBoost);
    connect(m_ballPage, &BallPage::deepBoostRequested, this, &WorkbenchWindow::runDeepBoost);
    connect(m_ballPage, &BallPage::serviceActionRequested, this, &WorkbenchWindow::handleServiceAction);
    connect(m_ballPage, &BallPage::ballToggled, this, [this](bool enabled) {
        setBallVisible(enabled, true);
    });
    connect(m_ballPage, &BallPage::openSettingsRequested, this, &WorkbenchWindow::openBallSettings);

    connect(m_ballDialog, &BallSettingsDialog::animationRequested, this, [this](const QString& name) {
        if (m_ball != nullptr) {
            m_ball->startAnimation(name);
        }
    });
    connect(m_ballDialog, &BallSettingsDialog::settingsChanged, this, [this] {
        if (m_ball != nullptr) {
            m_ball->applySettings();
        }
        if (m_ballPage != nullptr) {
            m_ballPage->refresh();
        }
        if (m_overview != nullptr) {
            m_overview->reload();
        }
    });
    connect(m_ballDialog, &BallSettingsDialog::serviceActionRequested, this, &WorkbenchWindow::handleServiceAction);

    connect(m_settingsPage, &SettingsPage::settingsChanged, this, [this] {
        applyTheme();
        m_ballPage->refresh();
        m_overview->reload();
    });
    connect(m_settingsPage, &SettingsPage::clipboardSettingsChanged,
            this, &WorkbenchWindow::applyClipboardSettings);
    connect(m_settingsPage, &SettingsPage::updateFound, this,
            [this](const UpdateInfo& info) {
                if (m_config->getString(QStringLiteral("update.skipped_version")) == info.tag) {
                    return;
                }
                // 启动时如果缩在托盘里，不硬把窗口拽出来，先让托盘气泡说一声。
                if (!isVisible() || isMinimized()) {
                    if (m_tray != nullptr) {
                        m_tray->showMessage(QStringLiteral("奶娃工作台有新版本"),
                                            QStringLiteral("%1 已经可以下载了，打开工作台就能看到。").arg(info.tag),
                                            QSystemTrayIcon::Information, 8000);
                    }
                    return;
                }
                auto* dialog = new UpdateDialog(this, m_config, info);
                dialog->setAttribute(Qt::WA_DeleteOnClose);
                dialog->show();
                dialog->raise();
                dialog->activateWindow();
            });

    connect(m_campusPage, &CampusPage::reconnectToggled, this, [this](bool enabled) {
        if (m_campusWatch == nullptr) return;
        if (enabled) {
            m_campusWatch->reloadFromConfig();
            m_campusWatch->start();
        } else {
            m_campusWatch->stop();
        }
    });
    connect(m_campusPage, &CampusPage::manualConnectStarted, this, [this] {
        if (m_campusWatch != nullptr) m_campusWatch->pauseFor(60);
    });
}

void WorkbenchWindow::updatePinnedEmptyHint() {
    if (m_pinnedHint == nullptr) return;
    const theme::Palette p = theme::palette();
    m_pinnedHint->setStyleSheet(theme::style(QStringLiteral(
        "QLabel#PinnedEmptyHint { background: {accentSoft}; border: 1px dashed {accent}; border-radius: 12px; }")));
    m_pinnedHint->setText(QStringLiteral(
        "<div style=\"font-size:34px;font-weight:300;line-height:1;color:%1;\">＋</div>"
        "<div style=\"font-size:17px;font-weight:700;margin-top:4px;color:%1;\">把卡片拖到这里</div>"
        "<div style=\"font-size:11px;margin-top:8px;line-height:1.6;color:%2;\">右键总览卡片也能固定<br/>拖出侧栏取消固定</div>")
                              .arg(p.accent.name(), p.muted.name()));
}

void WorkbenchWindow::applyTheme() {
    theme::setMode(m_config->getString(QStringLiteral("workbench.theme"), QStringLiteral("dark")));
    qApp->setStyleSheet(theme::styleSheet());
    const theme::Palette palette = theme::palette();
    for (auto it = m_navButtons.begin(); it != m_navButtons.end(); ++it) {
        it.value()->setIcon(makeNavIcon(it.key(), palette.muted, palette.accent));
    }
    for (auto it = m_pinnedButtons.begin(); it != m_pinnedButtons.end(); ++it) {
        it.value()->setIcon(makeNavIcon(it.key(), palette.muted, palette.accent));
    }
    if (m_pinDropLine != nullptr) {
        m_pinDropLine->setStyleSheet(QStringLiteral("background:%1;border-radius:1px;")
                                         .arg(palette.accent.name()));
    }
    updatePinnedEmptyHint();
    if (m_dropOverlay != nullptr) {
        m_dropOverlay->setStyleSheet(theme::style(QStringLiteral("QFrame#WorkbenchDropOverlay { background: {accentSoft}; border: 2px solid {accent}; border-radius: 12px; }")));
    }
    if (m_dropOverlayLabel != nullptr) {
        m_dropOverlayLabel->setStyleSheet(QStringLiteral("font-size:20px;font-weight:600;color:%1;").arg(palette.text.name()));
    }
    applyBackground();
    const bool mica = m_config->getBool(QStringLiteral("workbench.mica"), false)
        && m_config->getString(QStringLiteral("workbench.background")).isEmpty();
    window_effects::apply(this, mica, theme::isDark());
    for (QWidget* widget : findChildren<QWidget*>()) {
        widget->update();
    }
    update();
}

void WorkbenchWindow::applySidebar() {
    if (m_sidebar == nullptr) {
        return;
    }
    m_sidebarCollapsed = m_config->getBool(QStringLiteral("workbench.sidebar_collapsed"), false);
    m_sidebar->setFixedWidth(m_sidebarCollapsed ? 84 : 272);
    m_sideLayout->setContentsMargins(m_sidebarCollapsed ? 8 : 18, 20, m_sidebarCollapsed ? 8 : 18, 18);
    m_brandTextBox->setVisible(!m_sidebarCollapsed);
    m_brandVersion->setVisible(!m_sidebarCollapsed);
    m_sidebarFooter->setVisible(!m_sidebarCollapsed);
    m_pinnedLabel->setVisible(!m_sidebarCollapsed);
    if (m_pinnedHint != nullptr) {
        m_pinnedHint->setVisible(!m_sidebarCollapsed);
        updatePinnedEmptyHint();
    }
    m_collapseButton->setText(m_sidebarCollapsed ? QStringLiteral("»") : QStringLiteral("«"));
    m_collapseButton->setToolTip(m_sidebarCollapsed ? QStringLiteral("展开侧栏") : QStringLiteral("收起侧栏"));

    const auto compact = [this](QPushButton* button) {
        const QString full = button->property("fullText").toString();
        button->setText(m_sidebarCollapsed ? QString() : full);
        button->setToolTip(full);
    };
    for (QPushButton* button : m_navButtons) {
        compact(button);
    }
    for (QPushButton* button : m_pinnedButtons) {
        compact(button);
    }
}

void WorkbenchWindow::updatePinDropLine() {
    if (m_pinDropLine == nullptr || m_pinnedHost == nullptr || m_pinDragId.isEmpty()) {
        return;
    }
    const int index = pinnedDropIndex(m_pinDragId, QCursor::pos());
    int y = m_pinnedHost->height() - 4;
    int seen = 0;
    for (int i = 0; i < m_pinnedLayout->count(); ++i) {
        QWidget* widget = m_pinnedLayout->itemAt(i)->widget();
        if (widget == nullptr || widget == m_pinnedHint || widget == m_pinDropLine
            || widget == m_pinnedButtons.value(m_pinDragId)) {
            continue;
        }
        if (seen == index) {
            y = widget->geometry().top() - 3;
            break;
        }
        ++seen;
    }
    m_pinDropLine->setGeometry(4, qBound(0, y, qMax(0, m_pinnedHost->height() - 2)),
                               qMax(0, m_pinnedHost->width() - 8), 2);
    m_pinDropLine->show();
    m_pinDropLine->raise();
}

bool WorkbenchWindow::eventFilter(QObject* watched, QEvent* event) {
    if (watched == m_pinnedHost) {
        const auto idFrom = [](const QMimeData* mime) {
            if (mime == nullptr) {
                return QString();
            }
            for (const QString& format : {QStringLiteral("application/x-naiwa-module"),
                                          QStringLiteral("application/x-naiwa-pinned")}) {
                if (mime->hasFormat(format)) {
                    return QString::fromUtf8(mime->data(format));
                }
            }
            return QString();
        };
        if (event->type() == QEvent::DragEnter) {
            auto* drag = static_cast<QDragEnterEvent*>(event);
            const QString id = idFrom(drag->mimeData());
            if (!id.isEmpty()) {
                m_pinDragId = id;
                drag->acceptProposedAction();
                updatePinDropLine();
                return true;
            }
        } else if (event->type() == QEvent::DragMove) {
            auto* drag = static_cast<QDragMoveEvent*>(event);
            if (!m_pinDragId.isEmpty()) {
                drag->acceptProposedAction();
                updatePinDropLine();
                return true;
            }
        } else if (event->type() == QEvent::DragLeave) {
            if (m_pinDropLine != nullptr) {
                m_pinDropLine->hide();
            }
            m_pinDragId.clear();
            return true;
        } else if (event->type() == QEvent::Drop) {
            auto* drop = static_cast<QDropEvent*>(event);
            if (m_pinDropLine != nullptr) {
                m_pinDropLine->hide();
            }
            m_pinDragId.clear();
            drop->acceptProposedAction();
            return true;
        }
    }
    return QMainWindow::eventFilter(watched, event);
}

void WorkbenchWindow::animatePinnedIn(QPushButton* button) {
    if (button == nullptr) {
        return;
    }
    button->setMinimumHeight(0);
    button->setMaximumHeight(0);
    auto* effect = new QGraphicsOpacityEffect(button);
    effect->setOpacity(0.0);
    button->setGraphicsEffect(effect);

    auto* group = new QParallelAnimationGroup(button);
    auto* height = new QPropertyAnimation(button, "maximumHeight", group);
    height->setDuration(180);
    height->setStartValue(0);
    height->setEndValue(42);
    height->setEasingCurve(QEasingCurve::OutCubic);
    auto* fade = new QPropertyAnimation(effect, "opacity", group);
    fade->setDuration(160);
    fade->setStartValue(0.0);
    fade->setEndValue(1.0);
    connect(group, &QParallelAnimationGroup::finished, this, [this, button] {
        if (button == nullptr) {
            return;
        }
        button->setMinimumHeight(42);
        button->setMaximumHeight(QWIDGETSIZE_MAX);
        button->setGraphicsEffect(nullptr);
    });
    group->start(QAbstractAnimation::DeleteWhenStopped);
}

void WorkbenchWindow::animatePinnedOut(QPushButton* button) {
    if (button == nullptr) {
        QTimer::singleShot(0, this, &WorkbenchWindow::rebuildPinnedNav);
        return;
    }
    button->setEnabled(false);
    button->setMinimumHeight(0);
    auto* effect = new QGraphicsOpacityEffect(button);
    effect->setOpacity(1.0);
    button->setGraphicsEffect(effect);

    auto* group = new QParallelAnimationGroup(button);
    const int startHeight = qMax(button->height(), 42);
    auto* height = new QPropertyAnimation(button, "maximumHeight", group);
    height->setDuration(160);
    height->setStartValue(startHeight);
    height->setEndValue(0);
    height->setEasingCurve(QEasingCurve::InCubic);
    auto* fade = new QPropertyAnimation(effect, "opacity", group);
    fade->setDuration(140);
    fade->setStartValue(1.0);
    fade->setEndValue(0.0);
    connect(group, &QParallelAnimationGroup::finished, this, [this, button] {
        button->hide();
        button->deleteLater();
        // 让布局先收掉这一行，再统一重建，避免按钮“跳”一下。
        QTimer::singleShot(0, this, &WorkbenchWindow::rebuildPinnedNav);
    });
    group->start(QAbstractAnimation::DeleteWhenStopped);
}

void WorkbenchWindow::rebuildPinnedNav() {
    if (m_pinnedLayout == nullptr) {
        return;
    }
    const QHash<QString, QString> labels = {
        {QStringLiteral("ball"), QStringLiteral("加速球")},
        {QStringLiteral("clean"), QStringLiteral("C 盘清理")},
        {QStringLiteral("clipboard"), QStringLiteral("剪贴板")},
        {QStringLiteral("cursor"), QStringLiteral("奶娃鼠标")},
        {QStringLiteral("network"), QStringLiteral("校园网")},
        {QStringLiteral("projector"), QStringLiteral("投屏器")},
        {QStringLiteral("converter"), QStringLiteral("文件转换")},
    };
    QStringList pinned = m_config->getString(QStringLiteral("workbench.pinned"))
                             .split(QLatin1Char(','), Qt::SkipEmptyParts);
    const int pinnedBefore = pinned.size();
    pinned.removeAll(QStringLiteral("settings"));
    if (pinned.size() != pinnedBefore) {
        m_config->set(QStringLiteral("workbench.pinned"), pinned.join(QLatin1Char(',')));
        m_config->save();
    }

    QSet<QString> before;
    for (auto it = m_pinnedButtons.constBegin(); it != m_pinnedButtons.constEnd(); ++it) {
        before.insert(it.key());
    }
    QSet<QString> afterConfig;
    for (const QString& id : pinned) {
        if (labels.contains(id)) {
            afterConfig.insert(id);
        }
    }
    const QSet<QString> removed = before - afterConfig;
    const QSet<QString> added = afterConfig - before;
    if (m_pinNavReady && removed.size() == 1 && added.isEmpty()) {
        QPushButton* leaving = m_pinnedButtons.value(*removed.constBegin());
        if (leaving != nullptr) {
            m_pinnedButtons.remove(*removed.constBegin());
            animatePinnedOut(leaving);
            return;
        }
    }

    while (QLayoutItem* item = m_pinnedLayout->takeAt(0)) {
        if (QWidget* widget = item->widget()) {
            widget->hide();
            widget->deleteLater();
        }
        delete item;
    }
    m_pinnedButtons.clear();
    m_pinnedHint = nullptr;

    for (const QString& id : pinned) {
        if (!labels.contains(id)) {
            continue;
        }
        auto* button = new PinnedNavButton(
            labels.value(id), id,
            [this](const QString& droppedId, const QPoint& globalPos) {
                handleModuleDrop(droppedId, globalPos, true);
            },
            m_pinnedHost);
        button->setObjectName(QStringLiteral("NavButton"));
        button->setCheckable(true);
        button->setCursor(Qt::PointingHandCursor);
        button->setMinimumHeight(42);
        button->setProperty("fullText", labels.value(id));
        button->setIcon(makeNavIcon(id, theme::palette().muted, theme::palette().accent));
        button->setIconSize(QSize(18, 18));
        button->setToolTip(QStringLiteral("%1\n拖动排序；拖出侧栏移除").arg(labels.value(id)));
        connect(button, &QPushButton::clicked, this, [this, id] { showPage(id); });
        // 提醒（界面）：固定项要能撤掉；右键只给这一项，不动其他固定项。
        button->setContextMenuPolicy(Qt::CustomContextMenu);
        connect(button, &QWidget::customContextMenuRequested, this, [this, id, button](const QPoint& pos) {
            RoundedMenu menu(this);
            QAction* remove = menu.addAction(QStringLiteral("从侧栏移除"));
            if (menu.exec(button->mapToGlobal(pos)) != remove) {
                return;
            }
            QStringList pins = m_config->getString(QStringLiteral("workbench.pinned"))
                                   .split(QLatin1Char(','), Qt::SkipEmptyParts);
            pins.removeAll(id);
            m_config->set(QStringLiteral("workbench.pinned"), pins.join(QLatin1Char(',')));
            m_config->save();
            rebuildPinnedNav();
            if (m_overview != nullptr) {
                m_overview->reload();
            }
        });
        m_pinnedLayout->addWidget(button);
        m_pinnedButtons.insert(id, button);
    }
    if (m_pinnedButtons.isEmpty()) {
        m_pinnedHint = new QLabel(m_pinnedHost);
        m_pinnedHint->setObjectName(QStringLiteral("PinnedEmptyHint"));
        m_pinnedHint->setWordWrap(true);
        m_pinnedHint->setAlignment(Qt::AlignCenter);
        m_pinnedHint->setTextFormat(Qt::RichText);
        m_pinnedHint->setContentsMargins(10, 16, 10, 16);
        m_pinnedHint->setMinimumHeight(148);
        m_pinnedLayout->addWidget(m_pinnedHint);
        updatePinnedEmptyHint();
    }
    if (m_pinDropLine != nullptr) {
        m_pinDropLine->raise();
    }

    if (m_pinNavReady && added.size() == 1) {
        animatePinnedIn(m_pinnedButtons.value(*added.constBegin()));
    }
    m_pinNavReady = true;
    applySidebar();
}

int WorkbenchWindow::pinnedDropIndex(const QString& draggedId, const QPoint& globalPos) const {
    if (m_sidebar == nullptr || m_pinnedLayout == nullptr) {
        return 0;
    }
    const int y = m_sidebar->mapFromGlobal(globalPos).y();
    int index = 0;
    for (int i = 0; i < m_pinnedLayout->count(); ++i) {
        QWidget* widget = m_pinnedLayout->itemAt(i)->widget();
        if (widget == nullptr || widget == m_pinnedHint) {
            continue;
        }
        if (widget == m_pinnedButtons.value(draggedId)) {
            continue;
        }
        const QPoint center = widget->mapTo(m_sidebar, widget->rect().center());
        if (y > center.y()) {
            ++index;
        } else {
            break;
        }
    }
    return index;
}

void WorkbenchWindow::handleModuleDrop(const QString& id, const QPoint& globalPos, bool fromPinned) {
    if (m_sidebar == nullptr || m_pinnedHost == nullptr || id.isEmpty()) {
        return;
    }
    const bool insideSidebar = m_sidebar->rect().contains(m_sidebar->mapFromGlobal(globalPos));
    QStringList pins = m_config->getString(QStringLiteral("workbench.pinned"))
                           .split(QLatin1Char(','), Qt::SkipEmptyParts);

    if (!insideSidebar) {
        // 卡片拖到别处不做操作；固定项拖出侧栏则取消固定。
        if (!fromPinned || !pins.contains(id)) {
            return;
        }
        pins.removeAll(id);
        m_config->set(QStringLiteral("workbench.pinned"), pins.join(QLatin1Char(',')));
        m_config->save();
        rebuildPinnedNav();
        if (m_overview != nullptr) {
            m_overview->reload();
        }
        return;
    }

    const bool wasPinned = pins.contains(id);
    pins.removeAll(id);
    const int index = pinnedDropIndex(id, globalPos);
    pins.insert(qBound(0, index, pins.size()), id);
    m_config->set(QStringLiteral("workbench.pinned"), pins.join(QLatin1Char(',')));
    m_config->save();
    rebuildPinnedNav();
    if (m_overview != nullptr) {
        m_overview->reload();
    }
    if (!wasPinned) {
        applog::info(QStringLiteral("侧栏固定：%1").arg(id));
    }
}

void WorkbenchWindow::toggleSidebar() {
    m_config->set(QStringLiteral("workbench.sidebar_collapsed"), !m_sidebarCollapsed);
    m_config->save();
    applySidebar();
}

void WorkbenchWindow::applyBackground() {
    if (m_background == nullptr) {
        return;
    }
    QString background = m_config->getString(QStringLiteral("workbench.background"));
    if (background.isEmpty()) {
        background = QStringLiteral(":/brand/naiva-background.jpg");
    }
    m_background->setBackground(background,
                                m_config->getInt(QStringLiteral("workbench.background_dim"), 45));
}

void WorkbenchWindow::buildTray() {
    if (!QSystemTrayIcon::isSystemTrayAvailable()) {
        applog::warn(QStringLiteral("系统托盘不可用，关闭窗口将直接退出"));
        return;
    }

    m_tray = new QSystemTrayIcon(this);
    m_tray->setIcon(makeBrandIcon(32));
    m_tray->setToolTip(QStringLiteral("奶娃工作台 v%1").arg(QString::fromLatin1(app::VERSION)));

    auto* menu = new RoundedMenu(this);
    const QColor trayIcon = theme::palette().text;
    auto* open = menu->addAction(makeNavIcon(QStringLiteral("overview"), trayIcon), QStringLiteral("打开工作台"));
    connect(open, &QAction::triggered, this, &WorkbenchWindow::showFromTray);

    auto* boost = menu->addAction(makeNavIcon(QStringLiteral("boost"), trayIcon), QStringLiteral("立即加速"));
    connect(boost, &QAction::triggered, this, &WorkbenchWindow::runBoost);

    auto* clip = menu->addAction(makeNavIcon(QStringLiteral("clipboard"), trayIcon), QStringLiteral("小剪切板"));
    connect(clip, &QAction::triggered, this, &WorkbenchWindow::showClipboardPopup);

    auto* cast = menu->addAction(makeNavIcon(QStringLiteral("projector"), trayIcon), QStringLiteral("投屏器"));
    connect(cast, &QAction::triggered, this, [this] {
        showPage(QStringLiteral("projector"));
        showFromTray();
    });

    menu->addSeparator();
    auto* ball = menu->addAction(makeNavIcon(QStringLiteral("ball"), trayIcon), QStringLiteral("显示悬浮球"));
    ball->setCheckable(true);
    m_trayBallAction = ball;
    connect(ball, &QAction::toggled, this, [this](bool checked) {
        setBallVisible(checked, true);
    });

    auto* settings = menu->addAction(makeNavIcon(QStringLiteral("settings"), trayIcon), QStringLiteral("设置"));
    connect(settings, &QAction::triggered, this, [this] {
        showPage(QStringLiteral("settings"));
        showFromTray();
    });

    menu->addSeparator();
    auto* quit = menu->addAction(makeNavIcon(QStringLiteral("quit"), trayIcon), QStringLiteral("退出"));
    connect(quit, &QAction::triggered, qApp, &QApplication::quit);

    m_tray->setContextMenu(menu);
    connect(m_tray, &QSystemTrayIcon::activated, this, [this](QSystemTrayIcon::ActivationReason reason) {
        if (reason == QSystemTrayIcon::DoubleClick || reason == QSystemTrayIcon::Trigger) {
            showFromTray();
        }
    });
    m_tray->show();
}

bool WorkbenchWindow::cleanBusy() const {
    return m_cleanPage != nullptr && m_cleanPage->isBusy();
}

void WorkbenchWindow::startCleanScan() {
    if (m_cleanPage != nullptr) {
        m_cleanPage->refreshAll();
    }
}

ClipPopup* WorkbenchWindow::ensureClipPopup() {
    if (m_clipStore == nullptr) {
        return nullptr;
    }
    if (m_clipPopup == nullptr) {
        // 备忘：小窗不能挂在隐藏的工作台下面，否则快捷键从托盘召唤时父窗口一隐藏，小窗也跟着不出来。
        m_clipPopup = new ClipPopup(m_clipStore, m_clipListener, nullptr);
        m_clipPopup->setPositionMode(m_config->getString(QStringLiteral("clipboard.popup_position"),
                                                         QStringLiteral("mouse")));
        connect(m_clipPopup, &ClipPopup::openFullRequested, this, [this] {
            if (m_clipPopup != nullptr) {
                m_clipPopup->hide();
            }
            showFromTray();
            showPage(QStringLiteral("clipboard"));
        });
    }
    return m_clipPopup;
}

void WorkbenchWindow::showClipboardQuick() {
    const QString target = m_config->getString(QStringLiteral("clipboard.hotkey_target"),
                                               QStringLiteral("small"));
    applog::info(QStringLiteral("[clip-hotkey] 召唤剪贴板，target=%1").arg(target));
    if (target == QStringLiteral("workbench")) {
        showFromTray();
        showPage(QStringLiteral("clipboard"));
        return;
    }
    if (ensureClipPopup() == nullptr) {
        return;
    }
    if (m_clipPopup->isVisible()) {
        m_clipPopup->hide();
        return;
    }
    m_clipPopup->popupNearCursor();
    applog::info(QStringLiteral("[clip-hotkey] 小剪切板 visible=%1")
                     .arg(m_clipPopup->isVisible() ? 1 : 0));
}

void WorkbenchWindow::showClipboardPopup() {
    // 右键菜单只开小窗，不跟随 clipboard.hotkey_target，避免把用户带到工作台页。
    if (ensureClipPopup() == nullptr) {
        return;
    }
    applog::info(QStringLiteral("[ball-menu] 打开小剪切板"));
    if (m_clipPopup->isVisible()) {
        m_clipPopup->raise();
        m_clipPopup->activateWindow();
        return;
    }
    m_clipPopup->popupNearCursor();
    applog::info(QStringLiteral("[ball-menu] 小剪切板 visible=%1")
                     .arg(m_clipPopup->isVisible() ? 1 : 0));
}

void WorkbenchWindow::restoreBackup(const QString& path) {
    if (m_clipListener != nullptr) {
        m_clipListener->stop();
    }
    if (m_clipOcr != nullptr) {
        m_clipOcr->stop();
    }
    if (m_clipStore != nullptr) {
        m_clipStore->suspend();
    }
    const backup::Result result = backup::restoreData(path);
    if (m_clipStore != nullptr) {
        m_clipStore->resume();
    }
    if (m_clipListener != nullptr) {
        m_clipListener->start();
    }
    if (m_clipOcr != nullptr) {
        m_clipOcr->start();
    }
    if (!result.ok) {
        QMessageBox::warning(this, QStringLiteral("恢复失败"), result.message);
        return;
    }
    if (m_clipPage != nullptr) {
        m_clipPage->reload();
    }
    const auto answer = QMessageBox::question(
        this, QStringLiteral("恢复完成"),
        result.message + QStringLiteral("\n\n现在重启工作台吗？"),
        QMessageBox::Yes | QMessageBox::No, QMessageBox::Yes);
    if (answer == QMessageBox::Yes) {
        QProcess::startDetached(QCoreApplication::applicationFilePath(), QStringList());
        qApp->quit();
    }
}

void WorkbenchWindow::applyClipboardSettings() {
    if (m_clipStore == nullptr) {
        return;
    }
    const int limit = qBound(100, m_config->getInt(QStringLiteral("clipboard.max_items"), 2000), 20000);
    m_clipStore->setLimits(limit, m_config->getBool(QStringLiteral("clipboard.mark_sensitive"), true));
    if (m_clipPage != nullptr) {
        m_clipPage->reload();
    }
    if (m_clipPopup != nullptr) {
        m_clipPopup->setPositionMode(m_config->getString(QStringLiteral("clipboard.popup_position"),
                                                         QStringLiteral("mouse")));
        m_clipPopup->setPlainPasteEnabled(m_config->getBool(QStringLiteral("clipboard.plain_text_paste"), true));
    }

    const bool enabled = m_config->getBool(QStringLiteral("clipboard.hotkey_enabled"), true);
    const QString sequence = m_config->getString(QStringLiteral("clipboard.hotkey"),
                                                 QStringLiteral("Ctrl+Alt+V"));
    QString error;
    bool registered = false;
    if (m_clipHotkey != nullptr) {
        registered = m_clipHotkey->configure(enabled, sequence, &error);
    }
    if (m_settingsPage != nullptr) {
        const QString detail = enabled
            ? (registered && m_clipHotkey != nullptr ? m_clipHotkey->sequenceText() : error)
            : sequence;
        m_settingsPage->setHotkeyState(registered, enabled, detail);
    }
}

void WorkbenchWindow::showPage(QString id) {
    ensureUi();
    if (!m_currentPage.isEmpty() && m_currentPage != id) {
        m_history.append(m_currentPage);
        if (m_history.size() > 30) {
            m_history.removeFirst();
        }
    }
    displayPage(id);
}

void WorkbenchWindow::openConverter(const QStringList& paths) {
    showFromTray();
    showPage(QStringLiteral("converter"));
    if (m_converterPage != nullptr && !paths.isEmpty()) {
        m_converterPage->addFiles(paths);
    }
}

void WorkbenchWindow::displayPage(QString id) {
    const QString previous = m_currentPage;
    QWidget* page = m_pages.value(id, nullptr);
    if (page == nullptr) {
        page = m_pages.value(QStringLiteral("overview"), nullptr);
        id = QStringLiteral("overview");
    }
    if (page == nullptr) {
        return;
    }
    m_stack->setCurrentWidget(page);
    m_currentPage = id;
    for (auto it = m_navButtons.begin(); it != m_navButtons.end(); ++it) {
        it.value()->setChecked(it.key() == id);
    }
    for (auto it = m_pinnedButtons.begin(); it != m_pinnedButtons.end(); ++it) {
        it.value()->setChecked(it.key() == id);
    }

    if (id == QStringLiteral("ball-settings")) {
        refreshServiceState();
    } else if (id == QStringLiteral("overview")) {
        m_overview->reload();
        refreshOverviewStats();
    } else if (id == QStringLiteral("ball")) {
        m_ballPage->refresh();
        refreshServiceState();
    } else if (id == QStringLiteral("clipboard")) {
        m_clipPage->reload();
    } else if (id == QStringLiteral("clean")) {
        // 打开页面只展示已有结果；扫描由用户点按钮触发，不自动扫盘。
    } else if (id == QStringLiteral("cursor")) {
        m_cursorPage->refreshStatus();
    } else if (id == QStringLiteral("network")) {
        m_campusPage->refreshStatus();
    } else if (id == QStringLiteral("projector")) {
        m_projectorPage->onShown();
    } else if (id == QStringLiteral("converter")) {
        m_converterPage->onShown();
    } else if (id == QStringLiteral("settings")) {
        m_settingsPage->refresh();
    }
    if (!previous.isEmpty() && previous != id) {
        fadeInPage(page);
    }
    updateBackBar();
}

void WorkbenchWindow::fadeInPage(QWidget* page) {
    if (page == nullptr || !m_config->getBool(QStringLiteral("workbench.page_animation"), true)) {
        return;
    }
#ifdef Q_OS_WIN
    BOOL animations = TRUE;
    SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &animations, 0);
    if (!animations) return;
#endif
    auto* effect = new QGraphicsOpacityEffect(page);
    page->setGraphicsEffect(effect);
    auto* animation = new QPropertyAnimation(effect, "opacity", page);
    animation->setDuration(120);
    animation->setStartValue(0.0);
    animation->setEndValue(1.0);
    animation->setEasingCurve(QEasingCurve::OutCubic);
    connect(animation, &QPropertyAnimation::finished, page, [page, effect] {
        if (page->graphicsEffect() == effect) page->setGraphicsEffect(nullptr);
    });
    animation->start(QAbstractAnimation::DeleteWhenStopped);
}

void WorkbenchWindow::showDropOverlay(bool visible) {
    if (m_dropOverlay == nullptr) return;
    if (visible) {
        m_dropOverlay->setGeometry(m_background->rect());
        m_dropOverlay->show();
        m_dropOverlay->raise();
    } else {
        m_dropOverlay->hide();
    }
}

void WorkbenchWindow::dragEnterEvent(QDragEnterEvent* event) {
    if (event->mimeData()->hasUrls()) {
        event->acceptProposedAction();
        showDropOverlay(true);
        return;
    }
    event->ignore();
}

void WorkbenchWindow::dragMoveEvent(QDragMoveEvent* event) {
    if (event->mimeData()->hasUrls()) {
        event->acceptProposedAction();
    } else {
        event->ignore();
    }
}

void WorkbenchWindow::dragLeaveEvent(QDragLeaveEvent* event) {
    Q_UNUSED(event);
    showDropOverlay(false);
}

void WorkbenchWindow::dropEvent(QDropEvent* event) {
    showDropOverlay(false);
    QStringList paths;
    for (const QUrl& url : event->mimeData()->urls()) {
        if (!url.isLocalFile()) continue;
        const QString path = url.toLocalFile();
        if (QFileInfo(path).isFile()) paths << path;
    }
    if (paths.isEmpty()) {
        event->ignore();
        return;
    }
    event->acceptProposedAction();
    openConverter(paths);
}

void WorkbenchWindow::resizeEvent(QResizeEvent* event) {
    QMainWindow::resizeEvent(event);
    if (m_dropOverlay != nullptr && m_dropOverlay->isVisible() && m_background != nullptr) {
        m_dropOverlay->setGeometry(m_background->rect());
    }
}

void WorkbenchWindow::updateBackBar() {
    if (m_backBar != nullptr) {
        m_backBar->setVisible(!m_currentPage.isEmpty() && m_currentPage != QStringLiteral("overview"));
    }
}

void WorkbenchWindow::goBack() {
    ensureUi();
    if (m_currentPage.isEmpty() || m_currentPage == QStringLiteral("overview")) {
        return;
    }
    if (m_history.isEmpty()) {
        displayPage(QStringLiteral("overview"));
        return;
    }
    const QString id = m_history.takeLast();
    displayPage(id);
}

void WorkbenchWindow::showDefaultPage() {
    ensureUi();
    m_history.clear();
    m_currentPage.clear();
    const QString id = m_config->getString(QStringLiteral("workbench.start_page"), QStringLiteral("overview"));
    displayPage(m_pages.contains(id) ? id : QStringLiteral("overview"));
}

void WorkbenchWindow::showFromTray() {
    ensureUi();
    if (isMinimized()) {
        showNormal();
    } else {
        show();
    }
    raise();
    activateWindow();
    m_overview->reload();
}

void WorkbenchWindow::setBallVisible(bool visible, bool persist) {
    if (visible) {
        if (m_ball == nullptr) {
            m_ball = new FloatingBall(m_config);
            connect(m_ball, &FloatingBall::boostRequested, this, &WorkbenchWindow::runBoost);
            connect(m_ball, &FloatingBall::deepBoostRequested, this, &WorkbenchWindow::runDeepBoost);
            connect(m_ball, &FloatingBall::openRequested, this, &WorkbenchWindow::showFromTray);
            connect(m_ball, &FloatingBall::settingsRequested, this, &WorkbenchWindow::openBallSettings);
            connect(m_ball, &FloatingBall::clipboardRequested, this, &WorkbenchWindow::showClipboardPopup);
            connect(m_ball, &FloatingBall::hideRequested, this, [this] {
                setBallVisible(false, true);
            });
        }
        m_ball->showSaved();
        m_ball->raise();
    } else if (m_ball != nullptr) {
        m_ball->hide();
    }

    if (m_ballPage != nullptr) {
        m_ballPage->setBallVisible(visible);
    }
    if (m_trayBallAction != nullptr) {
        const QSignalBlocker blocker(m_trayBallAction);
        m_trayBallAction->setChecked(visible);
    }
    if (persist) {
        m_config->set(QStringLiteral("ball.enabled"), visible);
        m_config->save();
        const QString text = visible ? QStringLiteral("悬浮球已显示。") : QStringLiteral("悬浮球已隐藏。");
        if (isVisible() && !isMinimized()) {
            Toast::notify(this, text, Toast::Info, 2000);
        } else if (m_tray != nullptr) {
            m_tray->showMessage(QStringLiteral("奶娃工作台"), text, QSystemTrayIcon::Information, 2000);
        }
    }
}

bool WorkbenchWindow::ballVisible() const {
    return m_ball != nullptr && m_ball->isVisible();
}

void WorkbenchWindow::runBoost() {
    if (m_boostRunning) {
        return;
    }
    m_lastBoostAt = QDateTime::currentMSecsSinceEpoch();
    m_boostRunning = true;
    if (m_ballPage != nullptr) {
        m_ballPage->setBusy(true);
    }

    auto* watcher = new QFutureWatcher<BoostResult>(this);
    m_normalWatcher = watcher;
    connect(watcher, &QFutureWatcher<BoostResult>::finished, this, [this, watcher] {
        const BoostResult result = watcher->result();
        if (m_normalWatcher == watcher) {
            m_normalWatcher = nullptr;
        }
        watcher->deleteLater();
        m_boostRunning = false;
        if (m_ballPage != nullptr) {
            m_ballPage->setBusy(false);
        }

        BoostOutcome outcome;
        outcome.source = QStringLiteral("normal");
        outcome.ok = result.ok();
        outcome.releasedMB = static_cast<quint64>(qMax<qint64>(0, result.freedBytes)) / (1024ULL * 1024ULL);
        outcome.processes = result.processes;
        outcome.skipped = result.skipped;
        outcome.costMs = static_cast<int>(result.elapsedMs);
        outcome.percentBefore = result.beforePercent;
        outcome.percentAfter = result.afterPercent;
        outcome.note = result.error;
        applyOutcome(outcome);
        emit boostCompleted(result);
    });
    watcher->setFuture(QtConcurrent::run([] { return ::runBoost(); }));
}

void WorkbenchWindow::runDeepBoost(const QString& strength) {
    if (m_boostRunning) {
        return;
    }
    m_lastBoostAt = QDateTime::currentMSecsSinceEpoch();
    m_boostRunning = true;
    if (m_ballPage != nullptr) {
        m_ballPage->setBusy(true);
    }
    if (m_ball != nullptr) {
        m_ball->showBoostProgress(true);
    }

    auto* watcher = new QFutureWatcher<BoostOutcome>(this);
    m_deepWatcher = watcher;
    connect(watcher, &QFutureWatcher<BoostOutcome>::finished, this, [this, watcher] {
        const BoostOutcome outcome = watcher->result();
        if (m_deepWatcher == watcher) {
            m_deepWatcher = nullptr;
        }
        watcher->deleteLater();
        m_boostRunning = false;
        if (m_ballPage != nullptr) {
            m_ballPage->setBusy(false);
        }
        applyOutcome(outcome);
        if (!outcome.isDeep() && m_ballPage != nullptr) {
            m_ballPage->showDeepNote(outcome.note);
        }
        emit boostOutcome(outcome);
        refreshServiceState();
    });
    watcher->setFuture(QtConcurrent::run([strength] { return boost_gateway::run(strength); }));
}

void WorkbenchWindow::applyOutcome(const BoostOutcome& outcome) {
    if (m_overview != nullptr) {
        m_overview->reload();
    }
    if (m_ballPage != nullptr) {
        m_ballPage->showOutcome(outcome);
    }

    if (!outcome.ok) {
        const QString message = outcome.note.isEmpty() ? QStringLiteral("未知错误") : outcome.note;
        if (m_overview != nullptr) {
            m_overview->setBoostSummary(QStringLiteral("加速失败：%1").arg(message));
        }
        applog::warn(QStringLiteral("加速失败：%1").arg(message));
        if (m_autoBoostPending) {
            m_autoBoostPending = false;
            applog::warn(QStringLiteral("自动加速没有成功：%1").arg(message));
        }
        if (m_ball != nullptr) {
            m_ball->showBoostError(outcome.isDeep());
        }
        return;
    }

    QString summary;
    if (outcome.isDeep()) {
        summary = QStringLiteral("深度加速完成：释放 %1 MB，系统缓存 -%2 MB，耗时 %3 ms")
                      .arg(outcome.releasedMB)
                      .arg(qMax(0, outcome.cacheFreedMB))
                      .arg(outcome.costMs);
    } else {
        summary = QStringLiteral("已整理 %1 个进程，释放 %2，耗时 %3 ms")
                      .arg(outcome.processes)
                      .arg(formatBytes(outcome.releasedMB * 1024ULL * 1024ULL))
                      .arg(outcome.costMs);
    }
    if (!outcome.note.isEmpty()) {
        summary += QStringLiteral("（%1）").arg(outcome.note);
    }
    if (m_overview != nullptr) {
        m_overview->setBoostSummary(summary);
    }
    applog::info(QStringLiteral("加速完成：%1").arg(summary));
    if (m_ball != nullptr) {
        m_ball->showBoostResult(outcome.releasedMB * 1024LL * 1024LL, outcome.isDeep());
    }
    if (m_autoBoostPending) {
        const int before = m_autoBoostPercent > 0 ? m_autoBoostPercent : outcome.percentBefore;
        m_autoBoostPending = false;
        if (m_tray != nullptr) {
            m_tray->showMessage(QStringLiteral("内存 %1%，已自动加速").arg(before),
                                QStringLiteral("释放了 %1 MB。").arg(outcome.releasedMB),
                                QSystemTrayIcon::Information, 5000);
        }
    }
}

void WorkbenchWindow::refreshOverviewStats() {
    if (m_overview == nullptr || m_clipStore == nullptr) return;
    const qint64 dayStart = QDateTime(QDate::currentDate(), QTime(0, 0)).toSecsSinceEpoch();
    const QVector<ClipItem> items = m_clipStore->query(QString(), false, false, QString(), QString(), 0, 2000);
    int today = 0;
    for (const ClipItem& item : items) {
        if (item.createdAt >= dayStart) ++today;
    }
    m_overview->setClipboardSummary(today, items.size(), QFileInfo(m_clipStore->dbPath()).size());
}

void WorkbenchWindow::handleMemorySample(int percent, quint64 usedMB, quint64 totalMB) {
    if (m_overview != nullptr) {
        m_overview->setMemorySample(percent, usedMB, totalMB, m_memoryMonitor->percentHistory());
    }
    if (m_ballPage != nullptr) {
        m_ballPage->setMemoryHistory(m_memoryMonitor->percentHistory(), percent, usedMB, totalMB);
    }
    if (!m_config->getBool(QStringLiteral("boost.auto_enabled"), false)) return;
    if (m_boostRunning || m_serviceBusy) return;
    const int threshold = qBound(70, m_config->getInt(QStringLiteral("boost.auto_threshold"), 85), 95);
    const int cooldown = qBound(60, m_config->getInt(QStringLiteral("boost.auto_cooldown_s"), 300), 1800);
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (!memory_policy::shouldAutoBoost(percent, m_lastBoostAt, now, m_serviceBusy, threshold,
                                       cooldown, memory_policy::userBusyFullscreen())) {
        return;
    }
    m_autoBoostPending = true;
    m_autoBoostPercent = percent;
    applog::info(QStringLiteral("内存 %1% 达到阈值，自动加速").arg(percent));
    runBoost();
}

void WorkbenchWindow::refreshServiceState() {
    const deep_client::ServiceDiagnosis state = deep_client::diagnose();
    if (m_ballPage != nullptr) {
        m_ballPage->setServiceState(state);
    }
    if (m_ballDialog != nullptr) {
        m_ballDialog->setServiceState(state);
    }
}

void WorkbenchWindow::previewBallAnimation(const QString& name) {
    setBallVisible(true, false);
    if (m_ball != nullptr) {
        m_ball->startAnimation(name);
    }
}

bool WorkbenchWindow::captureBallImage(const QString& path) {
    if (m_ball == nullptr || !m_ball->isVisible()) {
        return false;
    }
    return m_ball->grab().save(path);
}

void WorkbenchWindow::openBallSettings() {
    showFromTray();
    showPage(QStringLiteral("ball-settings"));
}

bool WorkbenchWindow::captureBallSettings(const QString& path) {
    if (m_ballDialog == nullptr) {
        return false;
    }
    showPage(QStringLiteral("ball-settings"));
    QApplication::processEvents();
    return grab().save(path);
}

void WorkbenchWindow::captureSettingsClipboard(const QString& path) {
    // 提醒（界面）：剪贴板设置已经搬进剪贴板页，截图直接给这一页，别再截设置页顶部。
    showPage(QStringLiteral("clipboard"));
    QApplication::processEvents();
    grab().save(path);
}

bool WorkbenchWindow::captureClipboardPopup(const QString& path) {
    if (m_clipPopup == nullptr) {
        showClipboardQuick();
    } else {
        m_clipPopup->popupNearCursor();
    }
    if (m_clipPopup == nullptr) {
        return false;
    }
    QEventLoop wait;
    QTimer::singleShot(180, &wait, &QEventLoop::quit);
    wait.exec();
    if (!m_clipPopup->isVisible()) {
        return false;
    }
    const bool ok = m_clipPopup->grab().save(path);
    m_clipPopup->hide();
    return ok;
}

void WorkbenchWindow::closeBallSettings() {
    showPage(QStringLiteral("ball"));
}

void WorkbenchWindow::handleServiceAction(const QString& action) {
    if (action == QStringLiteral("diagnose")) {
        refreshServiceState();
        return;
    }
    if (m_serviceBusy) {
        return;
    }
    m_serviceBusy = true;
    if (m_ballPage != nullptr) {
        m_ballPage->setServiceBusy(true);
    }

    auto* watcher = new QFutureWatcher<QJsonObject>(this);
    connect(watcher, &QFutureWatcher<QJsonObject>::finished, this, [this, watcher] {
        const QJsonObject result = watcher->result();
        watcher->deleteLater();
        m_serviceBusy = false;
        if (m_ballPage != nullptr) {
            m_ballPage->setServiceBusy(false);
        }
        refreshServiceState();

        const QString message = result.value(QStringLiteral("message")).toString();
        const bool ok = result.value(QStringLiteral("ok")).toBool();
        if (!message.isEmpty()) {
            applog::info(QStringLiteral("服务操作：%1").arg(message));
        }
    });

    watcher->setFuture(QtConcurrent::run([action]() -> QJsonObject {
        QString message;
        bool ok = false;
        if (action == QStringLiteral("install")) {
            ok = deep_client::installWithUac(&message);
        } else if (action == QStringLiteral("repair")) {
            QString uninstallMessage;
            deep_client::uninstallWithUac(&uninstallMessage);
            ok = deep_client::installWithUac(&message);
            if (ok && message.isEmpty()) {
                message = QStringLiteral("服务已修复");
            }
        } else if (action == QStringLiteral("start")) {
            ok = deep_client::tryStartService(&message);
        } else {
            message = QStringLiteral("未知服务操作：%1").arg(action);
        }
        return QJsonObject{{QStringLiteral("ok"), ok}, {QStringLiteral("message"), message}};
    }));
}

void WorkbenchWindow::closeEvent(QCloseEvent* event) {
    if (m_ball != nullptr) {
        m_ball->savePosition();
    }

    const QString action = m_config->getString(QStringLiteral("workbench.close_action"),
                                               QStringLiteral("destroy_ui"));
    if (action == QStringLiteral("quit") || m_tray == nullptr) {
        if (m_campusWatch != nullptr) m_campusWatch->stop();
        m_config->save();
        event->accept();
        qApp->quit();
        return;
    }

    event->ignore();
    hide();
    m_config->save();
    if (action == QStringLiteral("destroy_ui")) {
        // 界面销毁时悬浮球也一起收起来；配置仍是开启，下次打开工作台会再出现。
        setBallVisible(false, false);
        destroyUi();
    }
}
