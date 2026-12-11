#include "ui/tray.h"

#include "core/log.h"
#include "core/version.h"
#include "ui/ball.h"
#include "ui/brand.h"
#include "ui/menus.h"

#include <QMenu>
#include <QSystemTrayIcon>

Tray::Tray(BallWindow* ball, QObject* parent) : QObject(parent), m_ball(ball) {
    m_icon = new QSystemTrayIcon(brand::qingIcon(), this);
    m_icon->setToolTip(QStringLiteral("%1 v%2").arg(app::APP_NAME, QString::fromLatin1(app::VERSION)));

    m_menu = buildBallMenu(m_ball, nullptr);
    m_icon->setContextMenu(m_menu);

    connect(m_icon, &QSystemTrayIcon::activated, this, [this](QSystemTrayIcon::ActivationReason reason) {
        if (reason == QSystemTrayIcon::Trigger) {
            m_ball->setHidden(!m_ball->isHidden());
            if (!m_ball->isHidden()) {
                m_ball->raise();
            }
        }
    });
}

Tray::~Tray() { hide(); }

void Tray::show() {
    if (!QSystemTrayIcon::isSystemTrayAvailable()) {
        logger::warn("tray", QStringLiteral("系统托盘不可用"));
        return;
    }
    m_icon->show();
    logger::info("tray", QStringLiteral("托盘图标已显示（「晴」标识）"));
}

void Tray::hide() {
    if (m_icon != nullptr) {
        m_icon->hide();
    }
}

void Tray::setState(int percent, bool boosting) {
    if (m_icon == nullptr) {
        return;
    }
    m_icon->setIcon(brand::trayIcon(percent, boosting));
    if (percent >= 0) {
        const QString state = boosting ? QStringLiteral("加速中") : QStringLiteral("内存占用 %1%").arg(percent);
        m_icon->setToolTip(QStringLiteral("%1 v%2 · %3").arg(app::APP_NAME, QString::fromLatin1(app::VERSION), state));
    }
}
