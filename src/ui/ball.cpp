// 备忘：绘制、拖拽贴边、morph、每秒采样、右键菜单都在这里，别再往里塞皮肤逻辑。
// 奶娃专属的那堆在 ball_naiva.cpp，两边靠 m_skin 分派。
#include "ui/ball.h"
#include "ui/clean_window.h"
#include "ui/clip_window.h"
#include "ui/campus_window.h"
#include "ui/settings_window.h"

#include "core/ball_geometry.h"
#include "core/config.h"
#include "core/log.h"
#include "core/version.h"
#include "services/audio_player.h"
#include "ui/menus.h"
#include "ui/naiva.h"
#include "ui/naiva_anim.h"
#include "ui/theme.h"
#include "ui/toast.h"

#include <QContextMenuEvent>
#include <QDir>
#include <QElapsedTimer>
#include <QEnterEvent>
#include <QFont>
#include <QGuiApplication>
#include <QLinearGradient>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QRadialGradient>
#include <QScreen>
#include <QThreadPool>
#include <QTimer>
#include <QtMath>

#include <algorithm>

namespace {
constexpr int kClickTolerance = 4;
constexpr int kScreenMargin = 8;
constexpr qreal kHoverScale = 1.06;
constexpr int kHoverFrames = 8;
constexpr int kPulseMs = 700;

QString brandText() { return app::BRAND_CHAR; }
}  // namespace

BallWindow::BallWindow(Config* config, QWidget* parent)
    : QWidget(parent, Qt::FramelessWindowHint | Qt::Tool | Qt::WindowStaysOnTopHint), m_config(config) {
    setAttribute(Qt::WA_TranslucentBackground, true);
    setWindowTitle(app::APP_NAME);
    setMouseTracking(true);

    m_diameter = m_config->getInt("ball.size");
    m_mem = sampleMem();
    m_toast = new ToastWindow();
    m_menu = buildBallMenu(this);

    m_memTimer = new QTimer(this);
    m_memTimer->setInterval(1000);
    connect(m_memTimer, &QTimer::timeout, this, &BallWindow::onPollMem);
    m_memTimer->start();

    m_diskTimer = new QTimer(this);
    m_diskTimer->setInterval(60000);
    connect(m_diskTimer, &QTimer::timeout, this, &BallWindow::onPollDisk);
    m_diskTimer->start();

    m_animTimer = new QTimer(this);
    m_animTimer->setInterval(16);
    connect(m_animTimer, &QTimer::timeout, this, &BallWindow::onAnimTick);

    m_hoverTimer = new QTimer(this);
    m_hoverTimer->setInterval(16);
    connect(m_hoverTimer, &QTimer::timeout, this, &BallWindow::onHoverTick);

    m_morphTimer = new QTimer(this);
    m_morphTimer->setInterval(16);
    connect(m_morphTimer, &QTimer::timeout, this, &BallWindow::onMorphTick);

    m_collapseTimer = new QTimer(this);
    m_collapseTimer->setSingleShot(true);
    connect(m_collapseTimer, &QTimer::timeout, this, &BallWindow::onCollapse);

    m_pulseTimer = new QTimer(this);
    m_pulseTimer->setInterval(16);
    connect(m_pulseTimer, &QTimer::timeout, this, [this] {
        m_pulseT += 16.0 / kPulseMs;
        update();
        if (m_pulseT >= 1.0) {
            m_pulseT = -1.0;
            m_pulseTimer->stop();
        }
    });

    // 皮肤：先读 ball.skin 再恢复位置（奶娃窗口比球体高，含气泡区）
    m_clock.start();
    m_physTimer = new QTimer(this);
    m_physTimer->setInterval(16);
    m_physTimer->setTimerType(Qt::PreciseTimer);   // 抛出后第一帧要跟手，别用粗定时器凑
    connect(m_physTimer, &QTimer::timeout, this, &BallWindow::onNaivaTick);

    m_naivaAnimTimer = new QTimer(this);
    m_naivaAnimTimer->setInterval(50);
    connect(m_naivaAnimTimer, &QTimer::timeout, this, &BallWindow::onNaivaAnimTick);

    connect(m_config, &Config::changed, this, &BallWindow::onConfigChanged);
    applySkin();

    restoreGeometry();
    QTimer::singleShot(1500, this, &BallWindow::onPollDisk);
}

