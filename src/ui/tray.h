// 备忘：左键切显隐、右键复用 menus::buildBallMenu，别再单独写一套菜单。
// 提醒（Qt）：QSystemTrayIcon 要先 setIcon 再 show，顺序反了有些 Windows 上图标不出现。
#pragma once

#include <QObject>

class BallWindow;
class QSystemTrayIcon;
class QMenu;

class Tray : public QObject {
    Q_OBJECT

public:
    explicit Tray(BallWindow* ball, QObject* parent = nullptr);
    ~Tray() override;

    void show();
    void hide();
    void setState(int percent, bool boosting);

private:
    BallWindow* m_ball = nullptr;
    QSystemTrayIcon* m_icon = nullptr;
    QMenu* m_menu = nullptr;
};
