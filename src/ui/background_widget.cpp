// 提醒（Qt）：背景图只在设置变化或窗口重建时加载，不放进定时器，避免常驻解码。
#include "ui/background_widget.h"

#include "core/theme.h"

#include <QColor>
#include <QPainter>
#include <QPaintEvent>

BackgroundWidget::BackgroundWidget(QWidget* parent)
    : QWidget(parent) {
    setObjectName(QStringLiteral("Root"));
    setAutoFillBackground(false);
}

void BackgroundWidget::setBackground(const QString& path, int dimPercent) {
    m_dimPercent = qBound(0, dimPercent, 90);
    if (m_path != path) {
        m_path = path;
        m_pixmap = QPixmap();
        if (!path.isEmpty()) {
            QPixmap pixmap(path);
            if (!pixmap.isNull()) {
                m_pixmap = pixmap;
            }
        }
    }
    update();
}

void BackgroundWidget::paintEvent(QPaintEvent* event) {
    Q_UNUSED(event);
    QPainter painter(this);
    painter.fillRect(rect(), theme::palette().bg);

    if (!m_pixmap.isNull() && width() > 1 && height() > 1) {
        const QSize target = m_pixmap.size().scaled(size(), Qt::KeepAspectRatioByExpanding);
        QRect targetRect(QPoint(0, 0), target);
        targetRect.moveCenter(rect().center());
        painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
        painter.drawPixmap(targetRect, m_pixmap);
    }

    // 提醒（Qt）：深色用暗遮罩压背景；浅色要反过来盖一层亮纱，否则深色背景图会把整页拖成灰的。
    QColor shade = theme::isDark() ? theme::palette().bg : QColor(QStringLiteral("#FBF6EA"));
    double ratio = static_cast<double>(m_dimPercent) / 100.0;
    if (!theme::isDark()) {
        ratio = qBound(0.88, 0.88 + 0.06 * ratio, 0.94);
    }
    shade.setAlpha(qRound(255.0 * ratio));
    painter.fillRect(rect(), shade);
}
