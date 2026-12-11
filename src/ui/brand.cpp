#include "ui/brand.h"

#include "core/version.h"
#include "ui/theme.h"

#include <QFont>
#include <QHash>
#include <QPainter>
#include <QRadialGradient>

#include <algorithm>

namespace {

QPixmap paintQing(int size, bool withBall) {
    QPixmap pm(size, size);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing, true);
    const QRectF rect(0, 0, size, size);

    if (withBall) {
        QRadialGradient grad(size * 0.35, size * 0.3, size * 1.1);
        grad.setColorAt(0.0, theme::low().lighter(150));
        grad.setColorAt(0.55, theme::low());
        grad.setColorAt(1.0, theme::darken(theme::low()));
        p.setPen(Qt::NoPen);
        p.setBrush(grad);
        p.drawEllipse(rect.adjusted(size * 0.04, size * 0.04, -size * 0.04, -size * 0.04));
    } else {
        QPen pen(QColor(255, 255, 255, 60));
        pen.setWidthF(std::max(1.0, size * 0.03));
        p.setPen(pen);
        p.setBrush(QColor(43, 47, 54, 235));
        p.drawEllipse(rect.adjusted(size * 0.08, size * 0.08, -size * 0.08, -size * 0.08));
    }

    QFont font(QStringLiteral("Microsoft YaHei UI"));
    font.setPixelSize(int(size * (withBall ? 0.44 : 0.60)));
    font.setBold(true);
    p.setFont(font);
    const int shadow = std::max(1, int(size * 0.035));
    p.setPen(QColor(0, 0, 0, 130));
    p.drawText(rect.translated(shadow, shadow), Qt::AlignCenter, app::BRAND_CHAR);
    p.setPen(theme::text());
    p.drawText(rect, Qt::AlignCenter, app::BRAND_CHAR);
    p.end();
    return pm;
}

QPixmap paintTrayState(int size, int percent, bool boosting) {
    QPixmap pm(size, size);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing, true);
    const QRectF rect(0, 0, size, size);

    QPen pen(QColor(255, 255, 255, 60));
    pen.setWidthF(std::max(1.0, size * 0.03));
    p.setPen(pen);
    p.setBrush(QColor(43, 47, 54, 235));
    p.drawEllipse(rect.adjusted(size * 0.08, size * 0.08, -size * 0.08, -size * 0.08));

    if (percent >= 0) {
        const qreal ringW = std::max(1.5, size * 0.10);
        const qreal inset = size * 0.05 + ringW / 2;
        QPen ring(theme::percentColor(percent));
        ring.setWidthF(ringW);
        p.setPen(ring);
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(rect.adjusted(inset, inset, -inset, -inset));
    }

    QFont font(QStringLiteral("Microsoft YaHei UI"));
    font.setPixelSize(std::max(8, int(size * (boosting ? 0.52 : 0.58))));
    font.setBold(true);
    p.setFont(font);
    p.setPen(theme::text());
    p.drawText(rect, Qt::AlignCenter, app::BRAND_CHAR);

    if (boosting) {
        const qreal dot = std::max(2.0, size * 0.20);
        p.setPen(Qt::NoPen);
        p.setBrush(theme::ringHover());
        p.drawEllipse(QRectF(size - dot - size * 0.06, size * 0.05, dot, dot));
    }
    p.end();
    return pm;
}

QIcon buildIcon(QPixmap (*fn)(int, bool), bool withBall) {
    QIcon icon;
    for (int s : {16, 24, 32, 48, 64, 128, 256}) {
        icon.addPixmap(fn(s, withBall));
    }
    return icon;
}

}  // namespace

namespace brand {

QPixmap qingPixmap(int size) { return paintQing(size, false); }
QPixmap ballPixmap(int size) { return paintQing(size, true); }

QIcon qingIcon() {
    static const QIcon icon = buildIcon(&paintQing, false);
    return icon;
}

QIcon ballIcon() {
    static const QIcon icon = buildIcon(&paintQing, true);
    return icon;
}

QIcon trayIcon(int percent, bool boosting) {
    static QHash<int, QIcon> cache;
    int key = 0;
    if (percent < 0) {
        key = boosting ? 1 : 0;
    } else {
        key = (percent / 5 * 5) * 2 + (boosting ? 1 : 0) + 2;
    }
    auto it = cache.constFind(key);
    if (it != cache.constEnd()) {
        return it.value();
    }
    const int pct = percent < 0 ? -1 : (percent / 5 * 5);
    QIcon icon;
    for (int s : {16, 20, 24, 32, 40, 48, 64}) {
        icon.addPixmap(paintTrayState(s, pct, boosting));
    }
    cache.insert(key, icon);
    return icon;
}

}
