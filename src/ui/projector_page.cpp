#include "ui/projector_page.h"

#include "ui/page_header.h"

#include "core/config.h"
#include "core/paths.h"
#include "core/projector_paths.h"
#include "core/theme.h"
#include "services/projector/adb_client.h"
#include "services/projector/projector_media_keys.h"
#include "services/projector/projector_session.h"
#include "services/projector/window_host.h"
#include "ui/brand.h"
#include "ui/empty_state.h"
#include "ui/projector_guide.h"
#include "ui/toast.h"

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDateTime>
#include <QDesktopServices>
#include <QEvent>
#include <QEventLoop>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QFutureWatcher>
#include <QGuiApplication>
#include <QGridLayout>
#include <QBrush>
#include <QHBoxLayout>
#include <QHideEvent>
#include <QInputDialog>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QResizeEvent>
#include <QScreen>
#include <QScrollArea>
#include <QScrollBar>
#include <QShowEvent>
#include <QSpinBox>
#include <QStandardPaths>
#include <QStringList>
#include <QThread>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>
#include <QWheelEvent>
#ifdef Q_OS_WIN
#include <windows.h>
#endif
#include <QtConcurrent>

#include <algorithm>

namespace {

constexpr int kRefreshIntervalMs = 5000;

struct DeviceSnapshot {
    QVector<projector::Device> devices;
    QString error;
};

struct WirelessOutcome {
    bool ok = false;
    QString error;
    QString serial;
    QString address;
    int port = 5555;
};

QString panelStyle(const QString& objectName) {
    return QStringLiteral("QFrame#%1 { background: %2; border: 1px solid %3; border-radius: 12px; }")
        .arg(objectName, theme::palette().surface.name(), theme::palette().border.name());
}

QString commaList(const QStringList& list) {
    return list.join(QStringLiteral("、"));
}

QString shortState(const projector::Device& device) {
    if (device.online()) return QStringLiteral("已连接");
    return projector::stateHint(device.state);
}

QString formatBattery(int battery) {
    return battery >= 0 ? QStringLiteral("电量 %1%").arg(battery) : QString();
}

// 投屏参数只应由点选改变；滚轮悬停时不要顺手改掉码率/分辨率。
class NoWheelComboBox : public QComboBox {
public:
    explicit NoWheelComboBox(QWidget* parent = nullptr)
        : QComboBox(parent) {}

protected:
    void wheelEvent(QWheelEvent* event) override { event->ignore(); }
};

}  // namespace

// 画面状态条是“实时画面”面板的一部分，不做顶层置顶窗口，避免盖住别的应用。
class ProjectorOsd : public QWidget {
public:
    explicit ProjectorOsd(QWidget* parent = nullptr)
        : QWidget(parent) {
        setObjectName(QStringLiteral("ProjectorOsd"));
        setAttribute(Qt::WA_StyledBackground, true);
        setAttribute(Qt::WA_TransparentForMouseEvents, true);
        setStyleSheet(QStringLiteral(
            "QWidget#ProjectorOsd { background: %1; border: 1px solid %2; border-radius: 9px; }"
            "QLabel { color: %3; font-size: 12px; font-weight: 600; background: transparent; }")
            .arg(theme::palette().accentSoft.name(QColor::HexArgb),
                 theme::palette().accentSoft.name(QColor::HexArgb),
                 theme::palette().text.name()));
        auto* layout = new QHBoxLayout(this);
        layout->setContentsMargins(10, 0, 10, 0);
        layout->setSpacing(10);
        layout->setSizeConstraint(QLayout::SetMinimumSize);
        m_fps = new QLabel(this);
        m_rate = new QLabel(this);
        m_total = new QLabel(this);
        layout->addWidget(m_fps);
        layout->addWidget(m_rate);
        layout->addWidget(m_total);
        setFixedHeight(28);
        setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
        setFps(0.0);
        setTraffic(0.0, 0.0);
    }

    void setFps(double fps) {
        m_fps->setText(fps > 0.5 ? QStringLiteral("%1 FPS").arg(fps, 0, 'f', 0)
                                 : QStringLiteral("— FPS"));
        adjustSize();
    }

    void setTraffic(double rate, double total) {
        m_rate->setText(rate > 0.001 ? QStringLiteral("%1 MB/s").arg(rate, 0, 'f', 1)
                                     : QStringLiteral("— MB/s"));
        m_total->setText(total > 0.001 ? QStringLiteral("%1 GB").arg(total / 1024.0, 0, 'f', 2)
                                       : QStringLiteral("— GB"));
        adjustSize();
    }

    void setFields(bool fps, bool traffic) {
        m_fps->setVisible(fps);
        m_rate->setVisible(traffic);
        m_total->setVisible(traffic);
        adjustSize();
    }

private:
    QLabel* m_fps = nullptr;
    QLabel* m_rate = nullptr;
    QLabel* m_total = nullptr;
};

// 独立窗/全屏时页内统计条看不见，用轻量浮层显示三项数值；页内仍然只用面板里的状态条。
class ProjectorOverlay : public QWidget {
public:
    explicit ProjectorOverlay()
        : QWidget(nullptr, Qt::Tool | Qt::FramelessWindowHint |
                               Qt::WindowStaysOnTopHint |
                               Qt::WindowTransparentForInput |
                               Qt::WindowDoesNotAcceptFocus) {
        setObjectName(QStringLiteral("ProjectorOverlay"));
        setAttribute(Qt::WA_StyledBackground, true);
        setAttribute(Qt::WA_TranslucentBackground, true);
        setAttribute(Qt::WA_ShowWithoutActivating, true);
        setStyleSheet(QStringLiteral(
            "QWidget#ProjectorOverlay { background: rgba(8, 9, 12, 225);"
            " border: 1px solid rgba(245, 196, 81, 170); border-radius: 10px; }"
            "QLabel { color: #F4F5F7; font-size: 12px; font-weight: 600; background: transparent; }"));
        auto* layout = new QHBoxLayout(this);
        layout->setContentsMargins(12, 0, 12, 0);
        layout->setSpacing(12);
        layout->setSizeConstraint(QLayout::SetMinimumSize);
        m_fps = new QLabel(this);
        m_rate = new QLabel(this);
        m_total = new QLabel(this);
        layout->addWidget(m_fps);
        layout->addWidget(m_rate);
        layout->addWidget(m_total);
        setFixedHeight(32);
        setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
        setFps(0.0);
        setTraffic(0.0, 0.0);
    }

    void setFps(double fps) {
        m_fps->setText(fps > 0.5 ? QStringLiteral("%1 FPS").arg(fps, 0, 'f', 0)
                                 : QStringLiteral("— FPS"));
        adjustSize();
    }

    void setTraffic(double rate, double total) {
        m_rate->setText(rate > 0.001 ? QStringLiteral("%1 MB/s").arg(rate, 0, 'f', 1)
                                     : QStringLiteral("— MB/s"));
        m_total->setText(total > 0.001 ? QStringLiteral("%1 GB").arg(total / 1024.0, 0, 'f', 2)
                                       : QStringLiteral("— GB"));
        adjustSize();
    }

    void setFields(bool fps, bool traffic) {
        m_fps->setVisible(fps);
        m_rate->setVisible(traffic);
        m_total->setVisible(traffic);
        adjustSize();
    }

private:
    QLabel* m_fps = nullptr;
    QLabel* m_rate = nullptr;
    QLabel* m_total = nullptr;
};

#ifdef Q_OS_WIN
namespace {

ProjectorPage* g_fullscreenPage = nullptr;
quintptr g_fullscreenTarget = 0;
HHOOK g_fullscreenHook = nullptr;

bool fullscreenForeground(quintptr target) {
    HWND foreground = GetForegroundWindow();
    HWND window = reinterpret_cast<HWND>(target);
    if (foreground == nullptr || window == nullptr) return false;
    if (foreground == window || IsChild(window, foreground)) return true;
    // 全屏宿主是 scrcpy 的父窗口，鼠标/键盘焦点落在宿主上时也算在画面里。
    HWND foregroundRoot = GetAncestor(foreground, GA_ROOT);
    HWND windowRoot = GetAncestor(window, GA_ROOT);
    return foregroundRoot != nullptr && foregroundRoot == windowRoot;
}

LRESULT CALLBACK fullscreenEscapeProc(int code, WPARAM wParam, LPARAM lParam) {
    if (code == HC_ACTION && g_fullscreenPage != nullptr) {
        const auto* keyboard = reinterpret_cast<KBDLLHOOKSTRUCT*>(lParam);
        if ((keyboard->flags & LLKHF_INJECTED) == 0 && keyboard->vkCode == VK_ESCAPE &&
            (wParam == WM_KEYDOWN || wParam == WM_SYSKEYDOWN) &&
            fullscreenForeground(g_fullscreenTarget)) {
            ProjectorPage* page = g_fullscreenPage;
            QMetaObject::invokeMethod(page, [page]() { page->leaveFullscreen(); },
                                      Qt::QueuedConnection);
            return 1;
        }
    }
    return CallNextHookEx(g_fullscreenHook, code, wParam, lParam);
}

}  // namespace
#endif