// ---------------------------------------------------------------- 几何

QPoint BallWindow::clampPosition(const QPoint& pos, const QSize& size, const QRect& area) {
    return ball_geometry::clampPosition(pos, size, area);
}

QPoint BallWindow::flushPosition(const QPoint& center, const QSize& size, const QRect& area, int edge) {
    return ball_geometry::flushPosition(center, size, area, edge);
}

QRect BallWindow::screenArea() const {
    QScreen* s = QGuiApplication::screenAt(frameGeometry().center());
    if (s == nullptr) {
        s = screen();
    }
    if (s == nullptr) {
        s = QGuiApplication::primaryScreen();
    }
    return s != nullptr ? s->availableGeometry() : QRect(0, 0, 1920, 1080);
}

QSize BallWindow::barSize() const {
    const int thickness = qMax(10, m_diameter / 4);
    if (m_edge == 1 || m_edge == 2) {
        return QSize(thickness, m_diameter);
    }
    return QSize(m_diameter, thickness);
}

QSize BallWindow::visualSize() const {
    if (isNaiva()) {
        return naivaVisualSize();
    }
    return m_state == Snapped ? barSize() : QSize(m_diameter, m_diameter);
}

QSize BallWindow::sizeForState(State state) const {
    return state == Snapped ? barSize() : QSize(m_diameter, m_diameter);
}

void BallWindow::restoreGeometry() {
    const QRect area = screenArea();
    const QPoint pos = m_config->ballPos();

    if (isNaiva()) {
        setFixedSize(naivaVisualSize());
        if (pos.x() != -100000) {
            move(clampPosition(pos, size(), naivaBounds()));
        } else {
            const QRect b = naivaBounds();
            move(b.right() - width() + 1 - kScreenMargin * 3, b.bottom() - height() + 1 - kScreenMargin * 6);
        }
        return;
    }

    if (pos.x() != -100000) {
        QScreen* s = QGuiApplication::screenAt(pos);
        const QRect ar = s != nullptr ? s->availableGeometry() : area;
        const int margin = 1;
        if (pos.x() <= ar.left() + margin) {
            m_edge = 1;
            m_state = Snapped;
        } else if (pos.x() + m_diameter >= ar.right() - margin) {
            m_edge = 2;
            m_state = Snapped;
        } else if (pos.y() <= ar.top() + margin) {
            m_edge = 3;
            m_state = Snapped;
        } else if (pos.y() + m_diameter >= ar.bottom() - margin) {
            m_edge = 4;
            m_state = Snapped;
        } else {
            m_edge = 0;
            m_state = Floating;
        }
        if (m_state == Snapped) {
            const QSize size = barSize();
            setFixedSize(size);
            move(flushPosition(QPoint(pos.x() + size.width() / 2, pos.y() + size.height() / 2), size, ar, m_edge));
            return;
        }
        setFixedSize(visualSize());
        move(clampPosition(pos, visualSize(), ar));
        return;
    }

    setFixedSize(visualSize());
    move(area.right() - width() + 1 - kScreenMargin * 3, area.bottom() - height() + 1 - kScreenMargin * 6);
}

int BallWindow::nearestEdge() const {
    const QRect area = screenArea();
    const QRect geo = frameGeometry();
    const int dl = geo.left() - area.left();
    const int dr = area.right() - geo.right();
    const int dt = geo.top() - area.top();
    const int db = area.bottom() - geo.bottom();
    const int m = std::min({dl, dr, dt, db});
    if (m == dl) return 1;
    if (m == dr) return 2;
    if (m == dt) return 3;
    return 4;
}

int BallWindow::edgeDistance() const {
    const QRect area = screenArea();
    const QRect geo = frameGeometry();
    return std::min({geo.left() - area.left(), area.right() - geo.right(), geo.top() - area.top(),
                     area.bottom() - geo.bottom()});
}

