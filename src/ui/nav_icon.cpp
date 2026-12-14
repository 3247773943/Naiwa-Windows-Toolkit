#include "ui/nav_icon.h"

#include <QColor>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QPolygonF>
#include <QRectF>

namespace {

void drawGlyph(QPainter& p, const QString& id, const QColor& color) {
    QPen pen(color, 1.6);
    pen.setCapStyle(Qt::RoundCap);
    pen.setJoinStyle(Qt::RoundJoin);
    p.setPen(pen);
    p.setBrush(Qt::NoBrush);

    if (id == QLatin1String("overview")) {
        p.drawRoundedRect(QRectF(3, 3, 6.5, 6.5), 1.5, 1.5);
        p.drawRoundedRect(QRectF(10.5, 3, 6.5, 6.5), 1.5, 1.5);
        p.drawRoundedRect(QRectF(3, 10.5, 6.5, 6.5), 1.5, 1.5);
        p.drawRoundedRect(QRectF(10.5, 10.5, 6.5, 6.5), 1.5, 1.5);
    } else if (id == QLatin1String("ball")) {
        p.drawEllipse(QPointF(10, 10), 6.4, 6.4);
        p.drawArc(QRectF(4.2, 4.2, 11.6, 11.6), 40 * 16, 110 * 16);
        p.drawLine(QPointF(14.8, 5.4), QPointF(16.6, 3.2));
        p.drawLine(QPointF(16.1, 5.8), QPointF(18.0, 5.0));
    } else if (id == QLatin1String("clean")) {
        p.drawRoundedRect(QRectF(3.2, 5.4, 13.6, 8.8), 2.0, 2.0);
        p.drawLine(QPointF(3.2, 8.6), QPointF(16.8, 8.6));
        p.drawLine(QPointF(6.2, 12.1), QPointF(9.2, 12.1));
        p.drawLine(QPointF(12.2, 12.1), QPointF(14.2, 12.1));
        p.drawLine(QPointF(6.0, 17.0), QPointF(7.2, 15.2));
        p.drawLine(QPointF(14.0, 17.0), QPointF(12.8, 15.2));
    } else if (id == QLatin1String("clipboard")) {
        p.drawRoundedRect(QRectF(5.0, 4.4, 10.0, 12.4), 2.0, 2.0);
        p.drawRoundedRect(QRectF(7.8, 2.6, 4.4, 3.2), 1.2, 1.2);
        p.drawLine(QPointF(7.6, 9.0), QPointF(12.4, 9.0));
        p.drawLine(QPointF(7.6, 12.0), QPointF(12.4, 12.0));
        p.drawLine(QPointF(7.6, 15.0), QPointF(10.4, 15.0));
    } else if (id == QLatin1String("cursor")) {
        QPainterPath arrow;
        arrow.moveTo(5.0, 3.0);
        arrow.lineTo(5.0, 15.6);
        arrow.lineTo(8.7, 12.3);
        arrow.lineTo(11.2, 17.0);
        arrow.lineTo(13.5, 15.8);
        arrow.lineTo(11.0, 11.2);
        arrow.lineTo(15.9, 11.0);
        arrow.closeSubpath();
        p.drawPath(arrow);
        p.drawLine(QPointF(15.2, 4.4), QPointF(17.2, 3.0));
        p.drawLine(QPointF(16.0, 7.0), QPointF(18.3, 6.8));
    } else if (id == QLatin1String("network")) {
        p.drawEllipse(QPointF(10, 10), 6.8, 6.8);
        p.drawEllipse(QPointF(10, 10), 2.7, 6.8);
        p.drawLine(QPointF(3.2, 10), QPointF(16.8, 10));
        p.drawArc(QRectF(4.4, 2.8, 11.2, 14.4), 200 * 16, 140 * 16);
    } else if (id == QLatin1String("projector")) {
        p.drawRoundedRect(QRectF(3.4, 4.2, 9.2, 13.0), 1.8, 1.8);
        p.drawLine(QPointF(6.4, 7.0), QPointF(9.6, 7.0));
        p.drawLine(QPointF(14.2, 8.0), QPointF(17.2, 5.4));
        p.drawLine(QPointF(14.2, 11.0), QPointF(17.2, 8.0));
        p.drawLine(QPointF(14.2, 14.0), QPointF(17.2, 10.6));
    } else if (id == QLatin1String("converter")) {
        p.drawRoundedRect(QRectF(4.2, 3.2, 10.4, 13.6), 1.8, 1.8);
        p.drawLine(QPointF(7.0, 7.0), QPointF(12.0, 7.0));
        p.drawLine(QPointF(7.0, 10.0), QPointF(12.0, 10.0));
        p.drawLine(QPointF(7.0, 13.0), QPointF(10.0, 13.0));
        p.drawLine(QPointF(16.8, 7.0), QPointF(16.8, 12.0));
        p.drawLine(QPointF(14.4, 10.0), QPointF(16.8, 12.4));
        p.drawLine(QPointF(19.2, 10.0), QPointF(16.8, 12.4));
    } else if (id == QLatin1String("boost")) {
        QPainterPath bolt;
        bolt.moveTo(11.6, 3.0);
        bolt.lineTo(5.4, 11.0);
        bolt.lineTo(9.7, 11.0);
        bolt.lineTo(8.4, 17.0);
        bolt.lineTo(14.7, 8.9);
        bolt.lineTo(10.4, 8.9);
        bolt.closeSubpath();
        p.setBrush(color);
        p.drawPath(bolt);
        p.setBrush(Qt::NoBrush);
    } else if (id == QLatin1String("quit")) {
        p.drawArc(QRectF(4.6, 4.6, 10.8, 10.8), 120 * 16, 300 * 16);
        p.drawLine(QPointF(10, 3.2), QPointF(10, 9.4));
    } else if (id == QLatin1String("scan")) {
        p.drawEllipse(QPointF(8.8, 8.8), 5.4, 5.4);
        p.drawLine(QPointF(12.7, 12.7), QPointF(16.8, 16.8));
        p.drawLine(QPointF(6.5, 8.8), QPointF(11.1, 8.8));
        p.drawLine(QPointF(8.8, 6.5), QPointF(8.8, 11.1));
    } else if (id == QLatin1String("settings")) {
        p.drawLine(QPointF(4, 6), QPointF(16, 6));
        p.drawLine(QPointF(4, 10), QPointF(16, 10));
        p.drawLine(QPointF(4, 14), QPointF(16, 14));
        p.setBrush(color);
        p.drawEllipse(QPointF(8, 6), 1.7, 1.7);
        p.drawEllipse(QPointF(13, 10), 1.7, 1.7);
        p.drawEllipse(QPointF(7, 14), 1.7, 1.7);
        p.setBrush(Qt::NoBrush);
    } else {
        p.drawEllipse(QPointF(10, 10), 5.2, 5.2);
    }
}

QPixmap pixmapFor(const QString& id, const QColor& color) {
    QPixmap pm(40, 40);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.scale(2.0, 2.0);
    drawGlyph(p, id, color);
    return pm;
}

} // namespace

QIcon makeNavIcon(const QString& id, const QColor& off, const QColor& on) {
    QIcon icon;
    icon.addPixmap(pixmapFor(id, off), QIcon::Normal, QIcon::Off);
    icon.addPixmap(pixmapFor(id, off), QIcon::Active, QIcon::Off);
    icon.addPixmap(pixmapFor(id, on), QIcon::Normal, QIcon::On);
    icon.addPixmap(pixmapFor(id, on), QIcon::Active, QIcon::On);
    icon.addPixmap(pixmapFor(id, on), QIcon::Selected, QIcon::On);
    return icon;
}