ProjectorPage::ProjectorPage(Config* config, QWidget* parent)
    : QWidget(parent)
    , m_config(config) {
    setObjectName(QStringLiteral("ProjectorPage"));
    buildUi();

    m_session = new projector::ProjectorSession(this);
    m_mediaKeys = new projector::ProjectorMediaKeys(this);
    m_guide = new ProjectorGuide(m_scroll->viewport());

    m_fullscreen = new QWidget(nullptr, Qt::Window | Qt::FramelessWindowHint |
                                            Qt::WindowStaysOnTopHint);
    m_fullscreen->setObjectName(QStringLiteral("ProjectorFullscreenWindow"));
    m_fullscreen->setStyleSheet(
        QStringLiteral("QWidget#ProjectorFullscreenWindow { background: #000000; }"));
    auto* fullscreenLayout = new QVBoxLayout(m_fullscreen);
    fullscreenLayout->setContentsMargins(0, 0, 0, 0);
    fullscreenLayout->setSpacing(0);
    m_fullscreenHost = new QWidget(m_fullscreen);
    m_fullscreenHost->setAttribute(Qt::WA_NativeWindow);
    m_fullscreenHost->setAutoFillBackground(true);
    QPalette fullscreenPalette = m_fullscreenHost->palette();
    fullscreenPalette.setColor(QPalette::Window, QColor(0, 0, 0));
    m_fullscreenHost->setPalette(fullscreenPalette);
    fullscreenLayout->addWidget(m_fullscreenHost);
    m_fullscreen->hide();

    // 全屏后页内控件都被盖住，只留一条短提示；退出靠 ESC，不需要浮动按钮。
    m_fullscreenHint = new QLabel(QStringLiteral("全屏中 · 按 ESC 退出全屏"));
    m_fullscreenHint->setWindowFlags(Qt::Tool | Qt::FramelessWindowHint |
                                     Qt::WindowStaysOnTopHint |
                                     Qt::WindowTransparentForInput |
                                     Qt::WindowDoesNotAcceptFocus);
    m_fullscreenHint->setAttribute(Qt::WA_ShowWithoutActivating);
    m_fullscreenHint->setAttribute(Qt::WA_TranslucentBackground);
    m_fullscreenHint->setAlignment(Qt::AlignCenter);
    m_fullscreenHint->setStyleSheet(QStringLiteral(
        "QLabel { background: rgba(8, 9, 12, 225); color: #F4F5F7;"
        " border: 1px solid rgba(245, 196, 81, 170); border-radius: 10px;"
        " font-size: 13px; font-weight: 600; padding: 10px 18px; }"));
    m_fullscreenHint->adjustSize();
    m_fullscreenHint->hide();
    m_fullscreenHintTimer = new QTimer(this);
    m_fullscreenHintTimer->setSingleShot(true);
    m_fullscreenHintTimer->setInterval(4500);
    connect(m_fullscreenHintTimer, &QTimer::timeout, this, [this] {
        if (m_fullscreenHint != nullptr) m_fullscreenHint->hide();
    });

    // 独立窗/全屏时页内状态条不可见，浮层只在这两种模式下出现，页内绝不置顶。
    m_overlay = new ProjectorOverlay;
    m_osdTimer = new QTimer(this);
    m_osdTimer->setInterval(250);
    connect(m_osdTimer, &QTimer::timeout, this, [this] { positionOsd(); });
    m_osdTimer->start();

    // 投屏中每 4 秒确认一次当前方向；Texture 日志会更快，但旋转不一定会重新打印。
    m_aspectTimer = new QTimer(this);
    m_aspectTimer->setInterval(4000);
    connect(m_aspectTimer, &QTimer::timeout, this, [this] {
        if (m_session != nullptr && m_session->running() && !m_selectedSerial.isEmpty()) {
            requestPhoneAspect(m_selectedSerial, true);
        }
    });

    connect(m_session, &projector::ProjectorSession::videoSizeChanged, this,
            [this](const QSize& size) { onVideoSize(size); });
    connect(m_session, &projector::ProjectorSession::stateChanged, this,
            [this](projector::SessionState state, const QString& message) {
                switch (state) {
                case projector::SessionState::Idle:
                case projector::SessionState::Disconnected:
                    if (m_aspectTimer != nullptr) m_aspectTimer->stop();
                    if (m_fullscreenActive) exitFullscreen();
                    m_stageHint->setText(QStringLiteral("投屏已停止。\n\n重新选中手机后点「开始投屏」。"));
                    m_stageHint->show();
                    m_windowHandle = 0;
                    m_embedded = false;
                    stopMediaKeys();
                    if (m_osd) m_osd->hide();
                    if (m_overlay) m_overlay->hide();
                    // 投屏结束后重新变成“只认 USB”，下次用无线还得先从 USB 切一次。
                    if (!m_allowedWirelessSerial.isEmpty()) {
                        m_allowWireless = false;
                        m_allowedWirelessSerial.clear();
                        QTimer::singleShot(0, this, [this] { refreshDevices(true); });
                    }
                    break;
                case projector::SessionState::Connecting:
                    m_stageHint->setText(QStringLiteral("正在连接手机…\n\n第一次启动会稍慢，请稍等。"));
                    m_stageHint->show();
                    break;
                case projector::SessionState::Connected:
                    if (m_aspectTimer != nullptr) m_aspectTimer->start();
                    break;
                case projector::SessionState::Error:
                    if (m_aspectTimer != nullptr) m_aspectTimer->stop();
                    if (m_fullscreenActive) exitFullscreen();
                    stopMediaKeys();
                    if (m_osd) m_osd->hide();
                    if (m_overlay) m_overlay->hide();
                    if (!m_allowedWirelessSerial.isEmpty()) {
                        m_allowWireless = false;
                        m_allowedWirelessSerial.clear();
                        QTimer::singleShot(0, this, [this] { refreshDevices(true); });
                    }
                    break;
                }
                setStatus(message.isEmpty() ? projector::sessionStateLabel(state) : message);
                updateDeviceButtons();
                updateOsd();
            });
    connect(m_session, &projector::ProjectorSession::windowFound, this,
            [this](quintptr hwnd) {
                m_windowHandle = hwnd;
                projector::WindowHost::setIcon(hwnd, makeBrandIcon(64).pixmap(64));
                m_modeButton->setEnabled(true);
                if (paramsFromUi().windowMode == QStringLiteral("embedded")) {
                    embedWindow();
                } else {
                    m_embedded = false;
                    // 独立窗口一开始就给小窗，用户想看清自己放大即可。
                    projector::WindowHost::resize(hwnd, 512, 288);
                    m_previewHost->hide();
                    m_stageHint->setText(QStringLiteral("画面在独立窗口中。\n\n点上面「回到页内」可以放回来。"));
                    m_stageHint->show();
                }
                updateDeviceButtons();
            });
    connect(m_session, &projector::ProjectorSession::statsUpdated, this,
            [this](double fps, double rate, double total) {
                m_lastFps = fps;
                m_lastRate = rate;
                m_lastTotal = total;
                updateOsd();
            });
    connect(m_session, &projector::ProjectorSession::errorOccurred, this,
            [this](const QString& message) { showError(message); });
    connect(m_session, &projector::ProjectorSession::recordingSaved, this,
            [this](const QString& path, qint64 bytes) {
                m_lastRecordingPath = path;
                const QString sizeText = bytes >= 1024 * 1024
                    ? QStringLiteral("%1 MB").arg(bytes / 1024.0 / 1024.0, 0, 'f', 1)
                    : QStringLiteral("%1 KB").arg(bytes / 1024.0, 0, 'f', 0);
                Toast::notify(this, QStringLiteral("录像已保存（%1）").arg(sizeText), Toast::Success, 3600);
                setStatus(QStringLiteral("录像已保存：%1").arg(QDir::toNativeSeparators(path)));
            });

    connect(m_guide, &ProjectorGuide::accepted, this, [this] {
        if (m_config != nullptr) {
            m_config->set(QStringLiteral("projector.setup_done"), true);
            m_config->save();
        }
        m_guideShown = true;
        refreshDevices(true);
    });
    connect(m_guide, &ProjectorGuide::closed, this, [this] {
        m_guideShown = true;
    });

    loadParams();
    refreshTools();
    updateHistoryCombo();
    refreshDevices(true);
}

ProjectorPage::~ProjectorPage() {
    if (m_session != nullptr) {
        disconnect(m_session, nullptr, this, nullptr);
        m_session->stop();
    }
    if (m_mediaKeys != nullptr) m_mediaKeys->stop();
    removeFullscreenEscapeHook();
    if (m_fullscreenHintTimer != nullptr) m_fullscreenHintTimer->stop();
    if (m_fullscreenHint != nullptr) {
        m_fullscreenHint->hide();
        delete m_fullscreenHint;
        m_fullscreenHint = nullptr;
    }
    if (m_fullscreen != nullptr) m_fullscreen->hide();
    if (m_fullscreen != nullptr) {
        delete m_fullscreen;
        m_fullscreen = nullptr;
        m_fullscreenHost = nullptr;
    }
    if (m_osdTimer != nullptr) m_osdTimer->stop();
    if (m_osd != nullptr) {
        m_osd->hide();
        delete m_osd;
        m_osd = nullptr;
    }
    if (m_overlay != nullptr) {
        m_overlay->hide();
        delete m_overlay;
        m_overlay = nullptr;
    }
}

void ProjectorPage::buildUi() {
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    auto* scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    auto* content = new QWidget(scroll);
    auto* contentLayout = new QVBoxLayout(content);
    contentLayout->setContentsMargins(theme::PAGE_MARGIN, theme::PAGE_MARGIN_TOP,
                                      theme::PAGE_MARGIN, theme::PAGE_MARGIN_BOTTOM);
    contentLayout->setSpacing(theme::SECTION_GAP);
    scroll->setWidget(content);
    root->addWidget(scroll);
    m_scroll = scroll;
    connect(scroll->verticalScrollBar(), &QScrollBar::valueChanged, this,
            [this](int) { positionOsd(); });

    const theme::Palette& p = theme::palette();

    auto* header = new PageHeader(
        QStringLiteral("投屏器"),
        QStringLiteral("USB / 无线投屏 · 声音可选电脑、手机或同时 · 首次使用先看右上角说明"),
        QStringLiteral("投屏"), content);
    m_guideButton = new QPushButton(QStringLiteral("手机设置说明"), content);
    m_guideButton->setObjectName(QStringLiteral("Ghost"));
    m_guideButton->setMinimumHeight(theme::BTN_MIN_HEIGHT);
    m_guideButton->setCursor(Qt::PointingHandCursor);
    header->actions()->addWidget(m_guideButton);
    contentLayout->addWidget(header);

    // 投屏模块内容多，窗口一窄三栏就互相挤压；改成上下排列，画面才有足够宽度。
    contentLayout->addWidget(buildDevicePanel());
    contentLayout->addWidget(buildStagePanel());
    contentLayout->addWidget(buildParamsPanel());
    contentLayout->addWidget(buildWirelessPanel());
    contentLayout->addWidget(buildToolsPanel());
    contentLayout->addStretch(1);

    connect(m_guideButton, &QPushButton::clicked, this, [this] {
        if (m_guide != nullptr) m_guide->start(false);
    });
}

