// 备忘：球体贴边只做纯几何，不碰窗口状态，这样单元测试不用把整个 UI 拖进来。
#pragma once

#include <QPoint>
#include <QRect>
#include <QSize>

namespace ball_geometry {

QPoint clampPosition(const QPoint& pos, const QSize& size, const QRect& area);
QPoint flushPosition(const QPoint& center, const QSize& size, const QRect& area, int edge);

}  // namespace ball_geometry
