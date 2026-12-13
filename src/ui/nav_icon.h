#pragma once

#include <QColor>
#include <QIcon>
#include <QString>

// 备忘：侧栏只显示图标时也要能分清功能，这里直接用 QPainter 画线稿，
// 不额外引入图片，也不依赖 emoji 字体。
QIcon makeNavIcon(const QString& id,
                  const QColor& off = QColor(QStringLiteral("#9BA1AE")),
                  const QColor& on = QColor(QStringLiteral("#F5C451")));