QWidget* ProjectorPage::buildDevicePanel() {
    auto* panel = new QFrame(this);
    panel->setObjectName(QStringLiteral("Panel"));
    auto* layout = new QVBoxLayout(panel);
    layout->setContentsMargins(18, 16, 18, 16);
    layout->setSpacing(10);

    auto* title = new QLabel(QStringLiteral("设备"), panel);
    title->setObjectName(QStringLiteral("SectionTitle"));
    layout->addWidget(title);

    m_deviceHint = new QLabel(QStringLiteral("正在读取设备…"), panel);
    m_deviceHint->setObjectName(QStringLiteral("SectionHint"));
    m_deviceHint->setWordWrap(true);
    layout->addWidget(m_deviceHint);

    m_deviceFound = new QLabel(panel);
    m_deviceFound->setAlignment(Qt::AlignCenter);
    QPixmap foundPixmap(QStringLiteral(":/empty/empty-projector-found@2x.png"));
    if (!foundPixmap.isNull()) {
        foundPixmap = foundPixmap.scaled(QSize(300, 218), Qt::KeepAspectRatio, Qt::SmoothTransformation);
        foundPixmap.setDevicePixelRatio(2.0);
        m_deviceFound->setPixmap(foundPixmap);
    }
    m_deviceFound->setFixedHeight(116);
    m_deviceFound->hide();
    layout->addWidget(m_deviceFound);

    m_deviceList = new QListWidget(panel);
    m_deviceList->setObjectName(QStringLiteral("DeviceList"));
    m_deviceList->setMinimumHeight(210);
    m_deviceList->setMaximumHeight(270);
    m_deviceList->setWordWrap(false);
    m_deviceList->setTextElideMode(Qt::ElideRight);
    m_deviceList->setSelectionMode(QAbstractItemView::SingleSelection);
    m_deviceList->setStyleSheet(QStringLiteral(
        "QListWidget { background: %1; border: 1px solid %2; border-radius: 10px; padding: 5px; }"
        "QListWidget::item { padding: 8px 9px; border-radius: 8px; }"
        "QListWidget::item:selected { background: %3; color: %4; }"
        "QListWidget::item:hover { background: %5; }")
        .arg(theme::palette().surfaceAlt.name(), theme::palette().border.name(),
             theme::palette().accentSoft.name(QColor::HexArgb), theme::palette().text.name(),
             theme::palette().surface.name()));
    layout->addWidget(m_deviceList);

    m_deviceEmpty = new EmptyState(QStringLiteral("empty-projector"),
                                   QStringLiteral("先用数据线连手机"),
                                   QStringLiteral("插上数据线、在手机上点「允许 USB 调试」。想无线用，也要先这样连一次，再切无线。"),
                                   QString(), panel);
    m_deviceEmpty->setCompact(true);
    m_deviceEmpty->hide();
    layout->addWidget(m_deviceEmpty);

    auto* actionRow = new QHBoxLayout;
    actionRow->setSpacing(8);
    m_refreshButton = new QPushButton(QStringLiteral("刷新"), panel);
    m_refreshButton->setObjectName(QStringLiteral("Ghost"));
    m_refreshButton->setMinimumHeight(theme::BTN_MIN_HEIGHT);
    m_refreshButton->setCursor(Qt::PointingHandCursor);
    m_renameButton = new QPushButton(QStringLiteral("重命名"), panel);
    m_renameButton->setObjectName(QStringLiteral("Ghost"));
    m_renameButton->setMinimumHeight(theme::BTN_MIN_HEIGHT);
    m_renameButton->setCursor(Qt::PointingHandCursor);
    actionRow->addWidget(m_refreshButton);
    actionRow->addWidget(m_renameButton);
    layout->addLayout(actionRow);

    m_startButton = new QPushButton(QStringLiteral("开始投屏"), panel);
    m_startButton->setObjectName(QStringLiteral("Primary"));
    m_startButton->setMinimumHeight(theme::BTN_HEIGHT_LG);
    m_startButton->setCursor(Qt::PointingHandCursor);
    layout->addWidget(m_startButton);

    m_stopButton = new QPushButton(QStringLiteral("停止投屏"), panel);
    m_stopButton->setObjectName(QStringLiteral("Ghost"));
    m_stopButton->setMinimumHeight(theme::BTN_MIN_HEIGHT);
    m_stopButton->setCursor(Qt::PointingHandCursor);
    m_stopButton->setEnabled(false);
    layout->addWidget(m_stopButton);

    connect(m_refreshButton, &QPushButton::clicked, this, [this] { refreshDevices(true); });
    connect(m_renameButton, &QPushButton::clicked, this, &ProjectorPage::renameDevice);
    connect(m_startButton, &QPushButton::clicked, this, &ProjectorPage::beginSession);
    connect(m_stopButton, &QPushButton::clicked, this, &ProjectorPage::stopSession);
    connect(m_deviceList, &QListWidget::itemSelectionChanged, this, [this] {
        const auto* device = selectedDevice();
        m_selectedSerial = device != nullptr ? device->serial : QString();
        requestPhoneAspect(m_selectedSerial);
        updateWirelessInputs();
        updateDeviceButtons();
    });
    connect(m_deviceList, &QListWidget::itemDoubleClicked, this,
            [this](QListWidgetItem*) { beginSession(); });
    return panel;
}

QWidget* ProjectorPage::buildWirelessPanel() {
    auto* panel = new QFrame(this);
    panel->setObjectName(QStringLiteral("Panel"));
    auto* layout = new QVBoxLayout(panel);
    layout->setContentsMargins(18, 16, 18, 16);
    layout->setSpacing(9);

    auto* title = new QLabel(QStringLiteral("无线连接"), panel);
    title->setObjectName(QStringLiteral("SectionTitle"));
    layout->addWidget(title);

    auto* hint = new QLabel(
        QStringLiteral("先用 USB 连一次并允许调试，再切无线；手机和电脑要在同一 WiFi 或热点下。"), panel);
    hint->setObjectName(QStringLiteral("SectionHint"));
    hint->setWordWrap(true);
    layout->addWidget(hint);

    auto* grid = new QGridLayout;
    grid->setHorizontalSpacing(8);
    grid->setVerticalSpacing(8);
    auto* ipLabel = new QLabel(QStringLiteral("无线 IP"), panel);
    ipLabel->setObjectName(QStringLiteral("Muted"));
    grid->addWidget(ipLabel, 0, 0);
    m_wirelessIp = new QLineEdit(panel);
    m_wirelessIp->setPlaceholderText(QStringLiteral("192.168.1.20"));
    grid->addWidget(m_wirelessIp, 0, 1);

    auto* portLabel = new QLabel(QStringLiteral("端口"), panel);
    portLabel->setObjectName(QStringLiteral("Muted"));
    grid->addWidget(portLabel, 0, 2);
    m_wirelessPort = new QSpinBox(panel);
    m_wirelessPort->setRange(1024, 65535);
    m_wirelessPort->setValue(5555);
    m_wirelessPort->setFixedWidth(82);
    grid->addWidget(m_wirelessPort, 0, 3);
    layout->addLayout(grid);

    m_wirelessButton = new QPushButton(QStringLiteral("切换 / 连接无线"), panel);
    m_wirelessButton->setObjectName(QStringLiteral("Ghost"));
    m_wirelessButton->setMinimumHeight(theme::BTN_MIN_HEIGHT);
    m_wirelessButton->setCursor(Qt::PointingHandCursor);
    layout->addWidget(m_wirelessButton);

    auto* historyRow = new QHBoxLayout;
    historyRow->setSpacing(8);
    m_historyCombo = new QComboBox(panel);
    m_historyCombo->setMinimumWidth(150);
    m_historyButton = new QPushButton(QStringLiteral("连接历史"), panel);
    m_historyButton->setObjectName(QStringLiteral("Ghost"));
    m_historyButton->setMinimumHeight(theme::BTN_MIN_HEIGHT);
    m_historyButton->setCursor(Qt::PointingHandCursor);
    historyRow->addWidget(m_historyCombo, 1);
    historyRow->addWidget(m_historyButton, 0);
    layout->addLayout(historyRow);

    connect(m_wirelessButton, &QPushButton::clicked, this, &ProjectorPage::connectWireless);
    connect(m_historyButton, &QPushButton::clicked, this, &ProjectorPage::connectHistory);
    connect(m_historyCombo, &QComboBox::currentIndexChanged, this, [this](int) {
        const QJsonObject record = m_historyCombo->currentData().toJsonObject();
        if (record.isEmpty()) return;
        m_wirelessIp->setText(record.value(QStringLiteral("ip")).toString());
        m_wirelessPort->setValue(record.value(QStringLiteral("port")).toInt(5555));
    });
    return panel;
}

QWidget* ProjectorPage::buildStagePanel() {
    auto* panel = new QFrame(this);
    panel->setObjectName(QStringLiteral("Panel"));
    auto* layout = new QVBoxLayout(panel);
    layout->setContentsMargins(18, 16, 18, 16);
    layout->setSpacing(10);

    auto* header = new QHBoxLayout;
    auto* title = new QLabel(QStringLiteral("实时画面"), panel);
    title->setObjectName(QStringLiteral("SectionTitle"));
    header->addWidget(title);
    header->addSpacing(10);
    m_osd = new ProjectorOsd(panel);
    m_osd->hide();
    header->addWidget(m_osd, 0, Qt::AlignVCenter);
    header->addStretch(1);
    m_fullscreenButton = new QPushButton(QStringLiteral("全屏"), panel);
    m_fullscreenButton->setObjectName(QStringLiteral("Ghost"));
    m_fullscreenButton->setMinimumHeight(theme::BTN_MIN_HEIGHT);
    m_fullscreenButton->setCursor(Qt::PointingHandCursor);
    m_fullscreenButton->setEnabled(false);
    header->addWidget(m_fullscreenButton);
    m_modeButton = new QPushButton(QStringLiteral("独立窗口"), panel);
    m_modeButton->setObjectName(QStringLiteral("Ghost"));
    m_modeButton->setMinimumHeight(theme::BTN_MIN_HEIGHT);
    m_modeButton->setCursor(Qt::PointingHandCursor);
    m_modeButton->setEnabled(false);
    header->addWidget(m_modeButton);
    layout->addLayout(header);

    // 中间这一块只负责给手机画面留位置；真正的黑框按手机宽高比居中，避免胖瘦变形。
    m_stageHolder = new QWidget(panel);
    m_stageHolder->setFixedHeight(500);
    m_stageHolder->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    m_stageHolder->installEventFilter(this);

    m_stage = new QFrame(m_stageHolder);
    m_stage->setObjectName(QStringLiteral("ProjectorStage"));
    m_stage->setAttribute(Qt::WA_StyledBackground, true);
    m_stage->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    m_stage->setStyleSheet(QStringLiteral(
        "QFrame#ProjectorStage { background: #050608; border: 1px solid %1; border-radius: 12px; }")
        .arg(theme::palette().border.name()));
    m_stage->installEventFilter(this);

    m_previewHost = new QWidget(m_stage);
    m_previewHost->setAttribute(Qt::WA_NativeWindow);
    m_previewHost->setAutoFillBackground(true);
    QPalette hostPalette = m_previewHost->palette();
    hostPalette.setColor(QPalette::Window, QColor(5, 6, 8));
    m_previewHost->setPalette(hostPalette);
    m_previewHost->hide();

    m_stageHint = new QLabel(
        QStringLiteral("选一台手机，点「开始投屏」\n\n画面会显示在这里；声音默认从电脑播放。"), m_stage);
    m_stageHint->setAlignment(Qt::AlignCenter);
    m_stageHint->setStyleSheet(QStringLiteral("color: %1; font-size: 14px; background: transparent;")
                                   .arg(theme::palette().faint.name()));
    m_stageHint->setAttribute(Qt::WA_TransparentForMouseEvents);
    layout->addWidget(m_stageHolder, 1);

    auto* errorRow = new QHBoxLayout;
    errorRow->setSpacing(8);
    m_errorLabel = new QLabel(panel);
    m_errorLabel->setWordWrap(true);
    m_errorLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_errorLabel->setStyleSheet(QStringLiteral("color: %1; font-size: 12px;")
                                    .arg(theme::palette().danger.name()));
    m_errorLabel->hide();
    errorRow->addWidget(m_errorLabel, 1);
    m_copyErrorButton = new QPushButton(QStringLiteral("复制错误"), panel);
    m_copyErrorButton->setObjectName(QStringLiteral("Ghost"));
    m_copyErrorButton->setMinimumHeight(theme::BTN_MIN_HEIGHT);
    m_copyErrorButton->setCursor(Qt::PointingHandCursor);
    m_copyErrorButton->hide();
    errorRow->addWidget(m_copyErrorButton, 0, Qt::AlignTop);
    layout->addLayout(errorRow);
    connect(m_copyErrorButton, &QPushButton::clicked, this, &ProjectorPage::copyError);

    auto* footer = new QHBoxLayout;
    m_stateLabel = new QLabel(QStringLiteral("空闲"), panel);
    m_stateLabel->setObjectName(QStringLiteral("Muted"));
    m_stateLabel->setWordWrap(true);
    footer->addWidget(m_stateLabel, 1);
    layout->addLayout(footer);

    connect(m_modeButton, &QPushButton::clicked, this, &ProjectorPage::toggleWindowMode);
    connect(m_fullscreenButton, &QPushButton::clicked, this, &ProjectorPage::toggleFullscreen);
    return panel;
}

