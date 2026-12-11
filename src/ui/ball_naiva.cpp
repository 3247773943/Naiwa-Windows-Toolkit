#include "ui/ball.h"

#include "core/config.h"
#include "core/log.h"
#include "services/audio_player.h"
#include "ui/naiva.h"
#include "ui/naiva_anim.h"

#include <QAction>
#include <QGuiApplication>
#include <QMenu>
#include <QPainter>
#include <QScreen>
#include <QTimer>
#include <QtMath>

#include <utility>

// ---------------------------------------------------------------- 尺寸与几何

QSize BallWindow::naivaVisualSize() const {
    // 播放动画时不改窗口尺寸（透明分层窗口 resize 在部分机器上会冻一下），
    // 动画帧缩放到现有窗口里画，见 naivaFrame()/naivaPaint()
    return naiva::windowSize(m_diameter, m_sprites.maxAspect());
}

QRect BallWindow::naivaBounds() const {
    // 物理碰撞边界：所有屏幕可用区域的并集（多屏可跨屏飞，避开任务栏）
    QRect rect;
    for (QScreen* s : QGuiApplication::screens()) {
        const QRect g = s->availableGeometry();
        rect = rect.isNull() ? g : rect.united(g);
    }
    return rect.isNull() ? screenArea() : rect;
}

void BallWindow::applySkin() {
    const QString skin = m_config->getString("ball.skin");
    if (skin == m_skin && (m_sprites.ready() || !isNaiva())) {
        return;
    }
    naivaStopAnim();
    naivaResetState();
    m_skin = skin;
    if (isNaiva() && !m_sprites.load()) {
        logger::warn("skin", QStringLiteral("奶娃素材缺失，回退默认皮肤"));
        m_skin = QStringLiteral("default");
        m_config->set("ball.skin", QStringLiteral("default"));
        unsetCursor();
        naivaApplyGeometry();
        m_state = Floating;
        m_edge = 0;
        update();
        return;
    }
    if (isNaiva()) {
        logger::info("skin", QStringLiteral("已启用奶娃皮肤（%1）").arg(m_config->getString("ball.skin")));
        m_state = Floating;
        m_edge = 0;
        setCursor(Qt::PointingHandCursor);
    } else {
        unsetCursor();
    }
    naivaApplyGeometry();
    update();
}

void BallWindow::naivaApplyGeometry() {
    if (isNaiva()) {
        const QSize target = naivaVisualSize();
        if (size() != target) {
            const QPoint center = frameGeometry().center();
            setFixedSize(target);
            move(center.x() - target.width() / 2, center.y() - target.height() / 2);
        }
        move(clampPosition(pos(), size(), naivaBounds()));
        update();
        return;
    }
    const QPoint center = frameGeometry().center();
    setFixedSize(visualSize());
    if (m_edge != 0) {
        move(flushPosition(center, visualSize(), screenArea(), m_edge));
    } else {
        move(clampPosition(pos(), size(), screenArea()));
    }
    update();
}

void BallWindow::naivaResetState() {
    m_physTimer->stop();
    m_naivaFlying = false;
    m_naivaDrag = false;
    m_naivaDragMoved = false;
    m_naivaHover = false;
    m_naivaVel = QPointF(0, 0);
    m_naivaSamples.clear();
    m_naivaFacingLeft = false;
}

// ---------------------------------------------------------------- 绘制

QPixmap BallWindow::naivaFrame() {
    if (!m_animMeta.valid) {
        return {};
    }
    const QRect ch = naiva::characterRect(rect());
    // 比角色区还宽的画面按宽度缩，避免裁掉；窄画面按高度缩
    const int targetH = qMin(m_diameter, qMax(24, int(ch.width() / qMax<qreal>(0.15, m_animMeta.canvasAspect))));
    return m_frameCache.pixmap(m_animName, m_animIndex, targetH);
}

void BallWindow::naivaPaint(QPainter& p) {
    if (!m_sprites.ready()) {
        paintBall(p);
        return;
    }
    if (naivaAnimActive()) {
        const QPixmap frame = naivaFrame();
        if (!frame.isNull()) {
            const QRect ch = naiva::characterRect(rect());
            p.drawPixmap(ch.center().x() - frame.width() / 2, ch.bottom() - frame.height() + 1, frame);
            return;
        }
    }
    QString key;
    if (m_naivaDrag || m_naivaFlying || m_naivaHover) {
        key = m_naivaFacingLeft ? QStringLiteral("hover_left") : QStringLiteral("hover_right");
    } else {
        key = m_naivaFacingLeft ? QStringLiteral("idle_left") : QStringLiteral("idle_right");
    }
    const QPixmap sprite = m_sprites.pixmap(key, m_diameter);
    const bool showBubble = m_config->getBool("skin.bubble") && m_naivaHover && !m_naivaDrag &&
                            !m_naivaFlying && !naivaAnimActive();
    naiva::paint(p, rect(), sprite, m_mem.percent, showBubble);
}

