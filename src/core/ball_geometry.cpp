#include "core/ball_geometry.h"

#include <QtGlobal>

namespace ball_geometry {

QPoint clampPosition(const QPoint& pos, const QSize& size, const QRect& area) {
    const int w = qMax(1, size.width());
    const int h = qMax(1, size.height());
    const int maxX = qMax(area.left(), area.right() - w + 1);
    const int maxY = qMax(area.top(), area.bottom() - h + 1);
    return QPoint(qBound(area.left(), pos.x(), maxX), qBound(area.top(), pos.y(), maxY));
}

QPoint flushPosition(const QPoint& center, const QSize& size, const QRect& area, int edge) {
    const int w = qMax(1, size.width());
    const int h = qMax(1, size.height());
    int x = 0;
    int y = 0;
    switch (edge) {
        case 1:
            x = area.left();
            y = center.y() - h / 2;
            break;
        case 2:
            x = area.right() - w + 1;
            y = center.y() - h / 2;
            break;
        case 3:
            x = center.x() - w / 2;
            y = area.top();
            break;
        case 4:
            x = center.x() - w / 2;
            y = area.bottom() - h + 1;
            break;
        default:
            x = center.x() - w / 2;
            y = center.y() - h / 2;
            break;
    }
    return clampPosition(QPoint(x, y), size, area);
}

}  // namespace ball_geometry