void BallWindow::attachToEdge(int edge) {
    if (isNaiva()) {
        return;
    }
    if (edge == 0) {
        m_edge = 0;
        return;
    }
    m_edge = edge;
    startMorph(Snapped);
    const QPoint center = frameGeometry().center();
    move(flushPosition(center, visualSize(), screenArea(), m_edge));
}

// ---------------------------------------------------------------- 状态与动画

void BallWindow::applyState(State state, bool instant) {
    if (isNaiva() || state == m_state) {
        return;
    }
    if (!instant && m_config->getBool("ball.morph")) {
        startMorph(state);
        return;
    }
    const QPoint center = frameGeometry().center();
    m_state = state;
    setFixedSize(visualSize());
    if (m_edge != 0) {
        move(flushPosition(center, visualSize(), screenArea(), m_edge));
    }
    update();
}

void BallWindow::startMorph(State state) {
    if (isNaiva() || state == m_state) {
        return;
    }
    m_morphTimer->stop();
    m_morphFrom = frameGeometry();
    m_state = state;
    const QSize target = sizeForState(state);
    QPoint topLeft;
    if (m_edge != 0) {
        topLeft = flushPosition(m_morphFrom.center(), target, screenArea(), m_edge);
    } else {
        topLeft = QPoint(m_morphFrom.center().x() - target.width() / 2,
                         m_morphFrom.center().y() - target.height() / 2);
    }
    m_morphTo = QRect(topLeft, target);
    m_morphProgress = 0.0;
    m_morphing = true;
    m_morphTimer->start();
    update();
}

void BallWindow::onMorphTick() {
    if (!m_morphing) {
        m_morphTimer->stop();
        return;
    }
    m_morphProgress = std::min(1.0, m_morphProgress + 0.12);
    const qreal eased = 1.0 - qPow(1.0 - m_morphProgress, 3);
    const int w = qMax(8, int(m_morphFrom.width() + (m_morphTo.width() - m_morphFrom.width()) * eased));
    const int h = qMax(8, int(m_morphFrom.height() + (m_morphTo.height() - m_morphFrom.height()) * eased));
    const int x = int(m_morphFrom.x() + (m_morphTo.x() - m_morphFrom.x()) * eased);
    const int y = int(m_morphFrom.y() + (m_morphTo.y() - m_morphFrom.y()) * eased);
    setFixedSize(w, h);
    move(x, y);
    update();
    if (m_morphProgress >= 1.0) {
        m_morphTimer->stop();
        m_morphing = false;
        setFixedSize(m_morphTo.size());
        move(m_morphTo.topLeft());
        update();
    }
}

void BallWindow::onCollapse() {
    if (!m_hovered && m_state == Expanded) {
        applyState(Snapped);
    }
}

void BallWindow::onHoverTick() {
    const qreal step = (kHoverScale - 1.0) / kHoverFrames;
    qreal diff = m_hoverTarget - m_hoverScale;
    if (qAbs(diff) <= step * 0.5) {
        m_hoverScale = m_hoverTarget;
        m_hoverTimer->stop();
    } else {
        m_hoverScale += (diff > 0 ? step : -step);
    }
    update();
}

void BallWindow::onAnimTick() {
    m_spin = (m_spin + 8) % 360;
    update();
}

// ---------------------------------------------------------------- 鼠标

void BallWindow::mousePressEvent(QMouseEvent* event) {
    if (isNaiva()) {
        if (event->button() != Qt::LeftButton) {
            QWidget::mousePressEvent(event);
            return;
        }
        if (m_naivaFlying) {
            // 飞行中按下 = 抓住它（停下，不加额外速度）
            m_physTimer->stop();
            m_naivaFlying = false;
            m_naivaVel = QPointF(0, 0);
            logger::info("skin", QStringLiteral("奶娃被抓住，飞行停止"));
        }
        setCursor(Qt::ClosedHandCursor);
        m_naivaDrag = true;
        m_naivaDragMoved = false;
        m_naivaSamples.clear();
        m_naivaSamples.append({nowMs(), event->globalPosition().toPoint()});
        m_pressGlobal = event->globalPosition().toPoint();
        m_pressOrigin = pos();
        update();
        return;
    }
    if (event->button() == Qt::LeftButton) {
        m_pressed = true;
        m_moved = false;
        m_pressGlobal = event->globalPosition().toPoint();
        m_pressOrigin = pos();
        m_collapseTimer->stop();
    }
    QWidget::mousePressEvent(event);
}

