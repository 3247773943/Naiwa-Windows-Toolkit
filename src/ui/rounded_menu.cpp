#include "ui/rounded_menu.h"

#include <QWidget>

RoundedMenu::RoundedMenu(QWidget* parent)
    : QMenu(parent) {
    prepareWindow();
}

RoundedMenu::RoundedMenu(const QString& title, QWidget* parent)
    : QMenu(title, parent) {
    prepareWindow();
}

void RoundedMenu::prepareWindow() {
    // 提醒（Qt）：QMenu 默认是带原生边框的顶层弹出窗，QSS 的 border-radius 会被窗口方形裁掉。
    setWindowFlags(windowFlags() | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint);
    setAttribute(Qt::WA_TranslucentBackground, true);
    setAttribute(Qt::WA_StyledBackground, true);
}