QWidget* ProjectorPage::buildParamsPanel() {
    auto* panel = new QFrame(this);
    panel->setObjectName(QStringLiteral("Panel"));
    auto* layout = new QVBoxLayout(panel);
    layout->setContentsMargins(18, 16, 18, 16);
    layout->setSpacing(10);

    auto* title = new QLabel(QStringLiteral("投屏参数"), panel);
    title->setObjectName(QStringLiteral("SectionTitle"));
    layout->addWidget(title);

    auto* grid = new QGridLayout;
    grid->setHorizontalSpacing(10);
    grid->setVerticalSpacing(9);
    int row = 0;
    auto addLabel = [&](const QString& text) {
        auto* label = new QLabel(text, panel);
        label->setObjectName(QStringLiteral("Muted"));
        grid->addWidget(label, row, 0, Qt::AlignVCenter);
    };
    auto addWidget = [&](QWidget* widget) {
        grid->addWidget(widget, row, 1);
        ++row;
    };

    addLabel(QStringLiteral("帧率"));
    m_fpsCombo = new NoWheelComboBox(panel);
    m_fpsCombo->addItem(QStringLiteral("30 帧"), 30);
    m_fpsCombo->addItem(QStringLiteral("60 帧（推荐）"), 60);
    m_fpsCombo->addItem(QStringLiteral("90 帧"), 90);
    m_fpsCombo->addItem(QStringLiteral("120 帧"), 120);
    m_fpsCombo->addItem(QStringLiteral("144 帧"), 144);
    addWidget(m_fpsCombo);

    addLabel(QStringLiteral("视频码率"));
    m_bitrateCombo = new NoWheelComboBox(panel);
    m_bitrateCombo->addItem(QStringLiteral("2 Mbps（省流量）"), 2000000);
    m_bitrateCombo->addItem(QStringLiteral("4 Mbps"), 4000000);
    m_bitrateCombo->addItem(QStringLiteral("8 Mbps（推荐）"), 8000000);
    m_bitrateCombo->addItem(QStringLiteral("12 Mbps"), 12000000);
    m_bitrateCombo->addItem(QStringLiteral("16 Mbps（高画质）"), 16000000);
    addWidget(m_bitrateCombo);

    addLabel(QStringLiteral("分辨率上限"));
    m_sizeCombo = new NoWheelComboBox(panel);
    m_sizeCombo->addItem(QStringLiteral("原画（不限制）"), 0);
    m_sizeCombo->addItem(QStringLiteral("1920（推荐）"), 1920);
    m_sizeCombo->addItem(QStringLiteral("1280"), 1280);
    m_sizeCombo->addItem(QStringLiteral("1024"), 1024);
    m_sizeCombo->addItem(QStringLiteral("720（省性能）"), 720);
    addWidget(m_sizeCombo);

    addLabel(QStringLiteral("声音"));
    m_audioCombo = new NoWheelComboBox(panel);
    m_audioCombo->addItem(projector::audioModeLabel(projector::AudioMode::PcOnly),
                          projector::audioModeKey(projector::AudioMode::PcOnly));
    m_audioCombo->addItem(projector::audioModeLabel(projector::AudioMode::PhoneOnly),
                          projector::audioModeKey(projector::AudioMode::PhoneOnly));
    m_audioCombo->addItem(projector::audioModeLabel(projector::AudioMode::Both),
                          projector::audioModeKey(projector::AudioMode::Both));
    addWidget(m_audioCombo);

    m_audioHint = new QLabel(panel);
    m_audioHint->setObjectName(QStringLiteral("SectionHint"));
    m_audioHint->setWordWrap(true);
    grid->addWidget(m_audioHint, row, 0, 1, 2);
    ++row;

    m_turnOffBox = new QCheckBox(QStringLiteral("投屏时关闭手机屏幕"), panel);
    grid->addWidget(m_turnOffBox, row, 0, 1, 2);
    ++row;

    m_recordBox = new QCheckBox(QStringLiteral("投屏时录屏"), panel);
    grid->addWidget(m_recordBox, row, 0, 1, 2);
    ++row;
    auto* recordRow = new QHBoxLayout;
    recordRow->setSpacing(8);
    m_recordDirEdit = new QLineEdit(panel);
    m_recordDirEdit->setReadOnly(true);
    m_recordDirEdit->setPlaceholderText(QStringLiteral("录像保存目录"));
    recordRow->addWidget(m_recordDirEdit, 1);
    m_recordChooseButton = new QPushButton(QStringLiteral("选择目录"), panel);
    m_recordChooseButton->setObjectName(QStringLiteral("Ghost"));
    m_recordChooseButton->setMinimumHeight(theme::BTN_MIN_HEIGHT);
    m_recordChooseButton->setCursor(Qt::PointingHandCursor);
    recordRow->addWidget(m_recordChooseButton);
    m_recordOpenButton = new QPushButton(QStringLiteral("打开录像文件夹"), panel);
    m_recordOpenButton->setObjectName(QStringLiteral("Ghost"));
    m_recordOpenButton->setMinimumHeight(theme::BTN_MIN_HEIGHT);
    m_recordOpenButton->setCursor(Qt::PointingHandCursor);
    recordRow->addWidget(m_recordOpenButton);
    grid->addLayout(recordRow, row, 0, 1, 2);
    ++row;
    m_recordHint = new QLabel(QStringLiteral("录像不会自动删除；开始投屏后目录就不能再改。默认放在软件目录的「录像 / 投屏录像」。"), panel);
    m_recordHint->setObjectName(QStringLiteral("SectionHint"));
    m_recordHint->setWordWrap(true);
    grid->addWidget(m_recordHint, row, 0, 1, 2);
    ++row;

    auto* osdLabel = new QLabel(QStringLiteral("画面状态浮层"), panel);
    osdLabel->setObjectName(QStringLiteral("Muted"));
    grid->addWidget(osdLabel, row, 0, 1, 2);
    ++row;
    auto* osdRow = new QHBoxLayout;
    osdRow->setSpacing(10);
    m_osdFpsBox = new QCheckBox(QStringLiteral("帧率"), panel);
    m_osdTrafficBox = new QCheckBox(QStringLiteral("网速 / 流量"), panel);
    osdRow->addWidget(m_osdFpsBox);
    osdRow->addWidget(m_osdTrafficBox);
    osdRow->addStretch(1);
    grid->addLayout(osdRow, row, 0, 1, 2);
    ++row;

    m_mediaKeysBox = new QCheckBox(QStringLiteral("方向键控制手机（←→↑↓）"), panel);
    grid->addWidget(m_mediaKeysBox, row, 0, 1, 2);
    ++row;

    layout->addLayout(grid);

    auto* hint = new QLabel(
        QStringLiteral("改完参数点下面的按钮；正在投屏时会问你是否重连。码率和分辨率越高越清晰，也更吃网络。"), panel);
    hint->setObjectName(QStringLiteral("SectionHint"));
    hint->setWordWrap(true);
    layout->addWidget(hint);

    m_applyButton = new QPushButton(QStringLiteral("应用参数"), panel);
    m_applyButton->setObjectName(QStringLiteral("Primary"));
    m_applyButton->setMinimumHeight(theme::BTN_MIN_HEIGHT);
    m_applyButton->setCursor(Qt::PointingHandCursor);
    layout->addWidget(m_applyButton);

    connect(m_audioCombo, &QComboBox::currentIndexChanged, this, [this](int) {
        const auto mode = projector::audioModeFromKey(m_audioCombo->currentData().toString());
        m_audioHint->setText(projector::audioModeHint(mode));
    });
    connect(m_recordBox, &QCheckBox::toggled, this, [this](bool on) {
        if (m_recordDirEdit != nullptr) m_recordDirEdit->setEnabled(on);
        if (m_recordChooseButton != nullptr) m_recordChooseButton->setEnabled(on);
        if (m_recordHint != nullptr) m_recordHint->setVisible(on);
        saveParams();
        if (isVisible()) {
            Toast::notify(this, on ? QStringLiteral("开始投屏时会录屏，停止后自动保存。")
                                   : QStringLiteral("已关闭投屏录屏。"), Toast::Info, 2400);
        }
    });
    connect(m_recordChooseButton, &QPushButton::clicked, this, [this] {
        const QString dir = QFileDialog::getExistingDirectory(
            this, QStringLiteral("选择录像保存目录"), m_recordDir,
            QFileDialog::ShowDirsOnly | QFileDialog::DontResolveSymlinks);
        if (dir.isEmpty()) return;
        m_recordDir = QDir::toNativeSeparators(dir);
        if (m_recordDirEdit != nullptr) m_recordDirEdit->setText(m_recordDir);
        saveParams();
        Toast::notify(this, QStringLiteral("录像会存到：%1").arg(m_recordDir), Toast::Success, 2600);
    });
    connect(m_recordOpenButton, &QPushButton::clicked, this, [this] {
        const QString dir = m_recordDir.isEmpty() ? m_lastRecordingPath : m_recordDir;
        if (dir.isEmpty()) return;
        const QString target = QFileInfo(dir).isDir() ? dir : QFileInfo(dir).absolutePath();
        QDir().mkpath(target);
        QDesktopServices::openUrl(QUrl::fromLocalFile(target));
    });
    connect(m_osdFpsBox, &QCheckBox::toggled, this, [this](bool on) {
        updateOsd();
        if (isVisible()) {
            Toast::notify(this, on ? QStringLiteral("帧率浮层已开启。") : QStringLiteral("帧率浮层已关闭。"),
                         Toast::Info, 2000);
        }
    });
    connect(m_osdTrafficBox, &QCheckBox::toggled, this, [this](bool on) {
        updateOsd();
        if (isVisible()) {
            Toast::notify(this, on ? QStringLiteral("网速浮层已开启。") : QStringLiteral("网速浮层已关闭。"),
                         Toast::Info, 2000);
        }
    });
    connect(m_mediaKeysBox, &QCheckBox::toggled, this, [this](bool on) {
        if (m_session != nullptr && m_session->state() == projector::SessionState::Connected) {
            if (on) {
                startMediaKeys();
            } else {
                stopMediaKeys();
            }
        }
        if (isVisible()) {
            Toast::notify(this,
                          on ? QStringLiteral("方向键控制手机已开启。")
                             : QStringLiteral("方向键控制手机已关闭。"),
                          Toast::Info, 2000);
        }
    });
    connect(m_applyButton, &QPushButton::clicked, this, [this] {
        saveParams();
        const bool active = m_session != nullptr && m_session->running();
        if (!active) {
            setStatus(QStringLiteral("参数已保存，下次开始投屏时生效。"));
            Toast::notify(this, QStringLiteral("参数已保存，下次开始投屏时生效。"), Toast::Success, 2200);
            return;
        }
        const auto answer = QMessageBox::question(
            this, QStringLiteral("重新连接"),
            QStringLiteral("参数已保存。其中帧率、码率、分辨率、声音和熄屏需要重启投屏才能生效，现在重连吗？"),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::Yes);
        if (answer == QMessageBox::Yes) {
            Toast::notify(this, QStringLiteral("正在按新参数重连…"), Toast::Info, 2200);
            restartSession();
        } else {
            Toast::notify(this, QStringLiteral("参数已保存，下次开始投屏时生效。"), Toast::Success, 2200);
        }
    });
    return panel;
}