void BallWindow::mouseMoveEvent(QMouseEvent* event) {
    if (isNaiva()) {
        const QPoint globalPos = event->globalPosition().toPoint();
        if (m_naivaDrag) {
            const QPoint delta = globalPos - m_pressGlobal;
            if (qAbs(delta.x()) > kClickTolerance || qAbs(delta.y()) > kClickTolerance) {
                m_naivaDragMoved = true;
            }
            move(m_pressOrigin + delta);
            const qint64 now = nowMs();
            m_naivaSamples.append({now, globalPos});
            m_naivaSamples = naiva::pruneSamples(m_naivaSamples, now);
            auto facing = naiva::facingFromVelocity(naiva::velocityFromSamples(m_naivaSamples, now).x());
            if (!facing.has_value() && m_naivaSamples.size() >= 2) {
                const int dx = globalPos.x() - m_naivaSamples.at(m_naivaSamples.size() - 2).pos.x();
                if (qAbs(dx) >= kClickTolerance) {
                    facing = dx < 0;
                }
            }
            if (facing.has_value() && *facing != m_naivaFacingLeft) {
                m_naivaFacingLeft = *facing;
            }
            update();
            return;
        }
        if (m_naivaHover && !m_naivaFlying) {
            const bool facing = naiva::facingFromCursor(event->position().x(), width() / 2.0);
            if (facing != m_naivaFacingLeft) {
                m_naivaFacingLeft = facing;
                update();
            }
        }
        return;
    }
    if (!m_pressed) {
        return;
    }
    const QPoint delta = event->globalPosition().toPoint() - m_pressGlobal;
    if (!m_moved && delta.manhattanLength() <= kClickTolerance) {
        return;
    }
    if (!m_moved) {
        m_moved = true;
        if (m_state != Floating) {
            const QPoint center = frameGeometry().center();
            m_state = Floating;
            m_edge = 0;
            setFixedSize(m_diameter, m_diameter);
            move(center.x() - m_diameter / 2, center.y() - m_diameter / 2);
            m_pressGlobal = event->globalPosition().toPoint();
            m_pressOrigin = pos();
            update();
            return;
        }
    }
    const QPoint target = m_pressOrigin + (event->globalPosition().toPoint() - m_pressGlobal);
    move(clampPosition(target, size(), screenArea()));
}

void BallWindow::mouseReleaseEvent(QMouseEvent* event) {
    if (isNaiva()) {
        if (event->button() != Qt::LeftButton || !m_naivaDrag) {
            return;
        }
        m_naivaDrag = false;
        m_pressGlobal = QPoint();
        m_pressOrigin = QPoint();
        naivaFinishRelease();
        if (m_naivaHover) {
            setCursor(Qt::PointingHandCursor);
        } else {
            unsetCursor();
        }
        // 备忘：飞出中不写配置（写盘可能卡一帧），等停稳在 onNaivaTick 里统一写。
        if (!m_naivaFlying) {
            m_config->setBallPos(pos());
        }
        update();
        return;
    }
    if (event->button() != Qt::LeftButton) {
        QWidget::mouseReleaseEvent(event);
        return;
    }
    const bool wasPressed = m_pressed;
    m_pressed = false;
    if (!wasPressed) {
        return;
    }
    if (!m_moved) {
        boostNow();
        return;
    }
    if (m_config->getBool("snap.enabled") && edgeDistance() <= m_config->getInt("snap.threshold")) {
        attachToEdge(nearestEdge());
    } else {
        m_edge = 0;
        if (m_state != Floating) {
            applyState(Floating);
        }
        move(clampPosition(pos(), size(), screenArea()));
    }
    m_config->setBallPos(pos());
    update();
}

