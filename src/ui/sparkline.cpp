#include "ui/sparkline.h"

#include "core/theme.h"

#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>

Sparkline::Sparkline(QWidget* parent) : QWidget(parent), m_color(theme::palette().accent) {
    setMinimumHeight(42);
    setMaximumHeight(64);
}

void Sparkline::setValues(const QVector<int>& values) {
    m_values = values;
    update();
}

void Sparkline::setLineColor(const QColor& color) {
    m_color = color;
    update();
}

void Sparkline::paintEvent(QPaintEvent* event) {
    Q_UNUSED(event)
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF area = QRectF(rect()).adjusted(1, 3, -1, -3);
    if (area.width() <= 2 || area.height() <= 2) return;
    if (m_values.size() < 2) {
        p.setPen(theme::palette().faint);
        p.drawText(area, Qt::AlignCenter, QStringLiteral("正在采集内存趋势…"));
        return;
    }
    const int count = m_values.size();
    QPainterPath line;
    QPainterPath fill;
    for (int i = 0; i < count; ++i) {
        const qreal x = area.left() + area.width() * i / qMax(1, count - 1);
        const qreal y = area.bottom() - area.height() * qBound(0, m_values.at(i), 100) / 100.0;
        if (i == 0) {
            line.moveTo(x, y);
            fill.moveTo(x, area.bottom());
            fill.lineTo(x, y);
        } else {
            line.lineTo(x, y);
            fill.lineTo(x, y);
        }
    }
    fill.lineTo(area.right(), area.bottom());
    fill.closeSubpath();
    QLinearGradient gradient(0, area.top(), 0, area.bottom());
    QColor top = m_color;
    top.setAlpha(90);
    QColor bottom = m_color;
    bottom.setAlpha(0);
    gradient.setColorAt(0, top);
    gradient.setColorAt(1, bottom);
    p.fillPath(fill, gradient);
    QPen pen(m_color, 1.6);
    pen.setCapStyle(Qt::RoundCap);
    pen.setJoinStyle(Qt::RoundJoin);
    p.setPen(pen);
    p.setBrush(Qt::NoBrush);
    p.drawPath(line);
}
