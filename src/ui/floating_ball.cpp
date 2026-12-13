// 备忘：奶娃球只负责「画、拖、扔、动画、右键菜单」；加速逻辑通过信号交给工作台。
// 提醒（Qt）：透明窗口 + 16ms 物理定时器只在抛出后运行，停稳立刻停表，不常驻耗电。
#include "ui/floating_ball.h"

#include "ui/rounded_menu.h"

#include "core/config.h"
#include "core/log.h"
#include "core/meminfo.h"
#include "services/audio_player.h"

#include <QAction>
#include <QContextMenuEvent>
#include <QEnterEvent>
#include <QFont>
#include <QFontMetrics>
#include <QGuiApplication>
#include <QHideEvent>
#include <QLabel>
#include <QMenu>
#include <QMoveEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QScreen>
#include <QTimer>
#include <QtMath>

FloatingBall::FloatingBall(Config* config, QWidget* parent)
    : QWidget(parent, Qt::FramelessWindowHint | Qt::Tool | Qt::WindowStaysOnTopHint)
    , m_config(config) {
    setAttribute(Qt::WA_TranslucentBackground, true);
    setAttribute(Qt::WA_ShowWithoutActivating, true);
    setWindowTitle(QStringLiteral("奶娃加速球"));
    setMouseTracking(true);
    setCursor(Qt::PointingHandCursor);
    m_clock.start();

    m_sprites.load();
    m_physTimer = new QTimer(this);
    m_physTimer->setInterval(naiva::kFpsMs);
    m_physTimer->setTimerType(Qt::PreciseTimer);
    connect(m_physTimer, &QTimer::timeout, this, &FloatingBall::tickPhysics);

    m_animTimer = new QTimer(this);
    m_animTimer->setInterval(50);
    connect(m_animTimer, &QTimer::timeout, this, &FloatingBall::tickAnimation);

    m_resultTimer = new QTimer(this);
    m_resultTimer->setSingleShot(true);
    m_resultTimer->setInterval(5000);
    connect(m_resultTimer, &QTimer::timeout, this, &FloatingBall::hideResultBubble);

    m_clickTimer = new QTimer(this);
    m_clickTimer->setSingleShot(true);
    m_clickTimer->setInterval(220);
    connect(m_clickTimer, &QTimer::timeout, this, [this] {
        if (!m_pendingSingleClick) {
            return;
        }
        m_pendingSingleClick = false;
        if (!m_animMeta.valid) {
            emit boostRequested();
        }
    });

    m_resultBubble = new QLabel(nullptr, Qt::ToolTip | Qt::FramelessWindowHint |
                                            Qt::WindowStaysOnTopHint |
                                            Qt::WindowTransparentForInput |
                                            Qt::WindowDoesNotAcceptFocus |
                                            Qt::NoDropShadowWindowHint);
    m_resultBubble->setAttribute(Qt::WA_TranslucentBackground, true);
    m_resultBubble->setAttribute(Qt::WA_ShowWithoutActivating, true);
    m_resultBubble->setAttribute(Qt::WA_TransparentForMouseEvents, true);
    m_resultBubble->setTextFormat(Qt::PlainText);
    m_resultBubble->setAlignment(Qt::AlignCenter);
    m_resultBubble->setStyleSheet(QStringLiteral(
        "QLabel { background: #F5C451; color: #1B1A14; border-radius: 9px;"
        " padding: 5px 10px; font-family: 'Microsoft YaHei UI';"
        " font-size: 12px; font-weight: 600; }"));
    m_resultBubble->hide();

    applyGeometry();
}

FloatingBall::~FloatingBall() {
    if (m_resultBubble != nullptr) {
        delete m_resultBubble;
        m_resultBubble = nullptr;
    }
    if (m_audio != nullptr) {
        m_audio->stop();
        delete m_audio;
        m_audio = nullptr;
    }
}