void BallWindow::mouseDoubleClickEvent(QMouseEvent* event) {
    if (isNaiva()) {
        if (event->button() != Qt::LeftButton || m_naivaFlying) {
            return;
        }
        // 双击：先笑一下再加速（与 Python 版一致）
        naivaStartAnim(QStringLiteral("laugh"));
        boostNow();
        return;
    }
    QWidget::mouseDoubleClickEvent(event);
}

void BallWindow::enterEvent(QEnterEvent* event) {
    if (isNaiva()) {
        m_naivaHover = true;
        setCursor(Qt::PointingHandCursor);
        update();
        QWidget::enterEvent(event);
        return;
    }
    m_hovered = true;
    m_hoverTarget = kHoverScale;
    m_hoverTimer->start();
    m_collapseTimer->stop();
    if (m_state == Snapped) {
        applyState(Expanded);
    }
    QWidget::enterEvent(event);
}

void BallWindow::leaveEvent(QEvent* event) {
    if (isNaiva()) {
        m_naivaHover = false;
        if (!m_naivaDrag) {
            unsetCursor();
        }
        update();
        QWidget::leaveEvent(event);
        return;
    }
    m_hovered = false;
    m_hoverTarget = 1.0;
    m_hoverTimer->start();
    if (m_state == Expanded) {
        m_collapseTimer->start(m_config->getInt("snap.collapse_delay_ms"));
    }
    QWidget::leaveEvent(event);
}

void BallWindow::contextMenuEvent(QContextMenuEvent* event) {
    if (isNaiva()) {
        // 奶娃菜单每次现建：动画可播状态、音量/气泡勾选都要反映最新配置
        QMenu* menu = buildBallMenu(this);
        extendSkinMenu(menu);
        menu->popup(event->globalPos());
        connect(menu, &QMenu::aboutToHide, menu, &QObject::deleteLater);
    } else if (m_menu != nullptr) {
        m_menu->popup(event->globalPos());
    }
    event->accept();
}

// ---------------------------------------------------------------- 加速

void BallWindow::boostNow() {
    if (m_busy) {
        logger::info("ball", QStringLiteral("上一次加速还没结束，忽略本次点击"));
        return;
    }
    const qint64 interval = m_config->getInt("boost.min_interval_ms");
    if (m_clock.isValid() && nowMs() - m_lastBoostMs < interval) {
        logger::info("ball", QStringLiteral("距上次加速不足 %1ms，忽略本次点击").arg(interval));
        return;
    }
    m_lastBoostMs = nowMs();
    m_busy = true;
    m_spin = 0;
    m_animTimer->start();
    update();
    emit busyChanged(true);

    auto* task = new BoostTask(m_config->getString("boost.deep_strength"));
    connect(task, &BoostTask::finished, this, &BallWindow::onBoostFinished);
    QThreadPool::globalInstance()->start(task);
}

void BallWindow::onBoostFinished(const BoostResult& result) {
    if (result.ok && result.elapsedMs < 100) {
        // 间隔太短，给用户一个提示但不算失败
    }
    m_busy = false;
    m_animTimer->stop();
    m_spin = 0;
    m_mem = sampleMem();
    emit busyChanged(false);
    m_pulseT = 0.0;
    m_pulseTimer->start();
    update();

    if (result.ok) {
        const QString title = result.source == QLatin1String("deep")
                                  ? QStringLiteral("深度加速完成")
                                  : QStringLiteral("普通加速完成");
        const QString text = QStringLiteral("%1 · 已释放 %2 MB").arg(title).arg(result.freedMB);
        QString sub = QStringLiteral("内存 %1% → %2%  ·  耗时 %3 ms")
                          .arg(result.percentBefore)
                          .arg(result.percentAfter)
                          .arg(result.elapsedMs);
        if (!result.note.isEmpty()) {
            sub += QStringLiteral("  ·  ") + result.note;
        }
        showToast(text, sub, true);
        logger::info("ball", QStringLiteral("加速完成（%1），浮层已提示").arg(result.source));
    } else {
        const QString title = result.source == QLatin1String("deep")
                                  ? QStringLiteral("深度加速没成功")
                                  : QStringLiteral("加速没成功");
        showToast(title, result.error, false);
    }
}

