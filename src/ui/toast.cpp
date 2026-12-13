#include "ui/toast.h"

#include "core/theme.h"

#include <QGraphicsOpacityEffect>
#include <QHash>
#include <QLabel>
#include <QList>
#include <QPointer>
#include <QPropertyAnimation>
#include <QTimer>
#include <QVBoxLayout>
#include <QWidget>

namespace {

QHash<QWidget*, QList<QPointer<Toast>>>& stacks() {
    static QHash<QWidget*, QList<QPointer<Toast>>> data;
    return data;
}

} // namespace

void Toast::notify(QWidget* parent, const QString& text, Kind kind, int ms) {
    if (parent == nullptr || text.trimmed().isEmpty()) return;
    QWidget* host = parent->window();
    if (host == nullptr || !host->isVisible()) return;
    QList<QPointer<Toast>>& list = stacks()[host];
    for (int i = list.size() - 1; i >= 0; --i) {
        Toast* old = list.at(i).data();
        if (old == nullptr) {
            list.removeAt(i);
            continue;
        }
        if (list.size() >= 2) {
            old->fadeOut();
            list.removeAt(i);
        }
    }
    auto* toast = new Toast(host, text, kind, ms);
    list.append(toast);
    repositionAll(host);
    toast->raise();
    toast->show();
}

Toast::Toast(QWidget* host, const QString& text, Kind kind, int ms)
    : QFrame(host)
    , m_ms(ms) {
    const theme::Palette& p = theme::palette();
    QColor edge = p.accent;
    if (kind == Success) edge = p.success;
    else if (kind == Warning) edge = p.warn;

    setAttribute(Qt::WA_TransparentForMouseEvents);
    setFocusPolicy(Qt::NoFocus);
    setObjectName(QStringLiteral("NaiwaToast"));
    setStyleSheet(QStringLiteral(
        "QFrame#NaiwaToast{background:%1;border:1px solid %2;border-left:3px solid %3;"
        "border-radius:%4px;}"
        "QLabel{background:transparent;color:%5;font-size:12px;}")
        .arg(p.surface.name(), p.border.name(), edge.name(),
             QString::number(theme::RADIUS_BTN), p.text.name()));
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(14, 10, 14, 10);
    auto* label = new QLabel(text, this);
    label->setWordWrap(true);
    label->setMaximumWidth(392);
    layout->addWidget(label);
    setMaximumWidth(420);
    adjustSize();

    m_opacity = new QGraphicsOpacityEffect(this);
    m_opacity->setOpacity(0.0);
    setGraphicsEffect(m_opacity);
    m_animation = new QPropertyAnimation(m_opacity, "opacity", this);
    m_animation->setDuration(120);
    m_animation->setStartValue(0.0);
    m_animation->setEndValue(1.0);
    m_animation->start();

    m_timer = new QTimer(this);
    m_timer->setSingleShot(true);
    m_timer->setInterval(qMax(800, m_ms));
    connect(m_timer, &QTimer::timeout, this, &Toast::fadeOut);
    m_timer->start();
}

void Toast::fadeOut() {
    if (m_animation == nullptr) {
        deleteLater();
        return;
    }
    m_animation->stop();
    m_animation->setDuration(200);
    m_animation->setStartValue(m_opacity != nullptr ? m_opacity->opacity() : 1.0);
    m_animation->setEndValue(0.0);
    connect(m_animation, &QPropertyAnimation::finished, this, [this] {
        QWidget* host = parentWidget();
        deleteLater();
        if (host != nullptr) repositionAll(host);
    }, Qt::SingleShotConnection);
    m_animation->start();
}

void Toast::repositionAll(QWidget* host) {
    if (host == nullptr) return;
    QList<QPointer<Toast>>& list = stacks()[host];
    int offset = theme::SPACE_XL;
    for (int i = list.size() - 1; i >= 0; --i) {
        Toast* toast = list.at(i).data();
        if (toast == nullptr) {
            list.removeAt(i);
            continue;
        }
        toast->adjustSize();
        const int x = host->width() - toast->width() - theme::SPACE_XL;
        const int y = host->height() - toast->height() - offset;
        toast->move(qMax(theme::SPACE_XL, x), qMax(theme::SPACE_XL, y));
        offset += toast->height() + theme::SPACE_S;
    }
}
