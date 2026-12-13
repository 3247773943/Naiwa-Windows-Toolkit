// 备忘：这里只负责画（idle/hover × 左右朝向 + 气泡 + 动画帧），状态全在 FloatingBall 里。
// 提醒（Qt）：透明窗口里画 pixmap 记得开 SmoothPixmapTransform，不然 150% 缩放下边缘发毛。
#include "ui/naiva.h"

#include "core/log.h"

#include <QCoreApplication>
#include <QFont>
#include <QFontMetrics>
#include <QPainter>
#include <QPixmap>
#include <QtMath>

namespace naiva {
namespace {

const QColor kText(QStringLiteral("#2A2A2A"));

}  // namespace

QString resourceDir() {
    return QCoreApplication::applicationDirPath() + QStringLiteral("/resources/skin_naiva/");
}

QSize windowSize(int characterHeight, qreal maxAspect) {
    const int h = qMax(24, characterHeight);
    const int w = qMax(24, int(qRound(h * qMax<qreal>(0.2, maxAspect))));
    return QSize(w, h + kBubbleHeight + kBubbleGap);
}

QRect characterRect(const QRect& win) {
    const int h = qMax(8, win.height() - kBubbleHeight - kBubbleGap);
    return QRect(win.left(), win.bottom() - h + 1, win.width(), h);
}

QRect bubbleRect(const QRect& win, int textWidth) {
    const int pad = 10;
    int w = qMax(34, textWidth + pad * 2);
    w = qMin(w, qMax(34, win.width() + 40));
    const int h = kBubbleHeight;
    const int x = win.left() + (win.width() - w) / 2;
    return QRect(x, win.top(), w, h);
}

QColor levelFill(int percent) {
    if (percent >= 85) {
        return QColor(QStringLiteral("#FDE7E7"));
    }
    if (percent >= 60) {
        return QColor(QStringLiteral("#FFF4DC"));
    }
    return QColor(QStringLiteral("#E9F9EE"));
}

QColor percentColor(int percent) {
    if (percent >= 85) {
        return QColor(QStringLiteral("#C0392B"));
    }
    if (percent >= 60) {
        return QColor(QStringLiteral("#B7791F"));
    }
    return QColor(QStringLiteral("#2F855A"));
}

QVector<Sample> pruneSamples(const QVector<Sample>& samples, qint64 now, qint64 window) {
    QVector<Sample> out;
    out.reserve(samples.size());
    for (const Sample& s : samples) {
        if (now - s.ms <= window) {
            out.append(s);
        }
    }
    return out;
}

QPointF velocityFromSamples(const QVector<Sample>& samples, qint64 now) {
    const QVector<Sample> recent = pruneSamples(samples, now);
    if (recent.size() < 2) {
        return QPointF(0, 0);
    }
    const Sample& first = recent.first();
    const Sample& last = recent.last();
    const double dt = double(last.ms - first.ms) / 1000.0;
    if (dt <= 0.001) {
        return QPointF(0, 0);
    }
    double vx = (last.pos.x() - first.pos.x()) / dt;
    double vy = (last.pos.y() - first.pos.y()) / dt;
    const double speed = qSqrt(vx * vx + vy * vy);
    if (speed > kMaxThrowSpeed) {
        const double k = kMaxThrowSpeed / speed;
        vx *= k;
        vy *= k;
    }
    return QPointF(vx, vy);
}

bool shouldThrowNow(const QVector<Sample>& samples, qint64 now, qreal threshold) {
    if (samples.isEmpty()) {
        return false;
    }
    if (now - samples.last().ms > kSampleMaxAgeMs) {
        return false;
    }
    const QPointF v = velocityFromSamples(samples, now);
    return qSqrt(v.x() * v.x() + v.y() * v.y()) >= threshold;
}

std::optional<bool> facingFromVelocity(qreal vx) {
    if (qAbs(vx) < kFacingThreshold) {
        return std::nullopt;
    }
    return vx < 0;
}

bool facingFromCursor(qreal cursorX, qreal centerX) { return cursorX < centerX; }

QPointF clampToBounds(const QPointF& pos, const QSize& size, const QRect& bounds) {
    const qreal maxX = qMax<qreal>(bounds.left(), bounds.right() - size.width() + 1);
    const qreal maxY = qMax<qreal>(bounds.top(), bounds.bottom() - size.height() + 1);
    return QPointF(qBound<qreal>(bounds.left(), pos.x(), maxX),
                   qBound<qreal>(bounds.top(), pos.y(), maxY));
}

PhysicsResult physicsStep(const QPointF& pos, const QPointF& vel, const QSize& size,
                          const QRect& bounds, qreal dt) {
    double vx = vel.x();
    double vy = vel.y();
    double nx = pos.x() + vx * dt;
    double ny = pos.y() + vy * dt;
    const double maxX = qMax<qreal>(bounds.left(), bounds.right() - size.width() + 1);
    const double maxY = qMax<qreal>(bounds.top(), bounds.bottom() - size.height() + 1);
    if (nx < bounds.left()) {
        nx = bounds.left();
        vx = qAbs(vx) * kBounce;
    } else if (nx > maxX) {
        nx = maxX;
        vx = -qAbs(vx) * kBounce;
    }
    if (ny < bounds.top()) {
        ny = bounds.top();
        vy = qAbs(vy) * kBounce;
    } else if (ny > maxY) {
        ny = maxY;
        vy = -qAbs(vy) * kBounce;
    }
    vx *= kFriction;
    vy *= kFriction;
    PhysicsResult out;
    out.stopped = qSqrt(vx * vx + vy * vy) < kStopSpeed;
    out.vel = out.stopped ? QPointF(0, 0) : QPointF(vx, vy);
    out.pos = QPointF(nx, ny);
    return out;
}

bool Sprites::load() {
    m_raw.clear();
    m_scaled.clear();
    m_maxAspect = 0.5;
    bool ok = true;
    for (const QString& key : {QStringLiteral("idle_left"), QStringLiteral("idle_right"),
                               QStringLiteral("hover_right"), QStringLiteral("hover_left")}) {
        const QPixmap pix(resourceDir() + key + QStringLiteral(".png"));
        if (pix.isNull()) {
            applog::warn(QStringLiteral("奶娃素材缺失或无法读取：%1").arg(key));
            ok = false;
            continue;
        }
        m_raw.insert(key, pix);
        if (pix.height() > 0) {
            m_maxAspect = qMax(m_maxAspect, qreal(pix.width()) / qreal(pix.height()));
        }
    }
    m_ready = ok;
    return ok;
}

QPixmap Sprites::pixmap(const QString& key, int targetHeight) {
    const QString realKey = m_raw.contains(key) ? key : QStringLiteral("idle_right");
    const int h = qMax(16, targetHeight);
    const QString cacheKey = realKey + QLatin1Char('|') + QString::number(h);
    auto it = m_scaled.constFind(cacheKey);
    if (it != m_scaled.constEnd()) {
        return it.value();
    }
    const QPixmap raw = m_raw.value(realKey);
    if (raw.isNull()) {
        return {};
    }
    const QPixmap scaled = raw.scaledToHeight(h, Qt::SmoothTransformation);
    m_scaled.insert(cacheKey, scaled);
    return scaled;
}

qreal Sprites::maxAspect() const { return m_maxAspect > 0.0 ? m_maxAspect : 0.5; }

void paint(QPainter& painter, const QRect& winRect, const QPixmap& sprite, int percent,
           bool showBubble) {
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
    const QRect ch = characterRect(winRect);
    if (!sprite.isNull()) {
        const int x = ch.left() + (ch.width() - sprite.width()) / 2;
        const int y = ch.bottom() - sprite.height() + 1;
        painter.drawPixmap(x, y, sprite);
    }
    if (!showBubble) {
        return;
    }
    const QString text = QStringLiteral("%1%").arg(qBound(0, percent, 100));
    QFont font(QStringLiteral("Microsoft YaHei UI"));
    font.setPixelSize(qMax(11, int(winRect.height() * 0.145)));
    font.setBold(true);
    painter.setFont(font);
    const QFontMetrics fm(font);
    const QRect box = bubbleRect(winRect, fm.horizontalAdvance(text));
    const QColor color = percentColor(percent);
    const QColor fill = levelFill(percent);

    const QPoint head(ch.center().x(), ch.top() + 2);
    const int tailW = qMax(8, int(box.height() * 0.45));
    const QPointF tail[3] = {
        QPointF(head.x() - tailW, box.bottom() - 2),
        QPointF(head.x() + tailW, box.bottom() - 2),
        QPointF(head.x(), head.y()),
    };

    painter.setPen(Qt::NoPen);
    painter.setBrush(fill);
    painter.drawRoundedRect(QRectF(box), box.height() / 2.0, box.height() / 2.0);
    painter.drawPolygon(tail, 3);

    QPen pen(color);
    pen.setWidthF(1.8);
    painter.setPen(pen);
    painter.setBrush(Qt::NoBrush);
    painter.drawRoundedRect(QRectF(box).adjusted(0.9, 0.9, -0.9, -0.9),
                            (box.height() - 1.8) / 2.0, (box.height() - 1.8) / 2.0);

    painter.setPen(kText);
    painter.drawText(box, Qt::AlignCenter, text);
}

}  // namespace naiva
