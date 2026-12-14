// 备忘：当前版本的占位页只说明“什么时候接”，不假装功能已经能用。
#include "ui/simple_pages.h"

#include "core/theme.h"

#include <QFrame>
#include <QLabel>
#include <QScrollArea>
#include <QVBoxLayout>

SimplePage::SimplePage(const QString& title, const QString& subtitle, const QString& body,
                       const QString& badge, QWidget* parent)
    : QWidget(parent) {
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    auto* scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    root->addWidget(scroll);

    auto* content = new QWidget(scroll);
    auto* layout = new QVBoxLayout(content);
    layout->setContentsMargins(32, 28, 32, 32);
    layout->setSpacing(14);

    auto* titleLabel = new QLabel(title, content);
    titleLabel->setObjectName(QStringLiteral("PageTitle"));
    layout->addWidget(titleLabel);

    auto* subLabel = new QLabel(subtitle, content);
    subLabel->setObjectName(QStringLiteral("PageSub"));
    subLabel->setWordWrap(true);
    layout->addWidget(subLabel);

    auto* panel = new QFrame(content);
    panel->setObjectName(QStringLiteral("Panel"));
    auto* panelLayout = new QVBoxLayout(panel);
    panelLayout->setContentsMargins(22, 20, 22, 20);
    panelLayout->setSpacing(10);

    auto* badgeLabel = new QLabel(badge, panel);
    badgeLabel->setStyleSheet(theme::style(QStringLiteral("color: {accent}; background: {accentSoft};"))
                                   + QStringLiteral("border-radius:9px;padding:3px 10px;"));
    badgeLabel->setFixedWidth(badgeLabel->sizeHint().width() + 4);
    panelLayout->addWidget(badgeLabel);

    auto* bodyLabel = new QLabel(body, panel);
    bodyLabel->setObjectName(QStringLiteral("Muted"));
    bodyLabel->setWordWrap(true);
    bodyLabel->setTextFormat(Qt::PlainText);
    panelLayout->addWidget(bodyLabel);
    layout->addWidget(panel);
    layout->addStretch();
    scroll->setWidget(content);
}