QRect FloatingBall::screenBounds() const {
    QRect rect;
    for (QScreen* s : QGuiApplication::screens()) {
        const QRect g = s->availableGeometry();
        rect = rect.isNull() ? g : rect.united(g);
    }
    if (rect.isNull()) {
        QScreen* s = QGuiApplication::primaryScreen();
        rect = s != nullptr ? s->availableGeometry() : QRect(0, 0, 1920, 1080);
    }
    return rect;
}

void FloatingBall::clampToScreen() {
    move(naiva::clampToBounds(QPointF(pos()), size(), screenBounds()).toPoint());
}

void FloatingBall::applyGeometry() {
    m_diameter = qBound(64, m_config->getInt(QStringLiteral("ball.size"), 88), 160);
    const QSize target = naiva::windowSize(m_diameter, m_sprites.maxAspect());
    if (size() != target) {
        const QPoint center = frameGeometry().center();
        setFixedSize(target);
        move(center.x() - target.width() / 2, center.y() - target.height() / 2);
    }
    clampToScreen();
    update();
}

void FloatingBall::showSaved() {
    applyGeometry();
    const int x = m_config->getInt(QStringLiteral("ball.x"), -1);
    const int y = m_config->getInt(QStringLiteral("ball.y"), -1);
    if (x < 0 || y < 0) {
        const QRect area = screenBounds();
        move(area.right() - width() + 1 - 24, area.bottom() - height() + 1 - 48);
    } else {
        move(x, y);
    }
    clampToScreen();
    show();
    raise();
}

void FloatingBall::savePosition() {
    m_config->set(QStringLiteral("ball.x"), x());
    m_config->set(QStringLiteral("ball.y"), y());
    m_config->save();
}

void FloatingBall::applySettings() {
    applyGeometry();
}

void FloatingBall::resetState() {
    m_physTimer->stop();
    m_flying = false;
    m_dragging = false;
    m_dragMoved = false;
    m_velocity = QPointF(0, 0);
    m_samples.clear();
    m_facingLeft = false;
}

void FloatingBall::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);

    if (!m_sprites.ready()) {
        const QRectF circle(4, 4, width() - 8, height() - 8);
        p.setPen(QPen(QColor(255, 255, 255, 50), 1));
        p.setBrush(QColor(QStringLiteral("#F5C451")));
        p.drawEllipse(circle);
        QFont f(QStringLiteral("Microsoft YaHei UI"));
        f.setBold(true);
        f.setPixelSize(30);
        p.setFont(f);
        p.setPen(QColor(QStringLiteral("#1B1A14")));
        p.drawText(rect(), Qt::AlignCenter, QStringLiteral("奶"));
        return;
    }

    if (m_animMeta.valid) {
        const QRect ch = naiva::characterRect(rect());
        const int targetH = qMin(m_diameter, qMax(24, int(ch.width() / qMax<qreal>(0.15, m_animMeta.canvasAspect))));
        const QPixmap frame = m_frames.pixmap(m_animName, m_animIndex, targetH);
        if (!frame.isNull()) {
            p.drawPixmap(ch.center().x() - frame.width() / 2, ch.bottom() - frame.height() + 1, frame);
            return;
        }
    }

    QString key;
    if (m_dragging || m_flying || m_hover) {
        key = m_facingLeft ? QStringLiteral("hover_left") : QStringLiteral("hover_right");
    } else {
        key = m_facingLeft ? QStringLiteral("idle_left") : QStringLiteral("idle_right");
    }
    const QPixmap sprite = m_sprites.pixmap(key, m_diameter);
    const bool showBubble = m_config->getBool(QStringLiteral("skin.bubble"), true) && m_hover &&
                            !m_dragging && !m_flying && !m_animMeta.valid && !m_resultVisible;
    const MemInfo mem = readMemInfo();
    naiva::paint(p, rect(), sprite, mem.valid ? mem.percent : 60, showBubble);
}

void FloatingBall::showBoostProgress(bool deep) {
    // 深度加速要跑几秒；先给一个不被 5 秒结果计时器收走的气泡，避免看起来没反应。
    showResultText(deep ? QStringLiteral("深度加速中…") : QStringLiteral("正在加速…"), 15000);
}