// 备忘：设置窗口只建一次，再点「设置」就把已有窗口抬到前面，不重复建。
void BallWindow::openSettings() {
    if (m_settings == nullptr) {
        m_settings = new SettingsWindow(m_config);
    }
    m_settings->reloadFromConfig();
    m_settings->show();
    m_settings->raise();
    m_settings->activateWindow();
}

// 备忘：清理窗口也懒建，第一次点菜单才真正扫描；窗口不设 WA_DeleteOnClose，关掉只是 hide，下次还在。
void BallWindow::openCleanWindow() {
    if (m_clean == nullptr) {
        m_clean = new CleanWindow(m_config);
    }
    m_clean->show();
    m_clean->raise();
    m_clean->activateWindow();
}

// 备忘：剪贴板窗口的数据源由 main 建好再塞进来，这里只负责懒建窗口和抬手。
void BallWindow::attachClipboard(ClipStore* store, ClipListener* listener) {
    m_clipStore = store;
    m_clipListener = listener;
}

void BallWindow::openClipWindow() {
    if (m_clipStore == nullptr) {
        toastPlaceholder(QStringLiteral("剪贴板历史"));
        return;
    }
    if (m_clipWindow == nullptr) {
        m_clipWindow = new ClipWindow(m_clipStore, m_clipListener);
    }
    m_clipWindow->reload();
    m_clipWindow->show();
    m_clipWindow->raise();
    m_clipWindow->activateWindow();
}

// 备忘：校园网窗口只建一次，关掉只是 hide；重新打开时刷新当前 WiFi/日志。
void BallWindow::openCampusWindow() {
    if (m_campus == nullptr) {
        m_campus = new CampusWindow(m_config);
    }
    m_campus->show();
    m_campus->raise();
    m_campus->activateWindow();
}

void BallWindow::toastPlaceholder(const QString& what) {
    showToast(what, QStringLiteral("后续阶段接入，先做好球体"), false);
}

void BallWindow::showToast(const QString& text, const QString& sub, bool large) {
    if (m_toast == nullptr) {
        return;
    }
    m_toast->showToast(text, sub, large, frameGeometry(), m_edge == 4 ? 3 : 0);
}

void BallWindow::captureDebug(const QString& dir) {
    QDir().mkpath(dir);
    if (isNaiva()) {
        m_capturing = true;
        const auto save = [this, dir](const char* name) {
            grab().save(dir + "/" + QString::fromLatin1(name));
        };
        naivaStopAnim();
        m_naivaHover = false;
        m_naivaFacingLeft = false;
        update();
        QCoreApplication::processEvents();
        save("naiva-idle.png");
        m_naivaHover = true;
        update();
        QCoreApplication::processEvents();
        save("naiva-hover-bubble.png");
        const QString clip = naiva::hasClip(QStringLiteral("laugh")) ? QStringLiteral("laugh")
                             : (naiva::hasClip(QStringLiteral("dance2")) ? QStringLiteral("dance2") : QString());
        if (!clip.isEmpty()) {
            naivaStartAnim(clip);
            m_animIndex = 0;
            update();
            QCoreApplication::processEvents();
            save("naiva-anim-0.png");
            m_animIndex = qMin(30, m_animMeta.frameCount - 1);
            update();
            QCoreApplication::processEvents();
            save("naiva-anim-30.png");
            naivaStopAnim();
        }
        m_naivaHover = false;
        m_capturing = false;
        update();
        return;
    }
    const auto saveState = [this, dir](const char* name) {
        grab().save(dir + "/" + QString::fromLatin1(name));
    };
    saveState("ball-floating.png");

    const QPoint center = frameGeometry().center();
    m_edge = 2;
    m_state = Snapped;
    setFixedSize(visualSize());
    move(flushPosition(center, visualSize(), screenArea(), 2));
    update();
    QCoreApplication::processEvents();
    saveState("ball-bar.png");

    m_edge = 0;
    m_state = Floating;
    setFixedSize(visualSize());
    move(flushPosition(center, visualSize(), screenArea(), 0));
    m_hovered = true;
    m_hoverScale = 1.06;
    update();
    QCoreApplication::processEvents();
    saveState("ball-hover.png");
    m_hovered = false;
    m_hoverScale = 1.0;
}