QWidget* ProjectorPage::buildToolsPanel() {
    auto* panel = new QFrame(this);
    panel->setObjectName(QStringLiteral("Panel"));
    auto* layout = new QVBoxLayout(panel);
    layout->setContentsMargins(18, 16, 18, 16);
    layout->setSpacing(9);

    auto* title = new QLabel(QStringLiteral("运行环境"), panel);
    title->setObjectName(QStringLiteral("SectionTitle"));
    layout->addWidget(title);

    m_toolsLabel = new QLabel(QStringLiteral("正在检查 adb / scrcpy…"), panel);
    m_toolsLabel->setWordWrap(true);
    m_toolsLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    layout->addWidget(m_toolsLabel);

    auto* hint = new QLabel(
        QStringLiteral("adb 和 scrcpy 随安装包分发，不会在后台自动下载；所有画面与声音只在本机流转。"), panel);
    hint->setObjectName(QStringLiteral("SectionHint"));
    hint->setWordWrap(true);
    layout->addWidget(hint);

    auto* logButton = new QPushButton(QStringLiteral("打开投屏日志"), panel);
    logButton->setObjectName(QStringLiteral("Ghost"));
    logButton->setMinimumHeight(theme::BTN_MIN_HEIGHT);
    logButton->setCursor(Qt::PointingHandCursor);
    layout->addWidget(logButton);
    connect(logButton, &QPushButton::clicked, this, [] {
        projector_paths::appendLog(QStringLiteral("用户打开投屏日志"));
        QDesktopServices::openUrl(QUrl::fromLocalFile(projector_paths::logPath()));
    });
    return panel;
}

projector::Params ProjectorPage::paramsFromUi() const {
    projector::Params params;
    if (m_fpsCombo == nullptr) return params;
    params.fps = m_fpsCombo->currentData().toInt();
    params.bitrate = m_bitrateCombo->currentData().toInt();
    params.maxSize = m_sizeCombo->currentData().toInt();
    params.audio = projector::audioModeFromKey(m_audioCombo->currentData().toString());
    params.turnScreenOff = m_turnOffBox->isChecked();
    params.osdFps = m_osdFpsBox->isChecked();
    params.osdTraffic = m_osdTrafficBox->isChecked();
    params.mediaKeys = m_mediaKeysBox->isChecked();
    params.windowMode = m_windowMode;
    return params;
}

void ProjectorPage::loadParams() {
    projector::Params params;
    if (m_config != nullptr) {
        params.fps = m_config->getInt(QStringLiteral("projector.fps"), 60);
        params.bitrate = m_config->getInt(QStringLiteral("projector.bitrate"), 8000000);
        params.maxSize = m_config->getInt(QStringLiteral("projector.max_size"), 1920);
        params.audio = projector::audioModeFromKey(
            m_config->getString(QStringLiteral("projector.audio_mode"), QStringLiteral("pc_only")));
        params.turnScreenOff = m_config->getBool(QStringLiteral("projector.turn_screen_off"), false);
        params.osdFps = m_config->getBool(QStringLiteral("projector.osd_fps"), true);
        params.osdTraffic = m_config->getBool(QStringLiteral("projector.osd_traffic"), true);
        params.mediaKeys = m_config->getBool(QStringLiteral("projector.media_keys"), true);
        params.wirelessPort = m_config->getInt(QStringLiteral("projector.wireless_port"), 5555);
        m_windowMode = m_config->getString(QStringLiteral("projector.window_mode"), QStringLiteral("embedded"));
        m_recordBox->setChecked(m_config->getBool(QStringLiteral("projector.record"), false));
    }
    // 旧版本把录像目录默认放在“视频/NaiwaWorkbench”，升级后搬到安装目录下的“录像/投屏录像”。
    const QString legacyMovies = QDir(QStandardPaths::writableLocation(QStandardPaths::MoviesLocation))
                                     .filePath(QStringLiteral("NaiwaWorkbench"));
    const QString savedRecord = m_config != nullptr
        ? m_config->getString(QStringLiteral("projector.record_dir")) : QString();
    const bool legacyRecord = savedRecord.isEmpty()
        || QDir(savedRecord).absolutePath().compare(QDir(legacyMovies).absolutePath(), Qt::CaseInsensitive) == 0;
    m_recordDir = legacyRecord
        ? QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("录像/投屏录像"))
        : savedRecord;
    ensureRecordDir();
    m_recordDir = QDir::toNativeSeparators(m_recordDir);
    m_recordDirEdit->setText(m_recordDir);
    m_recordDirEdit->setEnabled(m_recordBox->isChecked());
    m_recordChooseButton->setEnabled(m_recordBox->isChecked());
    m_recordHint->setVisible(m_recordBox->isChecked());
    if (m_windowMode != QStringLiteral("embedded") && m_windowMode != QStringLiteral("independent")) {
        m_windowMode = QStringLiteral("embedded");
    }
    m_embedded = false;

    auto selectData = [](QComboBox* combo, const QVariant& value) {
        const int index = combo->findData(value);
        if (index >= 0) combo->setCurrentIndex(index);
    };
    selectData(m_fpsCombo, params.fps);
    selectData(m_bitrateCombo, params.bitrate);
    selectData(m_sizeCombo, params.maxSize);
    selectData(m_audioCombo, projector::audioModeKey(params.audio));
    m_turnOffBox->setChecked(params.turnScreenOff);
    m_osdFpsBox->setChecked(params.osdFps);
    m_osdTrafficBox->setChecked(params.osdTraffic);
    m_mediaKeysBox->setChecked(params.mediaKeys);
    m_wirelessPort->setValue(params.wirelessPort);
    m_audioHint->setText(projector::audioModeHint(params.audio));
    m_modeButton->setText(QStringLiteral("独立窗口"));
}

QString ProjectorPage::ensureRecordDir() {
    QString dir = m_recordDir;
    if (dir.isEmpty()) {
        dir = QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("录像/投屏录像"));
    }
    if (QDir().mkpath(dir)) return dir;

    const QString fallback = QDir(paths::dataDir()).filePath(QStringLiteral("录像/投屏录像"));
    if (QDir().mkpath(fallback)) {
        m_recordDir = QDir::toNativeSeparators(fallback);
        if (m_recordDirEdit != nullptr) m_recordDirEdit->setText(m_recordDir);
        return m_recordDir;
    }
    return QString();
}

void ProjectorPage::saveParams() {
    m_windowMode = m_embedded ? QStringLiteral("embedded") : m_windowMode;
    const projector::Params params = paramsFromUi();
    if (m_config != nullptr) {
        m_config->set(QStringLiteral("projector.fps"), params.fps);
        m_config->set(QStringLiteral("projector.bitrate"), params.bitrate);
        m_config->set(QStringLiteral("projector.max_size"), params.maxSize);
        m_config->set(QStringLiteral("projector.audio_mode"), projector::audioModeKey(params.audio));
        m_config->set(QStringLiteral("projector.turn_screen_off"), params.turnScreenOff);
        m_config->set(QStringLiteral("projector.osd_fps"), params.osdFps);
        m_config->set(QStringLiteral("projector.osd_traffic"), params.osdTraffic);
        m_config->set(QStringLiteral("projector.media_keys"), params.mediaKeys);
        m_config->set(QStringLiteral("projector.record"), m_recordBox->isChecked());
        const QString defaultRecordDir = QDir(QCoreApplication::applicationDirPath())
                                             .filePath(QStringLiteral("录像/投屏录像"));
        const bool usingDefaultDir =
            m_recordDir.isEmpty()
            || QDir(m_recordDir).absolutePath()
                   .compare(QDir(defaultRecordDir).absolutePath(), Qt::CaseInsensitive) == 0;
        m_config->set(QStringLiteral("projector.record_dir"),
                      usingDefaultDir ? QString() : m_recordDir);
        m_config->set(QStringLiteral("projector.window_mode"), m_windowMode);
        m_config->save();
    }
}

const projector::Device* ProjectorPage::selectedDevice() const {
    if (m_selectedSerial.isEmpty()) return nullptr;
    for (const auto& device : m_devices) {
        if (device.serial == m_selectedSerial) return &device;
    }
    return nullptr;
}

QString ProjectorPage::deviceLabel(const projector::Device& device) const {
    QString name;
    if (m_config != nullptr) {
        name = m_config->get(QStringLiteral("projector.device_names"))
                   .toObject()
                   .value(device.serial)
                   .toString();
    }
    if (name.isEmpty()) name = device.model.isEmpty() ? QStringLiteral("Android 设备") : device.model;

    QStringList extra;
    extra << (device.wireless() ? QStringLiteral("无线") : QStringLiteral("USB"));
    extra << shortState(device);
    const QString battery = formatBattery(device.battery);
    if (!battery.isEmpty()) extra << battery;
    if (!device.ip.isEmpty()) extra << device.ip;
    return name + QLatin1Char('\n') + extra.join(QStringLiteral(" · "));
}

void ProjectorPage::refreshTools() {
    QString detail;
    const bool ready = projector_paths::toolsReady(&detail);
    if (m_toolsLabel == nullptr) return;
    m_toolsLabel->setText(ready ? QStringLiteral("adb 与 scrcpy 已就绪，可以开始投屏。")
                                : QStringLiteral("运行环境不完整：%1").arg(detail));
    m_toolsLabel->setStyleSheet(QStringLiteral("color: %1; font-size: 12px;")
                                    .arg((ready ? theme::palette().success : theme::palette().danger).name()));
}

void ProjectorPage::refreshDevices(bool force) {
    if (m_refreshing) return;
    if (!force && m_lastRefreshMs > 0 &&
        QDateTime::currentMSecsSinceEpoch() - m_lastRefreshMs < kRefreshIntervalMs) {
        return;
    }
    m_refreshing = true;
    if (m_refreshButton != nullptr) {
        m_refreshButton->setEnabled(false);
        m_refreshButton->setText(QStringLiteral("刷新中…"));
    }
    if (m_deviceHint != nullptr) m_deviceHint->setText(QStringLiteral("正在读取设备…"));

    auto* watcher = new QFutureWatcher<DeviceSnapshot>(this);
    connect(watcher, &QFutureWatcher<DeviceSnapshot>::finished, this, [this, watcher] {
        const DeviceSnapshot snapshot = watcher->result();
        watcher->deleteLater();
        m_refreshing = false;
        m_lastRefreshMs = QDateTime::currentMSecsSinceEpoch();
        if (m_refreshButton != nullptr) {
            m_refreshButton->setEnabled(true);
            m_refreshButton->setText(QStringLiteral("刷新"));
        }
        m_devices.clear();
        for (const auto& device : snapshot.devices) {
            // 工作台不主动找无线设备：只有本次从 USB 切过去的那台放行。
            if (device.wireless() && (!m_allowWireless || device.serial != m_allowedWirelessSerial)) continue;
            m_devices.append(device);
        }
        populateDevices();
        if (!snapshot.error.isEmpty()) {
            m_deviceHint->setText(snapshot.error);
        } else if (m_devices.isEmpty()) {
            m_deviceHint->setText(
                QStringLiteral("没有发现 USB 设备。插上数据线，解锁手机并点「允许 USB 调试」后再刷新。"));
        } else {
            const int online = std::count_if(m_devices.begin(), m_devices.end(),
                                             [](const projector::Device& d) { return d.online(); });
            m_deviceHint->setText(online > 0
                ? QStringLiteral("发现 %1 台设备，选一台后点「开始投屏」。").arg(online)
                : QStringLiteral("发现设备但还不能用：解锁手机，点「允许 USB 调试」后再刷新。"));
        }
        updateDeviceButtons();
    });
    watcher->setFuture(QtConcurrent::run([] {
        DeviceSnapshot snapshot;
        // listDevices 已经补过电量与 WiFi IP，这里不要重复跑 adb 命令。
        snapshot.devices = projector::AdbClient::listDevices(&snapshot.error);
        return snapshot;
    }));
}

