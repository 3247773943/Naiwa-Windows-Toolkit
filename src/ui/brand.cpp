// 备忘：优先用用户给的奶娃图标；资源缺失时才退回代码画，窗口和托盘共用。
#include "ui/brand.h"

#include <QFont>
#include <QIcon>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QPixmap>

namespace {

const QPixmap& brandSource() {
    static const QPixmap source(QStringLiteral(":/brand/naiva-icon.png"));
    return source;
}

QPixmap loadBrandPixmap(int size) {
    const QPixmap& source = brandSource();
    if (source.isNull()) {
        return QPixmap();
    }

    QPixmap pixmap(size, size);
    pixmap.fill(Qt::transparent);

    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setRenderHint(QPainter::SmoothPixmapTransform, true);

    // 提醒（Qt）：图标本身已经是圆角透明底，这里再裁一次，避免不同 DPI 下露出直角。
    QPainterPath clip;
    clip.addRoundedRect(QRectF(0, 0, size, size), size * 0.195, size * 0.195);
    painter.setClipPath(clip);
    painter.drawPixmap(QRectF(0, 0, size, size), source, source.rect());
    return pixmap;
}

} // namespace

QIcon makeBrandIcon(int size) {
    QIcon icon;
    const int sizes[] = {16, 20, 24, 32, 40, 48, 64, 128, 256};
    for (int s : sizes) {
        icon.addPixmap(makeBrandPixmap(s));
    }
    if (icon.isNull()) {
        icon.addPixmap(makeBrandPixmap(size));
    }
    return icon;
}

QPixmap makeBrandPixmap(int size) {
    if (size <= 0) {
        size = 64;
    }

    const QPixmap bundled = loadBrandPixmap(size);
    if (!bundled.isNull()) {
        return bundled;
    }

    // 兜底：资源没打进包时仍然有可识别的奶娃黄圆标。
    QPixmap pixmap(size, size);
    pixmap.fill(Qt::transparent);

    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing, true);

    const QRectF outer(1.0, 1.0, size - 2.0, size - 2.0);
    painter.setPen(QPen(QColor(QStringLiteral("#2A2E38")), 1.0));
    painter.setBrush(QColor(QStringLiteral("#14161C")));
    painter.drawRoundedRect(outer, size * 0.24, size * 0.24);

    const QRectF circle(size * 0.21, size * 0.12, size * 0.58, size * 0.58);
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor(QStringLiteral("#F5C451")));
    painter.drawEllipse(circle);

    QFont font(QStringLiteral("Microsoft YaHei UI"));
    font.setBold(true);
    font.setPixelSize(static_cast<int>(size * 0.30));
    painter.setFont(font);
    painter.setPen(QColor(QStringLiteral("#171A21")));
    painter.drawText(QRectF(0, size * 0.17, size, size * 0.48), Qt::AlignCenter, QStringLiteral("奶"));

    font.setBold(false);
    font.setPixelSize(static_cast<int>(size * 0.12));
    painter.setFont(font);
    painter.setPen(QColor(QStringLiteral("#9BA1AE")));
    painter.drawText(QRectF(0, size * 0.70, size, size * 0.18), Qt::AlignCenter, QStringLiteral("NAIWA"));

    return pixmap;
}