// ---------------------------------------------------------------- 采集

void BallWindow::onPollMem() {
    const int previous = m_mem.percent;
    m_mem = sampleMem();
    update();
    if (m_mem.valid && m_mem.percent != previous) {
        emit percentChanged(m_mem.percent);
    }
}

void BallWindow::onPollDisk() {
    m_disk = sampleSystemDisk();
    m_diskLow = m_disk.valid && m_disk.freePercent < m_config->getInt("disk.warn_percent");
    update();
}

// ---------------------------------------------------------------- 绘制

void BallWindow::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);
    if (isNaiva()) {
        naivaPaint(p);
        return;
    }
    if (m_state == Snapped) {
        paintBar(p);
    } else {
        paintBall(p);
    }
}

void BallWindow::paintBall(QPainter& p) {
    const int percent = m_mem.percent;
    const QColor color = theme::percentColor(percent);
    const QRect rect = this->rect();
    const qreal cx = rect.center().x();
    const qreal cy = rect.center().y();
    const qreal baseR = std::min(rect.width(), rect.height()) / 2.0 - 3;
    const qreal r = baseR * qBound<qreal>(0.5, m_hoverScale, 1.15);

    if (m_hovered || m_busy) {
        const QColor ringColor = theme::ringHover();
        QPen pen(ringColor);
        pen.setWidthF(std::max(1.5, r * 0.08));
        p.setPen(pen);
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(rect.center(), int(r - pen.widthF()), int(r - pen.widthF()));
    }

    QRadialGradient grad(cx - r * 0.30, cy - r * 0.35, r * 1.55);
    grad.setColorAt(0.00, color.lighter(150));
    grad.setColorAt(0.55, color);
    grad.setColorAt(1.00, theme::darken(color));
    p.setPen(Qt::NoPen);
    p.setBrush(grad);
    p.drawEllipse(rect.center(), int(r), int(r));

    QRadialGradient highlight(cx - r * 0.35, cy - r * 0.45, r * 0.9);
    highlight.setColorAt(0.0, QColor(255, 255, 255, 120));
    highlight.setColorAt(1.0, QColor(255, 255, 255, 0));
    p.setBrush(highlight);
    p.drawEllipse(rect.center(), int(r), int(r));

    QLinearGradient shade(0, cy, 0, cy + r);
    shade.setColorAt(0.0, QColor(0, 0, 0, 0));
    shade.setColorAt(1.0, QColor(0, 0, 0, 64));
    p.setBrush(shade);
    p.drawEllipse(rect.center(), int(r * 0.86), int(r * 0.86));

    QPen inner(QColor(255, 255, 255, 70));
    inner.setWidthF(std::max(1.0, r * 0.045));
    p.setPen(inner);
    p.setBrush(Qt::NoBrush);
    p.drawEllipse(rect.center(), int(r * 0.97), int(r * 0.97));

    const qreal arcW = std::max(2.5, baseR * 0.075);
    const qreal arcR = baseR - arcW / 2 - 1;
    const QRect arcRect(int(cx - arcR), int(cy - arcR), int(arcR * 2), int(arcR * 2));
    QPen track(QColor(255, 255, 255, 46));
    track.setWidthF(arcW);
    track.setCapStyle(Qt::RoundCap);
    p.setPen(track);
    p.setBrush(Qt::NoBrush);
    p.drawArc(arcRect, 90 * 16, -360 * 16);

    const int span = qRound(qBound(0, percent, 100) * 3.6);
    if (span > 0) {
        QPen prog(QColor(255, 255, 255, 232));
        prog.setWidthF(arcW);
        prog.setCapStyle(Qt::RoundCap);
        p.setPen(prog);
        p.drawArc(arcRect, 90 * 16, -span * 16);
    }

    if (m_diskLow) {
        const QColor warnColor = theme::diskWarn();
        QPen pen(warnColor);
        pen.setWidthF(std::max(2.0, r * 0.13));
        p.setPen(pen);
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(rect.center(), int(r - pen.widthF() / 2), int(r - pen.widthF() / 2));
    }

    if (m_busy) {
        QPen pen(QColor(255, 255, 255, 220));
        pen.setWidthF(std::max(2.0, r * 0.12));
        pen.setCapStyle(Qt::RoundCap);
        p.setPen(pen);
        p.setBrush(Qt::NoBrush);
        const QRect spinRect = rect.adjusted(int(r * 0.28), int(r * 0.28), -int(r * 0.28), -int(r * 0.28));
        p.drawArc(spinRect, -m_spin * 16, 120 * 16);
    }

    if (m_pulseT >= 0.0 && m_pulseT <= 1.0) {
        const qreal eased = 1.0 - qPow(1.0 - m_pulseT, 3);
        const qreal ringR = baseR * (0.55 + 0.43 * eased);
        const int alpha = int(170 * (1.0 - m_pulseT));
        QPen pen(QColor(255, 255, 255, alpha));
        pen.setWidthF(std::max(1.2, baseR * 0.07 * (1.0 - m_pulseT * 0.6)));
        p.setPen(pen);
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(rect.center(), int(ringR), int(ringR));
    }

    QString text;
    if (m_busy) {
        text = QStringLiteral("加速中");
    } else if (m_config->getBool("ball.show_percent")) {
        text = m_mem.valid ? QStringLiteral("%1%").arg(percent) : QStringLiteral("--");
    } else {
        text = brandText();
    }

    QFont font(QStringLiteral("Microsoft YaHei UI"));
    font.setPixelSize(std::max(11, int(r * (m_busy ? 0.34 : 0.42))));
    font.setBold(true);
    p.setFont(font);
    p.setPen(QPen(QColor(0, 0, 0, 110)));
    const QPoint offsets[4] = {QPoint(-1, 0), QPoint(1, 0), QPoint(0, -1), QPoint(0, 1)};
    for (const QPoint& d : offsets) {
        p.drawText(rect.translated(d), Qt::AlignCenter, text);
    }
    QPen textPen(theme::text());
    p.setPen(textPen);
    p.drawText(rect, Qt::AlignCenter, text);
}

