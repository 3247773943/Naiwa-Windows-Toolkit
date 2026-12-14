// 备忘：卡片只负责展示和发信号，具体打开哪个页面由工作台路由。
#include <QHBoxLayout>
#include "ui/module_card.h"

#include "core/theme.h"

#include "ui/rounded_menu.h"

#include <QApplication>
#include <QContextMenuEvent>
#include <QCursor>
#include <QDrag>
#include <QLabel>
#include <QMimeData>
#include <QMenu>
#include <QMouseEvent>
#include <QPushButton>
#include <QVBoxLayout>

ModuleCard::ModuleCard(const QString& title, const QString& description, const QString& badge,
                       const QColor& accent, QWidget* parent)
    : QFrame(parent) {
    setObjectName(QStringLiteral("Card"));
    setCursor(Qt::PointingHandCursor);
    setMinimumHeight(150);
    setToolTip(QStringLiteral("拖动到侧栏可固定；右键可以固定到侧栏。"));

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(18, 16, 18, 16);
    layout->setSpacing(8);

    auto* top = new QHBoxLayout;
    auto* dot = new QLabel(this);
    dot->setFixedSize(9, 9);
    const QColor edge = theme::isDark() ? accent : accent.darker(155);
    dot->setStyleSheet(QStringLiteral("background:%1;border-radius:4px;").arg(edge.name()));
    top->addWidget(dot);

    auto* titleLabel = new QLabel(title, this);
    titleLabel->setObjectName(QStringLiteral("SectionTitle"));
    top->addWidget(titleLabel);
    top->addStretch();

    m_badge = new QLabel(badge, this);
    m_badge->setObjectName(QStringLiteral("Tiny"));
    m_badge->setStyleSheet(theme::style(QStringLiteral("color: {accent}; background: {accentSoft};"))
                               + QStringLiteral("border-radius:8px;padding:2px 8px;"));
    top->addWidget(m_badge);
    layout->addLayout(top);

    auto* desc = new QLabel(description, this);
    desc->setObjectName(QStringLiteral("Muted"));
    desc->setWordWrap(true);
    desc->setMinimumHeight(38);
    layout->addWidget(desc);
    layout->addStretch();

    auto* bottom = new QHBoxLayout;
    m_status = new QLabel(this);
    m_status->setObjectName(QStringLiteral("Faint"));
    bottom->addWidget(m_status, 1);

    m_action = new QPushButton(QStringLiteral("打开"), this);
    m_action->setObjectName(QStringLiteral("Link"));
    m_action->setCursor(Qt::PointingHandCursor);
    bottom->addWidget(m_action);
    layout->addLayout(bottom);

    connect(m_action, &QPushButton::clicked, this, &ModuleCard::activated);
}

void ModuleCard::setStatus(const QString& text) {
    m_status->setText(text);
}

void ModuleCard::setActionText(const QString& text) {
    m_action->setText(text);
}

void ModuleCard::setBadge(const QString& text) {
    m_badge->setText(text);
}

void ModuleCard::setModuleId(const QString& id) {
    m_moduleId = id;
}

void ModuleCard::setPinned(bool pinned) {
    m_pinned = pinned;
}

void ModuleCard::contextMenuEvent(QContextMenuEvent* event) {
    if (!m_moduleId.isEmpty()) {
        RoundedMenu menu(this);
        QAction* action = menu.addAction(m_pinned ? QStringLiteral("从侧栏移除") : QStringLiteral("固定到侧栏"));
        if (menu.exec(event->globalPos()) == action) {
            emit pinRequested(m_moduleId, !m_pinned);
        }
    }
    QFrame::contextMenuEvent(event);
}

void ModuleCard::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        m_dragStart = event->pos();
        m_dragging = false;
        m_ignoreRelease = false;
    }
    QFrame::mousePressEvent(event);
}

void ModuleCard::mouseMoveEvent(QMouseEvent* event) {
    if (m_moduleId.isEmpty() || m_dragging || !(event->buttons() & Qt::LeftButton) ||
        (event->pos() - m_dragStart).manhattanLength() < QApplication::startDragDistance()) {
        QFrame::mouseMoveEvent(event);
        return;
    }

    m_dragging = true;
    auto* drag = new QDrag(this);
    auto* mime = new QMimeData;
    mime->setData(QStringLiteral("application/x-naiwa-module"), m_moduleId.toUtf8());
    drag->setMimeData(mime);
    const QPixmap preview = grab();
    if (!preview.isNull()) {
        drag->setPixmap(preview.scaled(220, 150, Qt::KeepAspectRatio, Qt::SmoothTransformation));
        drag->setHotSpot(QPoint(drag->pixmap().width() / 2, 20));
    }
    drag->exec(Qt::MoveAction);
    drag->deleteLater();
    m_dragging = false;
    m_ignoreRelease = true;
    emit dragged(m_moduleId, QCursor::pos());
    event->accept();
}

void ModuleCard::mouseReleaseEvent(QMouseEvent* event) {
    if (m_ignoreRelease) {
        m_ignoreRelease = false;
        m_dragging = false;
        event->accept();
        return;
    }
    if (event->button() == Qt::LeftButton && !m_dragging) {
        emit activated();
    }
    QFrame::mouseReleaseEvent(event);
}
