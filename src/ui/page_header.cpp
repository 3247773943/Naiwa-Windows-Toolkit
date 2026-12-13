#include "ui/page_header.h"

#include "core/theme.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QVBoxLayout>

PageHeader::PageHeader(const QString& title, const QString& subtitle,
                       const QString& badge, QWidget* parent)
    : QWidget(parent) {
    auto* outer = new QHBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, theme::SPACE_L);
    outer->setSpacing(theme::SPACE_M);

    auto* textBox = new QVBoxLayout;
    textBox->setContentsMargins(0, 0, 0, 0);
    textBox->setSpacing(6);
    m_title = new QLabel(title, this);
    m_title->setStyleSheet(theme::titleStyle());
    m_title->setWordWrap(false);
    textBox->addWidget(m_title);
    m_subtitle = new QLabel(subtitle, this);
    m_subtitle->setStyleSheet(theme::subtitleStyle());
    m_subtitle->setWordWrap(true);
    m_subtitle->setVisible(!subtitle.isEmpty());
    textBox->addWidget(m_subtitle);
    outer->addLayout(textBox, 1);

    m_actions = new QHBoxLayout;
    m_actions->setContentsMargins(0, 0, 0, 0);
    m_actions->setSpacing(theme::SPACE_S);
    outer->addLayout(m_actions);

    m_badge = new QLabel(this);
    m_badge->setAlignment(Qt::AlignCenter);
    m_badge->setFixedSize(58, 28);
    m_badge->setVisible(!badge.isEmpty());
    outer->addWidget(m_badge, 0, Qt::AlignTop);
    setBadge(badge);
}

void PageHeader::setBadge(const QString& text, const QColor& color) {
    if (m_badge == nullptr) return;
    const theme::Palette& p = theme::palette();
    const QColor fill = color.isValid() ? color : p.accent;
    m_badge->setText(text);
    m_badge->setStyleSheet(QStringLiteral(
        "background:%1;color:%2;border-radius:14px;font-size:11px;font-weight:700;")
        .arg(fill.name(), p.bg.name()));
    m_badge->setVisible(!text.isEmpty());
}
