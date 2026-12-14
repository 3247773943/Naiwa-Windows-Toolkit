#include "ui/empty_state.h"

#include "core/theme.h"

#include <QEvent>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QPixmap>
#include <QPushButton>
#include <QShowEvent>
#include <QVBoxLayout>
#include <QWindow>

EmptyState::EmptyState(const QString& image, const QString& title, const QString& text,
                       const QString& action, QWidget* parent)
    : QWidget(parent)
    , m_base(image)
{
    setObjectName(QStringLiteral("EmptyState"));
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 8, 0, 8);
    layout->setSpacing(6);
    layout->setAlignment(Qt::AlignCenter);
    setMinimumHeight(m_compact ? 228 : 300);

    m_image = new QLabel(this);
    m_image->setAlignment(Qt::AlignCenter);
    m_image->setAttribute(Qt::WA_TransparentForMouseEvents);
    m_image->setFixedSize(220, 160);
    layout->addWidget(m_image, 0, Qt::AlignHCenter);

    m_title = new QLabel(title, this);
    m_title->setAlignment(Qt::AlignCenter);
    m_title->setWordWrap(true);
    m_title->setStyleSheet(theme::style(QStringLiteral("font-size: 16px; font-weight: 600; color: {text};")));
    layout->addWidget(m_title);

    m_text = new QLabel(text, this);
    m_text->setAlignment(Qt::AlignCenter);
    m_text->setWordWrap(true);
    m_text->setMaximumWidth(380);
    m_text->setStyleSheet(theme::style(QStringLiteral("font-size: 13px; color: {muted};")));
    layout->addWidget(m_text, 0, Qt::AlignHCenter);

    m_action = new QPushButton(action, this);
    m_action->setObjectName(QStringLiteral("Primary"));
    m_action->setCursor(Qt::PointingHandCursor);
    m_action->setMinimumHeight(theme::BTN_MIN_HEIGHT);
    m_action->setVisible(!action.isEmpty());
    layout->addWidget(m_action, 0, Qt::AlignHCenter);

    refreshImage();
}

void EmptyState::setMessage(const QString& title, const QString& text)
{
    m_title->setText(title);
    m_text->setText(text);
}

void EmptyState::setCompact(bool compact)
{
    m_compact = compact;
    m_image->setFixedSize(compact ? QSize(160, 116) : QSize(220, 160));
    setMinimumHeight(compact ? 228 : 300);
    refreshImage();
}

QPushButton* EmptyState::actionButton() const
{
    return m_action;
}

void EmptyState::refreshImage()
{
    if (m_image == nullptr || m_base.isEmpty()) {
        return;
    }
    const bool hidpi = QGuiApplication::primaryScreen() != nullptr
                       && QGuiApplication::primaryScreen()->devicePixelRatio() >= 1.5;
    const QString path = hidpi ? QStringLiteral(":/empty/%1@2x.png").arg(m_base)
                               : QStringLiteral(":/empty/%1.png").arg(m_base);
    QPixmap pixmap(path);
    if (pixmap.isNull()) {
        m_image->setVisible(false);
        return;
    }
    const QSize logical = m_compact ? QSize(160, 116) : QSize(220, 160);
    const int scale = hidpi ? 2 : 1;
    pixmap = pixmap.scaled(logical * scale, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    if (hidpi) {
        pixmap.setDevicePixelRatio(2.0);
    }
    m_image->setVisible(true);
    m_image->setPixmap(pixmap);
}

void EmptyState::showEvent(QShowEvent* event)
{
    QWidget::showEvent(event);
    if (window() != nullptr) {
        window()->installEventFilter(this);
    }
    if (m_image != nullptr) {
        m_image->setVisible(window() == nullptr || window()->height() >= 700);
    }
}

bool EmptyState::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == window() && event->type() == QEvent::Resize && m_image != nullptr) {
        m_image->setVisible(window()->height() >= 700);
    }
    return QWidget::eventFilter(watched, event);
}