void BallWindow::paintBar(QPainter& p) {
    const int percent = m_mem.percent;
    const QColor color = theme::percentColor(percent);
    const QRect rect = this->rect().adjusted(0, 0, -1, -1);
    const qreal radius = std::min(rect.width(), rect.height()) / 2.0;

    QLinearGradient grad;
    if (m_edge == 1 || m_edge == 2) {
        grad = QLinearGradient(0, rect.top(), rect.width(), rect.top());
    } else {
        grad = QLinearGradient(rect.left(), 0, rect.left(), rect.height());
    }
    grad.setColorAt(0.0, theme::darken(color));
    grad.setColorAt(0.5, color);
    grad.setColorAt(1.0, theme::darken(color));

    p.setPen(Qt::NoPen);
    p.setBrush(grad);
    p.drawRoundedRect(rect, radius, radius);

    QColor accent = theme::ringHover();
    accent.setAlpha((m_hovered || m_busy) ? 150 : 90);
    p.setBrush(accent);
    const int i = 3;
    if (m_edge == 1) {
        p.drawRoundedRect(QRect(rect.right() - i + 1, rect.top() + 6, i, rect.height() - 12), 1.5, 1.5);
    } else if (m_edge == 2) {
        p.drawRoundedRect(QRect(rect.left(), rect.top() + 6, i, rect.height() - 12), 1.5, 1.5);
    } else if (m_edge == 3) {
        p.drawRoundedRect(QRect(rect.left() + 6, rect.bottom() - i + 1, rect.width() - 12, i), 1.5, 1.5);
    } else if (m_edge == 4) {
        p.drawRoundedRect(QRect(rect.left() + 6, rect.top(), rect.width() - 12, i), 1.5, 1.5);
    }

    if (m_busy) {
        QPen pen(QColor(255, 255, 255, 220));
        pen.setWidthF(2.0);
        p.setPen(pen);
        p.setBrush(Qt::NoBrush);
        const QRect inner = rect.adjusted(4, 4, -4, -4);
        p.drawArc(inner, -m_spin * 16, 120 * 16);
    }
}
