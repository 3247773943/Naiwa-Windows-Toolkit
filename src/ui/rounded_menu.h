#pragma once

#include <QMenu>

// 备忘：Windows 原生菜单窗口是方的，只给 item 圆角会露黑角。
// 这里统一去掉原生命令框和投影，让 QSS 的圆角真正画在整个菜单外框上。
class RoundedMenu : public QMenu {
public:
    explicit RoundedMenu(QWidget* parent = nullptr);
    RoundedMenu(const QString& title, QWidget* parent = nullptr);

private:
    void prepareWindow();
};