void FloatingBall::showBoostResult(qint64 releasedBytes, bool deep) {
    const qint64 mb = qMax<qint64>(0, releasedBytes) / (1024 * 1024);
    if (mb >= 1024) {
        m_resultText = QStringLiteral("%1 %2G")
                           .arg(deep ? QStringLiteral("深度") : QStringLiteral("普通"))
                           .arg(double(mb) / 1024.0, 0, 'f', 1);
    } else {
        m_resultText = QStringLiteral("%1 %2M")
                           .arg(deep ? QStringLiteral("深度") : QStringLiteral("普通"))
                           .arg(mb);
    }
    showResultText(m_resultText, 5000);
}

void FloatingBall::showBoostError(bool deep) {
    showResultText(deep ? QStringLiteral("深度加速失败") : QStringLiteral("加速失败"), 5000);
}

void FloatingBall::showResultText(const QString& text, int timeoutMs) {
    m_resultText = text;
    m_resultVisible = true;
    m_resultTimer->start(timeoutMs);
    if (!isVisible()) {
        hideResultBubble();
        return;
    }
    m_resultBubble->setText(m_resultText);
    m_resultBubble->adjustSize();
    positionResultBubble();
    m_resultBubble->show();
    m_resultBubble->raise();
    update();
}

void FloatingBall::positionResultBubble() {
    if (m_resultBubble == nullptr || !m_resultVisible) {
        return;
    }
    const QRect body = naiva::characterRect(rect());
    const QPoint anchor = mapToGlobal(QPoint(body.center().x(), body.top()));
    m_resultBubble->adjustSize();
    QPoint target(anchor.x() - m_resultBubble->width() / 2,
                  anchor.y() - m_resultBubble->height() - 6);
    const QRect area = screenBounds();
    target.setX(qBound(area.left() + 4, target.x(), area.right() - m_resultBubble->width() - 4));
    target.setY(qBound(area.top() + 4, target.y(), area.bottom() - m_resultBubble->height() - 4));
    m_resultBubble->move(target);
}

void FloatingBall::hideResultBubble() {
    m_resultVisible = false;
    m_resultTimer->stop();
    if (m_resultBubble != nullptr) {
        m_resultBubble->hide();
    }
    update();
}

void FloatingBall::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        if (!naiva::characterRect(rect()).contains(event->position().toPoint())) {
            event->ignore();
            return;
        }
        if (m_clickTimer->isActive()) {
            m_clickTimer->stop();
            m_pendingSingleClick = false;
        }
        if (m_flying) {
            m_flying = false;
            m_physTimer->stop();
            m_velocity = QPointF(0, 0);
        }
        m_pressed = true;
        m_dragging = true;
        m_dragMoved = false;
        m_pressGlobal = event->globalPosition().toPoint();
        m_pressOrigin = pos();
        m_samples.clear();
        m_samples.append({m_clock.elapsed(), m_pressGlobal});
        event->accept();
        return;
    }
    QWidget::mousePressEvent(event);
}

void FloatingBall::mouseMoveEvent(QMouseEvent* event) {
    if (m_pressed && (event->buttons() & Qt::LeftButton)) {
        const QPoint global = event->globalPosition().toPoint();
        if (!m_dragMoved && (global - m_pressGlobal).manhattanLength() > 4) {
            m_dragMoved = true;
        }
        if (m_dragMoved) {
            move(m_pressOrigin + (global - m_pressGlobal));
            m_samples.append({m_clock.elapsed(), global});
            m_samples = naiva::pruneSamples(m_samples, m_clock.elapsed());
            const QPointF v = naiva::velocityFromSamples(m_samples, m_clock.elapsed());
            const auto facing = naiva::facingFromVelocity(v.x());
            if (facing.has_value()) {
                m_facingLeft = *facing;
            }
            update();
        }
        event->accept();
        return;
    }
    QWidget::mouseMoveEvent(event);
}

