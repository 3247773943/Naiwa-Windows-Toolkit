#include "ui/menus.h"

#include "core/autostart.h"
#include "core/log.h"
#include "ui/ball.h"

#include <QApplication>
#include <QMenu>

namespace {
QString L(const char* s) { return QString::fromUtf8(s); }
}

QMenu* buildBallMenu(BallWindow* ball, QWidget* owner) {
    auto* menu = new QMenu(owner != nullptr ? owner : ball);

    auto* actBoost = menu->addAction(L("立即加速"));
    QObject::connect(actBoost, &QAction::triggered, ball, &BallWindow::boostNow);

    menu->addSeparator();

    auto* actClean = menu->addAction(L("C 盘清理"));
    QObject::connect(actClean, &QAction::triggered, ball, &BallWindow::openCleanWindow);

    auto* actClip = menu->addAction(L("剪贴板历史"));
    QObject::connect(actClip, &QAction::triggered, ball, &BallWindow::openClipWindow);

    auto* actCampus = menu->addAction(L("连接校园网"));
    QObject::connect(actCampus, &QAction::triggered, ball, &BallWindow::openCampusWindow);

    menu->addSeparator();

    auto* actStart = menu->addAction(L("开机自启"));
    actStart->setCheckable(true);
    actStart->setChecked(autostart::isEnabled());
    QObject::connect(actStart, &QAction::toggled, menu, [actStart](bool checked) {
        if (!autostart::setEnabled(checked)) {
            actStart->blockSignals(true);
            actStart->setChecked(autostart::isEnabled());
            actStart->blockSignals(false);
        }
    });

    auto* actSettings = menu->addAction(L("设置"));
    QObject::connect(actSettings, &QAction::triggered, ball, &BallWindow::openSettings);

    menu->addSeparator();

    auto* actToggle = menu->addAction(L("隐藏球"));
    QObject::connect(actToggle, &QAction::triggered, ball, [ball, actToggle] {
        ball->setHidden(!ball->isHidden());
        actToggle->setText(ball->isHidden() ? L("显示球") : L("隐藏球"));
    });

    auto* actQuit = menu->addAction(L("退出"));
    QObject::connect(actQuit, &QAction::triggered, qApp, &QApplication::quit);

    QObject::connect(menu, &QMenu::aboutToShow, menu, [ball, actStart, actToggle] {
        actStart->blockSignals(true);
        actStart->setChecked(autostart::isEnabled());
        actStart->blockSignals(false);
        actToggle->setText(ball->isHidden() ? L("显示球") : L("隐藏球"));
    });

    return menu;
}