// ---------------------------------------------------------------- 抛掷物理

void BallWindow::naivaFinishRelease() {
    if (!m_naivaDragMoved) {
        m_naivaSamples.clear();
        return;
    }
    const qint64 now = nowMs();
    const QPointF vel = naiva::velocityFromSamples(m_naivaSamples, now);
    const bool throwIt = naiva::shouldThrowNow(m_naivaSamples, now);
    m_naivaSamples.clear();
    if (throwIt) {
        m_naivaVel = vel;
        m_naivaFlying = true;
        const auto facing = naiva::facingFromVelocity(vel.x());
        if (facing.has_value()) {
            m_naivaFacingLeft = *facing;
        }
        m_physTimer->start();
        onNaivaTick();   // 先走第一帧：松手到定时器第一次触发之间不留空档，不然看着像顿一下
        logger::info("skin", QStringLiteral("奶娃被抛出：vx=%1 vy=%2").arg(vel.x()).arg(vel.y()));
    } else {
        m_naivaVel = QPointF(0, 0);
        m_naivaFlying = false;
    }
}

void BallWindow::onNaivaTick() {
    if (!m_naivaFlying) {
        m_physTimer->stop();
        return;
    }
    const naiva::PhysicsResult r =
        naiva::physicsStep(QPointF(pos()), m_naivaVel, size(), naivaBounds());
    move(r.pos.toPoint());
    m_naivaVel = r.vel;
    const auto facing = naiva::facingFromVelocity(r.vel.x());
    if (facing.has_value() && *facing != m_naivaFacingLeft) {
        m_naivaFacingLeft = *facing;
    }
    if (r.stopped) {
        m_physTimer->stop();
        m_naivaFlying = false;
        m_config->setBallPos(pos());
        logger::info("skin", QStringLiteral("奶娃停稳在 (%1, %2)").arg(pos().x()).arg(pos().y()));
    }
    update();
}

// ---------------------------------------------------------------- 动画

void BallWindow::naivaStartAnim(const QString& name) {
    if (!isNaiva()) {
        return;
    }
    const naiva::AnimMeta meta = naiva::loadMeta(name);
    if (!meta.valid) {
        logger::warn("skin_anim", QStringLiteral("动画素材缺失：%1").arg(name));
        return;
    }
    naivaStopAnim();
    m_animMeta = meta;
    m_animName = name;
    m_animIndex = 0;
    naivaFrame();  // 预热第 0 帧，避免首帧绘制时才解码
    m_animClock.start();
    m_naivaAnimTimer->start();
    naivaPlayAudio(meta);
    update();
}

void BallWindow::naivaStopAnim() {
    if (m_naivaAnimTimer != nullptr) {
        m_naivaAnimTimer->stop();
    }
    if (m_audio != nullptr) {
        m_audio->stop();
    }
    const bool wasActive = m_animMeta.valid;
    m_animMeta = naiva::AnimMeta();
    m_animName.clear();
    m_animIndex = 0;
    if (wasActive) {
        update();
    }
}

void BallWindow::onNaivaAnimTick() {
    if (!m_animMeta.valid) {
        m_naivaAnimTimer->stop();
        return;
    }
    const qint64 ms = m_animClock.elapsed();
    const qint64 duration = qint64(double(m_animMeta.frameCount) * 1000.0 / m_animMeta.fps);
    if (ms >= duration) {
        naivaStopAnim();
        return;
    }
    const int idx = naiva::frameIndex(m_animMeta, ms);
    if (idx != m_animIndex) {
        m_animIndex = idx;
        update();
    }
}

// 备忘：动画和声音是一起起的，这里只负责把 wav 丢给 WavPlayer，别在这儿等它播完。
void BallWindow::naivaPlayAudio(const naiva::AnimMeta& meta) {
    if (m_capturing || !m_config->getBool("skin.sound")) {
        return;
    }
    if (m_audio == nullptr) {
        m_audio = new WavPlayer();
    }
    const QString file = meta.audio.isEmpty() ? QStringLiteral("audio.wav") : meta.audio;
    const QString full = naiva::clipDir(meta.name) + QLatin1Char('/') + file;
    logger::info("skin_anim", QStringLiteral("播放动画音效：%1（音量 %2）")
                                  .arg(meta.name).arg(m_config->getInt("skin.volume")));
    m_audio->playAsync(full, m_config->getInt("skin.volume"));
}