void ProjectorPage::populateDevices() {
    if (m_deviceList == nullptr) return;
    const QString previous = m_selectedSerial;
    m_deviceList->blockSignals(true);
    m_deviceList->clear();
    for (const auto& device : m_devices) {
        auto* item = new QListWidgetItem(deviceLabel(device), m_deviceList);
        item->setData(Qt::UserRole, device.serial);
        item->setSizeHint(QSize(0, 58));
        QStringList tip;
        tip << QStringLiteral("序列号：%1").arg(device.serial);
        if (!device.model.isEmpty()) tip << QStringLiteral("型号：%1").arg(device.model);
        tip << QStringLiteral("状态：%1").arg(shortState(device));
        item->setToolTip(tip.join(QLatin1Char('\n')));
        if (!device.online()) item->setForeground(theme::palette().faint);
    }
    m_deviceList->blockSignals(false);
    if (m_deviceEmpty != nullptr) {
        m_deviceEmpty->setVisible(m_devices.isEmpty());
        m_deviceList->setVisible(!m_devices.isEmpty());
    }
    if (m_deviceFound != nullptr) m_deviceFound->setVisible(!m_devices.isEmpty());

    int targetRow = -1;
    for (int i = 0; i < m_devices.size(); ++i) {
        if (m_devices.at(i).serial == previous) {
            targetRow = i;
            break;
        }
    }
    if (targetRow < 0) {
        for (int i = 0; i < m_devices.size(); ++i) {
            if (m_devices.at(i).online()) {
                targetRow = i;
                break;
            }
        }
    }
    if (targetRow < 0 && !m_devices.isEmpty()) targetRow = 0;
    if (targetRow >= 0) {
        m_deviceList->setCurrentRow(targetRow);
        m_selectedSerial = m_devices.at(targetRow).serial;
    } else {
        m_selectedSerial.clear();
    }
    requestPhoneAspect(m_selectedSerial);
    updateWirelessInputs();
    updateDeviceButtons();
}

void ProjectorPage::updateDeviceButtons() {
    const auto* device = selectedDevice();
    const bool online = device != nullptr && device->online();
    const bool running = m_session != nullptr && m_session->running();
    if (m_startButton != nullptr) m_startButton->setEnabled(online && !running);
    if (m_stopButton != nullptr) m_stopButton->setEnabled(running);
    if (m_renameButton != nullptr) m_renameButton->setEnabled(device != nullptr);
    if (m_refreshButton != nullptr) m_refreshButton->setEnabled(!m_refreshing);
    const bool usbReady = device != nullptr && device->online() && !device->wireless();
    if (m_wirelessButton != nullptr) m_wirelessButton->setEnabled(usbReady && !m_wirelessBusy);
    if (m_historyButton != nullptr) {
        m_historyButton->setEnabled(usbReady && !m_wirelessBusy &&
                                    !m_historyCombo->currentData().toJsonObject().isEmpty());
    }
    if (m_wirelessIp != nullptr) m_wirelessIp->setEnabled(usbReady);
    if (m_wirelessPort != nullptr) m_wirelessPort->setEnabled(usbReady);
    if (m_modeButton != nullptr) {
        const bool hasWindow = m_windowHandle != 0 && projector::WindowHost::valid(m_windowHandle);
        m_modeButton->setEnabled(hasWindow && !m_fullscreenActive);
        // 还没连过手机时没有可返回的画面，按钮写「独立窗口」而不是「回到页内」。
        m_modeButton->setText(!hasWindow || m_embedded ? QStringLiteral("独立窗口")
                                                        : QStringLiteral("回到页内"));
    }
    if (m_fullscreenButton != nullptr) {
        m_fullscreenButton->setEnabled(running && m_windowHandle != 0 && !m_fullscreenActive);
    }
    if (m_recordBox != nullptr) m_recordBox->setEnabled(!running);
    if (m_recordDirEdit != nullptr) m_recordDirEdit->setEnabled(!running && m_recordBox->isChecked());
    if (m_recordChooseButton != nullptr) m_recordChooseButton->setEnabled(!running && m_recordBox->isChecked());
    if (m_recordOpenButton != nullptr) m_recordOpenButton->setEnabled(!m_recordDir.isEmpty());
}

void ProjectorPage::updateWirelessInputs() {
    const auto* device = selectedDevice();
    if (device == nullptr) {
        if (m_wirelessIp != nullptr) m_wirelessIp->clear();
        return;
    }
    QString ip = device->ip;
    if (ip.isEmpty() && device->wireless() && device->serial.contains(QLatin1Char(':'))) {
        ip = device->serial.section(QLatin1Char(':'), 0, 0);
    }
    if (m_wirelessIp != nullptr && !ip.isEmpty()) m_wirelessIp->setText(ip);
}

void ProjectorPage::rememberDevice(const projector::Device& device, int port) {
    if (m_config == nullptr) return;
    const QString ip = device.ip.isEmpty() ? m_wirelessIp->text().trimmed() : device.ip;
    if (ip.isEmpty()) return;
    QJsonObject history = m_config->get(QStringLiteral("projector.device_history")).toObject();
    QJsonObject record;
    record.insert(QStringLiteral("display"), deviceLabel(device).section(QLatin1Char('\n'), 0, 0));
    record.insert(QStringLiteral("ip"), ip);
    record.insert(QStringLiteral("port"), port);
    record.insert(QStringLiteral("last_ts"), QDateTime::currentSecsSinceEpoch());
    history.insert(device.serial, record);

    QVector<QPair<qint64, QString>> order;
    for (auto it = history.begin(); it != history.end(); ++it) {
        order.append({it.value().toObject().value(QStringLiteral("last_ts")).toVariant().toLongLong(),
                      it.key()});
    }
    std::sort(order.begin(), order.end(),
              [](const auto& a, const auto& b) { return a.first > b.first; });
    for (int i = 10; i < order.size(); ++i) history.remove(order.at(i).second);

    m_config->set(QStringLiteral("projector.device_history"), history);
    m_config->save();
    updateHistoryCombo();
}

void ProjectorPage::updateHistoryCombo() {
    if (m_historyCombo == nullptr) return;
    const QString current = m_historyCombo->currentData().toJsonObject().value(QStringLiteral("ip")).toString();
    m_historyCombo->blockSignals(true);
    m_historyCombo->clear();
    m_historyCombo->addItem(QStringLiteral("历史设备（可选）"), QJsonObject());
    if (m_config != nullptr) {
        QJsonObject history = m_config->get(QStringLiteral("projector.device_history")).toObject();
        QVector<QPair<qint64, QPair<QString, QJsonObject>>> rows;
        for (auto it = history.begin(); it != history.end(); ++it) {
            const QJsonObject record = it.value().toObject();
            rows.append({record.value(QStringLiteral("last_ts")).toVariant().toLongLong(),
                         {it.key(), record}});
        }
        std::sort(rows.begin(), rows.end(),
                  [](const auto& a, const auto& b) { return a.first > b.first; });
        int selectedIndex = 0;
        for (const auto& row : rows) {
            const QJsonObject record = row.second.second;
            const QString label = QStringLiteral("%1 · %2:%3")
                                      .arg(record.value(QStringLiteral("display")).toString(QStringLiteral("设备")),
                                           record.value(QStringLiteral("ip")).toString())
                                      .arg(record.value(QStringLiteral("port")).toInt(5555));
            m_historyCombo->addItem(label, record);
            if (record.value(QStringLiteral("ip")).toString() == current) {
                selectedIndex = m_historyCombo->count() - 1;
            }
        }
        m_historyCombo->setCurrentIndex(selectedIndex);
    }
    m_historyCombo->blockSignals(false);
}

void ProjectorPage::onShown() {
    requestPhoneAspect(m_selectedSerial);
    refreshStatus();
    if (m_config != nullptr && !m_config->getBool(QStringLiteral("projector.setup_done"), false) &&
        !m_guideShown && m_guide != nullptr) {
        m_guide->start(true);
    }
}

void ProjectorPage::refreshStatus() {
    refreshTools();
    if (m_session != nullptr && m_session->state() == projector::SessionState::Connected) {
        if (m_mediaKeysBox != nullptr && m_mediaKeysBox->isChecked()) startMediaKeys();
    }
    updateDeviceButtons();
    refreshDevices(false);
    updateOsd();
}

void ProjectorPage::shutdown() {
    if (m_fullscreenActive) exitFullscreen();
    if (m_session != nullptr) m_session->stop();
    stopMediaKeys();
    if (m_osd != nullptr) m_osd->hide();
    if (m_overlay != nullptr) m_overlay->hide();
    m_windowHandle = 0;
    m_embedded = false;
}

