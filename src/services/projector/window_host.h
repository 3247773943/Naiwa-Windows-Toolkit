// 备忘：scrcpy 自己创建 SDL 窗口，页内嵌只能事后 SetParent。切换模式只 reparent，不重启进程。
#pragma once

#include <QRect>
#include <QString>
#include <QtGlobal>
#include <qwindowdefs.h>

class QPixmap;
class QWidget;

namespace projector {

class WindowHost {
public:
    static quintptr findWindow(qint64 pid, int timeoutMs = 0, QString* error = nullptr);
    static bool embed(quintptr hwnd, WId container, int width, int height, QString* error = nullptr);
    static bool detach(quintptr hwnd, const QRect& target, QString* error = nullptr);
    static bool resize(quintptr hwnd, int width, int height);
    static QRect rect(quintptr hwnd);
    // 客户区换算成屏幕坐标：OSD 和全屏按钮都要贴在画面里，不能压到标题栏。
    static QRect clientRect(quintptr hwnd);
    // 独立窗口沿用它自己的 SDL 窗口，只能事后把奶娃图标塞给窗口。
    static void setIcon(quintptr hwnd, const QPixmap& pixmap);
    static bool valid(quintptr hwnd);
    static bool isForegroundTarget(quintptr hwnd);
};

}  // namespace projector