// ---------------------------------------------------------------- 菜单

void BallWindow::extendSkinMenu(QMenu* menu) {
    if (menu == nullptr || !isNaiva()) {
        return;
    }
    if (menu->property("skinExtended").toBool()) {
        return;
    }
    auto* anim = new QMenu(QStringLiteral("动画"), menu);
    const std::pair<const char*, const char*> items[] = {
        {"dance1", "跳舞1"}, {"dance2", "跳舞2"}, {"dance3", "跳舞3"}};
    for (const auto& it : items) {
        const QString clip = QString::fromLatin1(it.first);
        QAction* act = anim->addAction(QString::fromUtf8(it.second));
        act->setEnabled(naiva::hasClip(clip));
        if (!act->isEnabled()) {
            act->setToolTip(QStringLiteral("素材缺失，无法播放"));
        }
        connect(act, &QAction::triggered, this, [this, clip] { naivaStartAnim(clip); });
    }
    QAction* stopAct = anim->addAction(QStringLiteral("停止当前动画"));
    stopAct->setEnabled(naivaAnimActive());
    connect(stopAct, &QAction::triggered, this, [this] { naivaStopAnim(); });
    anim->addSeparator();

    QMenu* settings = anim->addMenu(QStringLiteral("设置"));
    QMenu* vol = settings->addMenu(QStringLiteral("声音大小"));
    const int currentVol = m_config->getInt("skin.volume");
    for (int pct : {0, 25, 50, 75, 100}) {
        QAction* a = vol->addAction(QStringLiteral("%1%").arg(pct));
        a->setCheckable(true);
        a->setChecked(currentVol == pct);
        connect(a, &QAction::triggered, this, [this, pct] { setSkinVolume(pct); });
    }
    QAction* soundAct = settings->addAction(QStringLiteral("声音开关（静音）"));
    soundAct->setCheckable(true);
    soundAct->setChecked(!m_config->getBool("skin.sound"));
    connect(soundAct, &QAction::toggled, this,
            [this](bool muted) { m_config->set("skin.sound", !muted); });
    QAction* bubbleAct = settings->addAction(QStringLiteral("气泡开关"));
    bubbleAct->setCheckable(true);
    bubbleAct->setChecked(m_config->getBool("skin.bubble"));
    connect(bubbleAct, &QAction::toggled, this,
            [this](bool on) { m_config->set("skin.bubble", on); });
    settings->addSeparator();
    QAction* resetAct = settings->addAction(QStringLiteral("恢复默认"));
    connect(resetAct, &QAction::triggered, this, [this] { resetSkinSettings(); });

    // 放在「设置」菜单项之前（没有就放到末尾）
    QAction* before = nullptr;
    for (QAction* a : menu->actions()) {
        if (a->text() == QStringLiteral("设置")) {
            before = a;
            break;
        }
    }
    if (before != nullptr) {
        menu->insertMenu(before, anim);
    } else {
        menu->addMenu(anim);
    }
    menu->setProperty("skinExtended", true);
}

void BallWindow::setSkinVolume(int percent) {
    m_config->set("skin.volume", qBound(0, percent, 100));
    logger::info("skin", QStringLiteral("奶娃音量设为 %1%").arg(percent));
}

void BallWindow::resetSkinSettings() {
    m_config->set("skin.volume", 70);
    m_config->set("skin.sound", true);
    m_config->set("skin.bubble", true);
    logger::info("skin", QStringLiteral("奶娃皮肤设置已恢复默认"));
    update();
}

// ---------------------------------------------------------------- 配置联动

void BallWindow::onConfigChanged(const QString& key) {
    if (key == "ball.skin" || key == "*") {
        applySkin();
    }
    if (key == "ball.size") {
        m_diameter = m_config->getInt("ball.size");
        naivaStopAnim();
        if (isNaiva()) {
            naivaApplyGeometry();
        } else {
            const QPoint center = frameGeometry().center();
            setFixedSize(visualSize());
            if (m_edge != 0) {
                move(flushPosition(center, visualSize(), screenArea(), m_edge));
            } else {
                move(clampPosition(pos(), size(), screenArea()));
            }
        }
        update();
    }
    if (key.startsWith(QLatin1String("skin.")) && isNaiva()) {
        update();
    }
}

BallWindow::~BallWindow() {
    delete m_audio;
    m_audio = nullptr;
}