void ProjectorPage::beginSession() {
    const auto* device = selectedDevice();
    if (device == nullptr) {
        showError(QStringLiteral("请先从设备列表里选一台手机。"));
        return;
    }
    if (!device->online()) {
        showError(QStringLiteral("这台设备现在是「%1」。请解锁手机，允许 USB 调试后再试。")
                      .arg(shortState(*device)));
        return;
    }
    if (m_fullscreenActive) exitFullscreen();
    saveParams();
    m_windowMode = paramsFromUi().windowMode;
    m_embedded = false;
    requestPhoneAspect(device->serial);
    m_windowHandle = 0;
    m_stageHint->setText(QStringLiteral("正在启动投屏…\n\n第一次会稍慢，等画面出来即可。"));
    m_stageHint->show();
    m_previewHost->hide();
    m_modeButton->setEnabled(false);
    if (m_osd != nullptr) m_osd->hide();
    if (m_overlay != nullptr) m_overlay->hide();

    projector::Params params = paramsFromUi();
    if (m_recordBox->isChecked()) {
        const QString dir = ensureRecordDir();
        if (dir.isEmpty()) {
            showError(QStringLiteral("录像目录建不出来，请换一个目录再试。"));
            return;
        }
        params.recordPath = QDir(dir).filePath(
            QStringLiteral("投屏-%1.mp4").arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss"))));
    }
    Toast::notify(this, QStringLiteral("正在启动投屏…"), Toast::Info, 2200);
    QString error;
    if (!m_session->start(*device, params, &error)) {
        showError(error.isEmpty() ? QStringLiteral("投屏启动失败。") : error);
    }
    updateDeviceButtons();
}

void ProjectorPage::stopSession() {
    if (m_fullscreenActive) exitFullscreen();
    if (m_session != nullptr) m_session->stop();
    stopMediaKeys();
    m_windowHandle = 0;
    m_embedded = false;
    if (m_osd != nullptr) m_osd->hide();
    if (m_overlay != nullptr) m_overlay->hide();
    m_stageHint->setText(QStringLiteral("投屏已停止。\n\n重新选中手机后点「开始投屏」。"));
    m_stageHint->show();
    m_previewHost->hide();
    updateDeviceButtons();
}

void ProjectorPage::restartSession() {
    if (m_session == nullptr) return;
    if (m_fullscreenActive) exitFullscreen();
    saveParams();
    m_session->stop();
    updateDeviceButtons();
    QTimer::singleShot(350, this, [this] { beginSession(); });
}

void ProjectorPage::toggleWindowMode() {
    if (m_fullscreenActive) {
        toggleFullscreen();
        return;
    }
    if (m_windowHandle == 0 || !projector::WindowHost::valid(m_windowHandle)) {
        return;
    }
    if (m_embedded) {
        QRect base = window() != nullptr ? window()->frameGeometry() : QRect(100, 100, 1280, 800);
        // 切独立窗口时先给小窗，别一上来就盖住整个工作台。
        const int width = 512;
        const int height = 288;
        const QRect target(base.x() + (base.width() - width) / 2,
                           base.y() + (base.height() - height) / 2, width, height);
        QString error;
        if (projector::WindowHost::detach(m_windowHandle, target, &error)) {
            m_embedded = false;
            m_windowMode = QStringLiteral("independent");
            saveParams();
            m_previewHost->hide();
            m_stageHint->setText(QStringLiteral("画面在独立窗口中。\n\n点上面「回到页内」可以放回来。"));
            m_stageHint->show();
            setStatus(QStringLiteral("已切换到独立窗口。"));
        } else {
            showError(error);
        }
    } else {
        embedWindow();
    }
    updateDeviceButtons();
    updateOsd();
}

void ProjectorPage::embedWindow() {
    if (m_windowHandle == 0 || !projector::WindowHost::valid(m_windowHandle)) {
        return;
    }
    m_previewHost->show();
    updateStageGeometry();
    const qreal dpr = devicePixelRatioF();
    QString error;
    if (!projector::WindowHost::embed(m_windowHandle, m_previewHost->winId(),
                                     qRound(m_previewHost->width() * dpr),
                                     qRound(m_previewHost->height() * dpr), &error)) {
        m_embedded = false;
        m_windowMode = QStringLiteral("independent");
        saveParams();
        m_previewHost->hide();
        m_stageHint->setText(QStringLiteral("这台手机的画面没能嵌进页面。\n\n已保留独立窗口，可以继续使用。"));
        m_stageHint->show();
        showError(error.isEmpty() ? QStringLiteral("嵌入投屏窗口失败，已改用独立窗口。") : error);
    } else {
        m_embedded = true;
        m_windowMode = QStringLiteral("embedded");
        saveParams();
        m_stageHint->hide();
        updateStageGeometry();
        setStatus(QStringLiteral("已连接到手机，画面在页面里。"));
    }
    updateDeviceButtons();
    updateOsd();
}

void ProjectorPage::startMediaKeys() {
    if (m_mediaKeys == nullptr || m_windowHandle == 0 || !projector::WindowHost::valid(m_windowHandle)) {
        return;
    }
    if (m_mediaKeys->active()) {
        m_mediaKeys->setTarget(m_windowHandle);
        return;
    }
    QString error;
    if (!m_mediaKeys->start(m_session->serial(), m_windowHandle, &error)) {
        projector_paths::appendLog(QStringLiteral("方向键控制安装失败：%1").arg(error));
    }
}

void ProjectorPage::stopMediaKeys() {
    if (m_mediaKeys != nullptr) m_mediaKeys->stop();
}

void ProjectorPage::connectWireless() {
    const auto* device = selectedDevice();
    if (device == nullptr || !device->online()) {
        showError(QStringLiteral("请先用数据线连上手机，并在手机上允许 USB 调试。"));
        return;
    }
    if (device->wireless()) {
        showError(QStringLiteral("这台已经是无线连接。要重新配对，请先用数据线连一次。"));
        return;
    }
    const QString ip = m_wirelessIp->text().trimmed();
    const int port = m_wirelessPort->value();
    if (ip.isEmpty() || !(ip.contains(QLatin1Char('.')) || ip.contains(QLatin1Char(':')))) {
        showError(QStringLiteral("请先填写手机的无线 IP，例如 192.168.1.20。"));
        return;
    }
    const bool alreadyWireless = device->wireless();
    const QString serial = device->serial;
    const QString address = alreadyWireless && serial.contains(QLatin1Char(':'))
        ? serial
        : QStringLiteral("%1:%2").arg(ip).arg(port);
    const projector::Device recordDevice = *device;

    m_wirelessBusy = true;
    m_wirelessButton->setText(QStringLiteral("连接中…"));
    updateDeviceButtons();

    auto* watcher = new QFutureWatcher<WirelessOutcome>(this);
    connect(watcher, &QFutureWatcher<WirelessOutcome>::finished, this,
            [this, watcher, recordDevice] {
                const WirelessOutcome outcome = watcher->result();
                watcher->deleteLater();
                m_wirelessBusy = false;
                m_wirelessButton->setText(QStringLiteral("切换 / 连接无线"));
                updateDeviceButtons();
                if (!outcome.ok) {
                    showError(outcome.error.isEmpty()
                                  ? QStringLiteral("无线连接失败，请确认手机和电脑在同一网络。")
                                  : outcome.error);
                    return;
                }
                rememberDevice(recordDevice, outcome.port);
                m_allowWireless = true;
                m_allowedWirelessSerial = outcome.address;
                m_wirelessIp->setText(outcome.address.section(QLatin1Char(':'), 0, -2));
                setStatus(QStringLiteral("无线已连接：%1。可以拔掉数据线，再点「开始投屏」。")
                              .arg(outcome.address));
                Toast::notify(this, QStringLiteral("无线连接好了，现在可以拔线。"), Toast::Success, 3000);
                refreshDevices(true);
            });
    watcher->setFuture(QtConcurrent::run([serial, address, port, alreadyWireless] {
        WirelessOutcome outcome;
        outcome.serial = serial;
        outcome.address = address;
        outcome.port = port;
        QString error;
        if (!alreadyWireless) {
            if (!projector::AdbClient::tcpip(serial, port, &error)) {
                outcome.error = error.isEmpty()
                    ? QStringLiteral("adb tcpip 失败，请确认 USB 还连着。")
                    : error;
                return outcome;
            }
            QThread::msleep(1400);
        }
        outcome.ok = projector::AdbClient::connect(address, &error);
        outcome.error = outcome.ok ? QString() : (error.isEmpty()
            ? QStringLiteral("adb connect 失败，请检查 IP、端口和同一网络。")
            : error);
        return outcome;
    }));
}

void ProjectorPage::connectHistory() {
    const QJsonObject record = m_historyCombo->currentData().toJsonObject();
    if (record.isEmpty()) {
        showError(QStringLiteral("先在下拉里选一台历史设备。"));
        return;
    }
    const auto* device = selectedDevice();
    if (device == nullptr || !device->online() || device->wireless()) {
        showError(QStringLiteral("历史无线连接也要先用数据线连上手机，再点「连接历史」。"));
        return;
    }
    const QString ip = record.value(QStringLiteral("ip")).toString();
    const int port = record.value(QStringLiteral("port")).toInt(5555);
    if (ip.isEmpty()) {
        showError(QStringLiteral("这条历史记录没有 IP，重新无线连接一次即可更新。"));
        return;
    }
    m_wirelessIp->setText(ip);
    m_wirelessPort->setValue(port);
    connectWireless();
}

void ProjectorPage::renameDevice() {
    const auto* device = selectedDevice();
    if (device == nullptr || m_config == nullptr) return;
    QString current = m_config->get(QStringLiteral("projector.device_names"))
                          .toObject()
                          .value(device->serial)
                          .toString();
    if (current.isEmpty()) current = device->model;
    bool ok = false;
    const QString name = QInputDialog::getText(
        this, QStringLiteral("重命名设备"),
        QStringLiteral("给这台手机起一个只在奶娃工作台里显示的名字："),
        QLineEdit::Normal, current, &ok).trimmed();
    if (!ok) return;
    QJsonObject names = m_config->get(QStringLiteral("projector.device_names")).toObject();
    if (name.isEmpty()) {
        names.remove(device->serial);
    } else {
        names.insert(device->serial, name);
    }
    m_config->set(QStringLiteral("projector.device_names"), names);
    m_config->save();
    populateDevices();
    setStatus(name.isEmpty() ? QStringLiteral("已恢复默认设备名。")
                             : QStringLiteral("设备已重命名为「%1」。").arg(name));
}

void ProjectorPage::showError(const QString& message) {
    if (message.isEmpty()) return;
    projector_paths::appendLog(QStringLiteral("错误：%1").arg(message));
    if (m_errorLabel != nullptr) {
        m_errorLabel->setText(message);
        m_errorLabel->show();
    }
    if (m_copyErrorButton != nullptr) m_copyErrorButton->show();
    if (m_stateLabel != nullptr) m_stateLabel->setText(message);
}

void ProjectorPage::setStatus(const QString& message) {
    if (m_stateLabel != nullptr) m_stateLabel->setText(message);
}

void ProjectorPage::copyError() {
    if (m_errorLabel == nullptr) return;
    QApplication::clipboard()->setText(m_errorLabel->text());
    setStatus(QStringLiteral("错误信息已复制。"));
}

void ProjectorPage::updateOsd() {
    const bool connected = m_session != nullptr &&
                           m_session->state() == projector::SessionState::Connected;
    const bool fpsOn = m_osdFpsBox != nullptr && m_osdFpsBox->isChecked();
    const bool trafficOn = m_osdTrafficBox != nullptr && m_osdTrafficBox->isChecked();
    const bool fields = fpsOn || trafficOn;

    if (m_osd != nullptr) {
        m_osd->setFields(fpsOn, trafficOn);
        m_osd->setFps(m_lastFps);
        m_osd->setTraffic(m_lastRate, m_lastTotal);
        m_osd->setVisible(connected && fields && isVisible() && m_embedded &&
                          !m_fullscreenActive);
    }

    if (m_overlay != nullptr) {
        m_overlay->setFields(fpsOn, trafficOn);
        m_overlay->setFps(m_lastFps);
        m_overlay->setTraffic(m_lastRate, m_lastTotal);
        const bool showOverlay = connected && fields && m_windowHandle != 0 &&
                                 (!m_embedded || m_fullscreenActive);
        m_overlay->setVisible(showOverlay);
        if (showOverlay) {
            m_overlay->raise();
            positionOsd();
        }
    }
}

QRect ProjectorPage::videoGlobalRect() const {
    if (m_fullscreenActive && m_fullscreen != nullptr) return m_fullscreen->geometry();
    if (m_embedded && m_stage != nullptr) {
        return QRect(m_stage->mapToGlobal(QPoint(0, 0)), m_stage->size());
    }
    if (m_windowHandle != 0 && projector::WindowHost::valid(m_windowHandle)) {
        QRect client = projector::WindowHost::clientRect(m_windowHandle);
        if (client.isEmpty()) client = projector::WindowHost::rect(m_windowHandle);
        return client;
    }
    return QRect();
}

void ProjectorPage::positionOsd() {
    // 页内状态条交给布局；只有独立窗/全屏浮层需要跟着视频区走。
    if (m_overlay == nullptr || !m_overlay->isVisible()) return;
    const QRect video = videoGlobalRect();
    if (video.isEmpty()) return;
    m_overlay->move(video.topLeft() + QPoint(12, 12));
}

void ProjectorPage::updateStageGeometry() {
    if (m_stageHolder == nullptr || m_stage == nullptr || m_previewHost == nullptr) return;
    const QRect area = m_stageHolder->rect();
    if (area.width() < 80 || area.height() < 80) return;

    double ratio = m_phoneAspect;
    if (!(ratio > 0.25 && ratio < 3.0)) ratio = 9.0 / 19.5;
    int width = area.width();
    int height = qRound(width / ratio);
    if (height > area.height()) {
        height = area.height();
        width = qRound(height * ratio);
    }
    width = qMax(120, width);
    height = qMax(200, height);

    const QRect stageRect(area.x() + (area.width() - width) / 2,
                          area.y() + (area.height() - height) / 2, width, height);
    if (m_stage->geometry() != stageRect) m_stage->setGeometry(stageRect);
    const QRect preview = m_stage->rect().adjusted(2, 2, -2, -2);
    if (m_previewHost->geometry() != preview) m_previewHost->setGeometry(preview);
    if (m_stageHint != nullptr) m_stageHint->setGeometry(m_stage->rect());

    if (!m_fullscreenActive && m_embedded && m_windowHandle != 0 &&
        projector::WindowHost::valid(m_windowHandle)) {
        // scrcpy 的 SDL 子窗按物理像素排版，Qt 这边是逻辑像素，必须乘 DPR。
        const qreal dpr = devicePixelRatioF();
        projector::WindowHost::resize(m_windowHandle, qRound(preview.width() * dpr),
                                      qRound(preview.height() * dpr));
    }
    positionOsd();
}

void ProjectorPage::requestPhoneAspect(const QString& serial, bool refresh) {
    if (serial.isEmpty()) return;
    if (!refresh && m_aspectCache.contains(serial)) {
        if (serial == m_selectedSerial) {
            m_phoneAspect = m_aspectCache.value(serial);
            updateStageGeometry();
        }
        return;
    }
    if (m_aspectPending.contains(serial)) return;
    m_aspectPending.insert(serial);

    auto* watcher = new QFutureWatcher<QSize>(this);
    connect(watcher, &QFutureWatcher<QSize>::finished, this, [this, watcher, serial] {
        m_aspectPending.remove(serial);
        const QSize screen = watcher->result();
        watcher->deleteLater();
        if (screen.width() < 100 || screen.height() < 100) return;
        const double aspect = static_cast<double>(screen.width()) / screen.height();
        projector_paths::appendLog(QStringLiteral("手机画面尺寸 %1x%2 比例 %3")
                                       .arg(screen.width())
                                       .arg(screen.height())
                                       .arg(aspect, 0, 'f', 3));
        m_aspectCache.insert(serial, aspect);
        if (serial != m_selectedSerial) return;
        if (qAbs(aspect - m_phoneAspect) < 0.001) return;
        m_phoneAspect = aspect;
        updateStageGeometry();
    });
    watcher->setFuture(QtConcurrent::run([serial] {
        return projector::AdbClient::screenSize(serial);
    }));
}

void ProjectorPage::onVideoSize(const QSize& size) {
    if (!size.isValid() || size.width() < 100 || size.height() < 100) return;
    const double aspect = static_cast<double>(size.width()) / size.height();
    projector_paths::appendLog(QStringLiteral("投屏视频尺寸 %1x%2 比例 %3")
                                   .arg(size.width())
                                   .arg(size.height())
                                   .arg(aspect, 0, 'f', 3));
    const QString serial = m_session != nullptr && !m_session->serial().isEmpty()
                               ? m_session->serial()
                               : m_selectedSerial;
    if (!serial.isEmpty()) m_aspectCache.insert(serial, aspect);
    if (serial != m_selectedSerial) return;
    if (qAbs(aspect - m_phoneAspect) < 0.001) return;
    m_phoneAspect = aspect;
    updateStageGeometry();
}

void ProjectorPage::leaveFullscreen() {
    if (m_fullscreenActive) exitFullscreen();
}

void ProjectorPage::installFullscreenEscapeHook() {
#ifdef Q_OS_WIN
    if (g_fullscreenHook != nullptr) return;
    g_fullscreenPage = this;
    g_fullscreenTarget = m_windowHandle;
    g_fullscreenHook = SetWindowsHookExW(WH_KEYBOARD_LL, fullscreenEscapeProc,
                                         GetModuleHandleW(nullptr), 0);
    if (g_fullscreenHook == nullptr) {
        g_fullscreenPage = nullptr;
        g_fullscreenTarget = 0;
        projector_paths::appendLog(QStringLiteral("全屏：ESC 键盘钩子安装失败，错误码 %1")
                                       .arg(GetLastError()));
    }
#else
    Q_UNUSED(m_windowHandle)
#endif
}

void ProjectorPage::removeFullscreenEscapeHook() {
#ifdef Q_OS_WIN
    if (g_fullscreenHook != nullptr) {
        UnhookWindowsHookEx(g_fullscreenHook);
        g_fullscreenHook = nullptr;
    }
    g_fullscreenPage = nullptr;
    g_fullscreenTarget = 0;
#endif
}

void ProjectorPage::showFullscreenHint() {
    if (m_fullscreenHint == nullptr) return;
    m_fullscreenHint->adjustSize();
    const QRect area = m_fullscreen != nullptr ? m_fullscreen->geometry() : videoGlobalRect();
    if (!area.isEmpty()) {
        m_fullscreenHint->move(area.center().x() - m_fullscreenHint->width() / 2,
                               area.top() + 48);
    }
    m_fullscreenHint->show();
    m_fullscreenHint->raise();
    if (m_fullscreenHintTimer != nullptr) m_fullscreenHintTimer->start();
}

void ProjectorPage::enterFullscreen() {
    projector_paths::appendLog(QStringLiteral("全屏：请求进入 active=%1").arg(m_fullscreenActive));
    if (m_fullscreenActive || m_fullscreen == nullptr || m_fullscreenHost == nullptr) return;
    if (m_windowHandle == 0 || !projector::WindowHost::valid(m_windowHandle)) return;

    m_fullscreenReturnEmbedded = m_embedded;
    m_fullscreenReturnRect = m_embedded ? QRect() : projector::WindowHost::rect(m_windowHandle);

    QScreen* screen = window() != nullptr ? window()->screen() : QGuiApplication::primaryScreen();
    if (screen == nullptr) {
        showError(QStringLiteral("没有找到可用的显示器，无法全屏。"));
        return;
    }
    m_fullscreen->setScreen(screen);
    m_fullscreen->setGeometry(screen->geometry());
    m_fullscreen->showFullScreen();
    m_fullscreen->raise();
    m_fullscreenHost->winId();
    QApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
    m_fullscreenHost->setGeometry(m_fullscreen->rect());

    const qreal dpr = m_fullscreen->devicePixelRatioF();
    QString error;
    if (!projector::WindowHost::embed(m_windowHandle, m_fullscreenHost->winId(),
                                     qRound(m_fullscreenHost->width() * dpr),
                                     qRound(m_fullscreenHost->height() * dpr), &error)) {
        m_fullscreen->hide();
        showError(error.isEmpty() ? QStringLiteral("进入全屏失败。") : error);
        return;
    }
    m_fullscreenActive = true;
    projector_paths::appendLog(QStringLiteral("全屏：已进入 host=%1x%2").arg(m_fullscreenHost->width()).arg(m_fullscreenHost->height()));
    m_previewHost->hide();
    if (m_stageHint != nullptr) m_stageHint->hide();
    setStatus(QStringLiteral("全屏中；按 ESC 退出全屏。"));
    installFullscreenEscapeHook();
    showFullscreenHint();
    updateDeviceButtons();
    updateOsd();
}

void ProjectorPage::exitFullscreen() {
    projector_paths::appendLog(QStringLiteral("全屏：请求退出 active=%1").arg(m_fullscreenActive));
    if (!m_fullscreenActive) return;
    m_fullscreenActive = false;
    removeFullscreenEscapeHook();
    if (m_fullscreenHintTimer != nullptr) m_fullscreenHintTimer->stop();
    if (m_fullscreenHint != nullptr) m_fullscreenHint->hide();
    if (m_fullscreen != nullptr) m_fullscreen->hide();

    const bool valid = m_windowHandle != 0 && projector::WindowHost::valid(m_windowHandle);
    if (m_fullscreenReturnEmbedded) {
        m_previewHost->show();
        updateStageGeometry();
        const qreal dpr = devicePixelRatioF();
        QString error;
        if (valid && projector::WindowHost::embed(m_windowHandle, m_previewHost->winId(),
                                                 qRound(m_previewHost->width() * dpr),
                                                 qRound(m_previewHost->height() * dpr), &error)) {
            m_embedded = true;
            if (m_stageHint != nullptr) m_stageHint->hide();
            setStatus(QStringLiteral("已退出全屏，画面回到页面里。"));
        } else {
            m_embedded = false;
            m_previewHost->hide();
            m_stageHint->setText(QStringLiteral("全屏已退出，但画面没能放回页面。\n\n可以点上面「回到页内」再试一次。"));
            m_stageHint->show();
            if (!error.isEmpty()) showError(error);
        }
    } else {
        QRect target = m_fullscreenReturnRect;
        if (!target.isValid()) {
            const QRect base = window() != nullptr ? window()->frameGeometry() : QRect(100, 100, 1280, 800);
            const int width = 512;
            const int height = 288;
            target = QRect(base.x() + (base.width() - width) / 2,
                           base.y() + (base.height() - height) / 2, width, height);
        }
        QString error;
        if (valid && projector::WindowHost::detach(m_windowHandle, target, &error)) {
            m_embedded = false;
            m_previewHost->hide();
            m_stageHint->setText(QStringLiteral("画面在独立窗口中。\n\n点上面「回到页内」可以放回来。"));
            m_stageHint->show();
            setStatus(QStringLiteral("已退出全屏，画面回到独立窗口。"));
        } else {
            m_embedded = false;
            m_previewHost->hide();
            m_stageHint->setText(QStringLiteral("全屏已退出，但独立窗口没有恢复。\n\n可以点上面「回到页内」再试一次。"));
            m_stageHint->show();
            if (!error.isEmpty()) showError(error);
        }
    }
    updateDeviceButtons();
    updateOsd();
}

void ProjectorPage::toggleFullscreen() {
    if (m_fullscreenActive) {
        exitFullscreen();
    } else {
        enterFullscreen();
    }
}

void ProjectorPage::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    if (m_guide != nullptr) {
        m_guide->setGeometry(QRect(QPoint(0, 0), m_scroll != nullptr ? m_scroll->viewport()->size() : size()));
    }
    updateStageGeometry();
    updateOsd();
}

void ProjectorPage::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    updateStageGeometry();
    updateOsd();
}

void ProjectorPage::hideEvent(QHideEvent* event) {
    projector_paths::appendLog(QStringLiteral("全屏：页面 hideEvent active=%1").arg(m_fullscreenActive));
    QWidget::hideEvent(event);
    if (m_fullscreenActive) exitFullscreen();
    if (m_osd != nullptr) m_osd->hide();
    if (m_fullscreenHint != nullptr) m_fullscreenHint->hide();
}

bool ProjectorPage::eventFilter(QObject* watched, QEvent* event) {
    if ((watched == m_stageHolder || watched == m_stage) && event->type() == QEvent::Resize) {
        updateStageGeometry();
        updateOsd();
    }
    return QWidget::eventFilter(watched, event);
}