void FloatingBall::mouseReleaseEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton && m_pressed) {
        m_pressed = false;
        if (m_dragMoved) {
            finishRelease();
        } else {
            m_dragging = false;
            if (!m_animMeta.valid) {
                m_pendingSingleClick = true;
                m_clickTimer->start();
            }
        }
        update();
        event->accept();
        return;
    }
    QWidget::mouseReleaseEvent(event);
}

void FloatingBall::mouseDoubleClickEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        if (!naiva::characterRect(rect()).contains(event->position().toPoint())) {
            event->ignore();
            return;
        }
        if (m_clickTimer->isActive()) {
            m_clickTimer->stop();
        }
        m_pendingSingleClick = false;
        m_pressed = false;
        m_dragging = false;
        m_dragMoved = false;
        startAnimation(QStringLiteral("laugh"));
        emit deepBoostRequested(QStringLiteral("standard"));
        event->accept();
        return;
    }
    QWidget::mouseDoubleClickEvent(event);
}

void FloatingBall::moveEvent(QMoveEvent* event) {
    QWidget::moveEvent(event);
    positionResultBubble();
}

void FloatingBall::hideEvent(QHideEvent* event) {
    hideResultBubble();
    QWidget::hideEvent(event);
}

void FloatingBall::finishRelease() {
    m_dragging = false;
    if (!m_dragMoved) {
        m_samples.clear();
        return;
    }
    const qint64 now = m_clock.elapsed();
    const QPointF vel = naiva::velocityFromSamples(m_samples, now);
    const bool throwIt = naiva::shouldThrowNow(m_samples, now);
    m_samples.clear();
    if (throwIt) {
        m_velocity = vel;
        m_flying = true;
        const auto facing = naiva::facingFromVelocity(vel.x());
        if (facing.has_value()) {
            m_facingLeft = *facing;
        }
        m_physTimer->start();
        tickPhysics();
    } else {
        m_velocity = QPointF(0, 0);
        m_flying = false;
        clampToScreen();
        savePosition();
    }
}

void FloatingBall::tickPhysics() {
    if (!m_flying) {
        m_physTimer->stop();
        return;
    }
    const naiva::PhysicsResult r = naiva::physicsStep(QPointF(pos()), m_velocity, size(), screenBounds());
    move(r.pos.toPoint());
    m_velocity = r.vel;
    const auto facing = naiva::facingFromVelocity(r.vel.x());
    if (facing.has_value() && *facing != m_facingLeft) {
        m_facingLeft = *facing;
    }
    if (r.stopped) {
        m_physTimer->stop();
        m_flying = false;
        savePosition();
    }
    update();
}

void FloatingBall::startAnimation(const QString& name) {
    if (!m_sprites.ready()) {
        return;
    }
    const naiva::AnimMeta meta = naiva::loadMeta(name);
    if (!meta.valid) {
        applog::warn(QStringLiteral("动画素材缺失：%1").arg(name));
        return;
    }
    stopAnimation();
    m_animMeta = meta;
    m_animName = name;
    m_animIndex = 0;
    m_frames.pixmap(m_animName, 0, m_diameter);
    m_animClock.start();
    m_animTimer->start();
    playAudio(meta);
    update();
}

void FloatingBall::stopAnimation() {
    if (m_animTimer != nullptr) {
        m_animTimer->stop();
    }
    if (m_audio != nullptr) {
        m_audio->stop();
    }
    m_animMeta = naiva::AnimMeta();
    m_animName.clear();
    m_animIndex = 0;
    update();
}

void FloatingBall::tickAnimation() {
    if (!m_animMeta.valid) {
        m_animTimer->stop();
        return;
    }
    const qint64 ms = m_animClock.elapsed();
    const qint64 duration = qint64(double(m_animMeta.frameCount) * 1000.0 / m_animMeta.fps);
    if (ms >= duration) {
        stopAnimation();
        return;
    }
    const int idx = naiva::frameIndex(m_animMeta, ms);
    if (idx != m_animIndex) {
        m_animIndex = idx;
        update();
    }
}

