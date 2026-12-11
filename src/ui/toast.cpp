#include "ui/toast.h"

#include "ui/theme.h"

#include <QFontMetrics>
#include <QGuiApplication>
#include <QPainter>
#include <QScreen>
#include <QTimer>

namespace {
constexpr int PAD_X = 18;
constexpr int PAD_Y = 12;
constexpr int RADIUS = 12;
constexpr int LIFT_PX = 8;
}

ToastWindow::ToastWindow(QWidget* parent)
    : QWidget(parent, Qt::FramelessWindowHint | Qt::Tool | Qt::WindowStaysOnTopHint) {
    setAttribute(Qt::WA_TranslucentBackground, true);
    setAttribute(Qt::WA_ShowWithoutActivating, true);
    setAttribute(Qt::WA_TransparentForMouseEvents, true);

    m_introTimer = new QTimer(this);
    m_introTimer->setInterval(16);
    connect(m_introTimer, &QTimer::timeout, this, [this] {
        m_introStep = qMin(12, m_introStep + 1);
        const qreal t = m_introStep / 12.0;
        m_alpha = t;
        m_lift = LIFT_PX * (1.0 - t);
        setWindowOpacity(qBound(0.0, m_alpha, 1.0));
        update();
        if (m_introStep >= 12) {
            m_introTimer->stop();
        }
    });

    m_hideTimer = new QTimer(this);
    m_hideTimer->setSingleShot(true);
    connect(m_hideTimer, &QTimer::timeout, this, &ToastWindow::hideNow);
}

void ToastWindow::showToast(const QString& text, const QString& sub, bool large, const QRect& anchor, int edge) {
    m_text = text;
    m_sub = sub;
    m_large = large;

    QFont f(QStringLiteral("Microsoft YaHei UI"));
    f.setPixelSize(large ? 20 : 13);
    f.setBold(true);
    QFontMetrics fm(f);
    int w = fm.horizontalAdvance(text);
    int h = fm.height();
    if (!sub.isEmpty()) {
        QFont sf(QStringLiteral("Microsoft YaHei UI"));
        sf.setPixelSize(large ? 12 : 11);
        QFontMetrics sfm(sf);
        w = qMax(w, sfm.horizontalAdvance(sub));
        h += sfm.height() + 4;
    }
    const int width = w + PAD_X * 2;
    const int height = h + PAD_Y * 2;
    setFixedSize(width, height);

    QScreen* screen = QGuiApplication::screenAt(anchor.center());
    if (screen == nullptr) {
        screen = QGuiApplication::primaryScreen();
    }
    const QRect area = screen->availableGeometry();
    int x = anchor.center().x() - width / 2;
    int y = anchor.top() - height - 10;
    if (edge == 3) {  // bottom
        y = anchor.bottom() + 10;
    }
    x = qBound(area.left() + 4, x, area.right() - width - 4);
    y = qBound(area.top() + 4, y, area.bottom() - height - 4);
    move(x, y);

    m_introStep = 0;
    m_alpha = 0.0;
    m_lift = LIFT_PX;
    setWindowOpacity(0.0);
    show();
    raise();
    m_introTimer->start();
    m_hideTimer->start(large ? 3200 : 2500);
}

void ToastWindow::hideNow() {
    m_introTimer->stop();
    hide();
}

void ToastWindow::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    QRectF box = rect();
    box.translate(0, -m_lift);

    QColor bg(theme::toastBg());
    p.setPen(Qt::NoPen);
    p.setBrush(bg);
    p.drawRoundedRect(box, RADIUS, RADIUS);

    QColor fg(theme::toastText());
    int y = static_cast<int>(box.top()) + PAD_Y;
    if (m_large) {
        QFont f(QStringLiteral("Microsoft YaHei UI"));
        f.setPixelSize(20);
        f.setBold(true);
        p.setFont(f);
        p.setPen(fg);
        QFontMetrics fm(f);
        p.drawText(QRectF(box.left(), y, box.width(), fm.height()), Qt::AlignCenter, m_text);
        y += fm.height() + 4;
        if (!m_sub.isEmpty()) {
            QFont sf(QStringLiteral("Microsoft YaHei UI"));
            sf.setPixelSize(12);
            p.setFont(sf);
            QColor subFg = fg;
            subFg.setAlpha(190);
            p.setPen(subFg);
            QFontMetrics sfm(sf);
            p.drawText(QRectF(box.left(), y, box.width(), sfm.height()), Qt::AlignCenter, m_sub);
        }
    } else {
        QFont f(QStringLiteral("Microsoft YaHei UI"));
        f.setPixelSize(13);
        p.setFont(f);
        p.setPen(fg);
        QFontMetrics fm(f);
        p.drawText(QRectF(box.left(), y, box.width(), fm.height()), Qt::AlignCenter, m_text);
        y += fm.height() + 4;
        if (!m_sub.isEmpty()) {
            QFont sf(QStringLiteral("Microsoft YaHei UI"));
            sf.setPixelSize(11);
            p.setFont(sf);
            QColor subFg = fg;
            subFg.setAlpha(180);
            p.setPen(subFg);
            p.drawText(QRectF(box.left() + PAD_X, y, box.width() - PAD_X * 2, box.height() - y), Qt::AlignCenter, m_sub);
        }
    }
}