void FloatingBall::playAudio(const naiva::AnimMeta& meta) {
    if (!m_config->getBool(QStringLiteral("skin.sound"), true)) {
        return;
    }
    if (m_audio == nullptr) {
        m_audio = new WavPlayer();
    }
    const QString file = meta.audio.isEmpty() ? QStringLiteral("audio.wav") : meta.audio;
    m_audio->playAsync(naiva::clipDir(meta.name) + QLatin1Char('/') + file,
                       m_config->getInt(QStringLiteral("skin.volume"), 70));
}

void FloatingBall::enterEvent(QEnterEvent* event) {
    m_hover = true;
    update();
    QWidget::enterEvent(event);
}

void FloatingBall::leaveEvent(QEvent* event) {
    m_hover = false;
    update();
    QWidget::leaveEvent(event);
}

void FloatingBall::showSkinMenu(QMenu* menu) {
    auto* anim = new RoundedMenu(QStringLiteral("动画"), menu);
    menu->addMenu(anim);
    anim->addAction(QStringLiteral("跳舞1"), this, [this] { startAnimation(QStringLiteral("dance1")); });
    anim->addAction(QStringLiteral("跳舞2"), this, [this] { startAnimation(QStringLiteral("dance2")); });
    anim->addAction(QStringLiteral("跳舞3"), this, [this] { startAnimation(QStringLiteral("dance3")); });
    anim->addAction(QStringLiteral("笑一下"), this, [this] { startAnimation(QStringLiteral("laugh")); });
    anim->addSeparator();
    anim->addAction(QStringLiteral("停止当前动画"), this, &FloatingBall::stopAnimation);

    auto* sound = new RoundedMenu(QStringLiteral("声音"), menu);
    menu->addMenu(sound);
    const int volume = m_config->getInt(QStringLiteral("skin.volume"), 70);
    for (int v : {0, 25, 50, 75, 100}) {
        QAction* a = sound->addAction(QStringLiteral("%1%").arg(v));
        a->setCheckable(true);
        a->setChecked(v == volume);
        connect(a, &QAction::triggered, this, [this, v] {
            m_config->set(QStringLiteral("skin.volume"), v);
            m_config->set(QStringLiteral("skin.sound"), v > 0);
            m_config->save();
        });
    }
    sound->addSeparator();
    QAction* muted = sound->addAction(QStringLiteral("静音"));
    muted->setCheckable(true);
    muted->setChecked(!m_config->getBool(QStringLiteral("skin.sound"), true));
    connect(muted, &QAction::toggled, this, [this](bool on) {
        m_config->set(QStringLiteral("skin.sound"), !on);
        m_config->save();
    });

    QAction* bubble = menu->addAction(QStringLiteral("显示内存气泡"));
    bubble->setCheckable(true);
    bubble->setChecked(m_config->getBool(QStringLiteral("skin.bubble"), true));
    connect(bubble, &QAction::toggled, this, [this](bool on) {
        m_config->set(QStringLiteral("skin.bubble"), on);
        m_config->save();
        update();
    });

    menu->addAction(QStringLiteral("加速球设置…"), this, &FloatingBall::settingsRequested);
}

void FloatingBall::contextMenuEvent(QContextMenuEvent* event) {
    RoundedMenu menu(this);
    menu.addAction(QStringLiteral("打开工作台"), this, &FloatingBall::openRequested);
    menu.addAction(QStringLiteral("立即加速"), this, &FloatingBall::boostRequested);
    if (m_config->getBool(QStringLiteral("clipboard.ball_menu"), true)) {
        menu.addAction(QStringLiteral("打开小剪切板"), this, &FloatingBall::clipboardRequested);
    }
    menu.addSeparator();
    showSkinMenu(&menu);
    menu.addSeparator();
    menu.addAction(QStringLiteral("隐藏悬浮球"), this, &FloatingBall::hideRequested);
    menu.exec(event->globalPos());
}
