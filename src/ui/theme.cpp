#include "ui/theme.h"

#include <QHash>

namespace theme {

namespace {

Palette makeLight() {
    Palette p;
    p.dark = false;
    p.bg = QColor(QStringLiteral("#F5F6F8"));
    p.panel = QColor(QStringLiteral("#FFFFFF"));
    p.alt = QColor(QStringLiteral("#F7F8FA"));
    p.border = QColor(QStringLiteral("#DCDCDC"));
    p.text = QColor(QStringLiteral("#333333"));
    p.muted = QColor(QStringLiteral("#666666"));
    p.faint = QColor(QStringLiteral("#888888"));
    p.accent = QColor(QStringLiteral("#1B5E20"));
    p.accentBg = QColor(QStringLiteral("#E8F5E9"));
    p.success = QColor(QStringLiteral("#2F7D3A"));
    p.danger = QColor(QStringLiteral("#A02020"));
    p.warnText = QColor(QStringLiteral("#8A6100"));
    p.warnBg = QColor(QStringLiteral("#FFF6E0"));
    p.warnBorder = QColor(QStringLiteral("#F0D9A0"));
    return p;
}

Palette makeDark() {
    Palette p;
    p.dark = true;
    p.bg = QColor(QStringLiteral("#1E2126"));
    p.panel = QColor(QStringLiteral("#252A31"));
    p.alt = QColor(QStringLiteral("#2C323A"));
    p.border = QColor(QStringLiteral("#3A414B"));
    p.text = QColor(QStringLiteral("#E6E8EB"));
    p.muted = QColor(QStringLiteral("#A9B0BA"));
    p.faint = QColor(QStringLiteral("#8A919C"));
    p.accent = QColor(QStringLiteral("#7BD88F"));
    p.accentBg = QColor(QStringLiteral("#2B3A31"));
    p.success = QColor(QStringLiteral("#6CCB84"));
    p.danger = QColor(QStringLiteral("#FF7B7B"));
    p.warnText = QColor(QStringLiteral("#F0C674"));
    p.warnBg = QColor(QStringLiteral("#3A3323"));
    p.warnBorder = QColor(QStringLiteral("#5A4C2A"));
    return p;
}

Palette& current() {
    static Palette p = makeLight();
    return p;
}

}  // namespace

QColor low() { return QColor(QStringLiteral("#3DDC84")); }
QColor mid() { return QColor(QStringLiteral("#FFC107")); }
QColor high() { return QColor(QStringLiteral("#FF5252")); }
QColor text() { return QColor(QStringLiteral("#FFFFFF")); }
QColor ringHover() { return QColor(QStringLiteral("#7FE7FF")); }
QColor toastBg() { return QColor(QStringLiteral("#E6202020")); }
QColor toastText() { return QColor(QStringLiteral("#F2FFFFFF")); }
QColor diskWarn() { return QColor(QStringLiteral("#E8833A")); }

QColor percentColor(int percent) {
    if (percent < 60) {
        return low();
    }
    if (percent <= 85) {
        return mid();
    }
    return high();
}

QColor darken(const QColor& color) {
    const QString name = color.name().toUpper();
    if (name == QLatin1String("#3DDC84")) {
        return QColor(QStringLiteral("#1E8F52"));
    }
    if (name == QLatin1String("#FFC107")) {
        return QColor(QStringLiteral("#B58400"));
    }
    if (name == QLatin1String("#FF5252")) {
        return QColor(QStringLiteral("#A32B2B"));
    }
    return color.darker(115);
}

const Palette& palette() { return current(); }

void setDark(bool dark) { current() = dark ? makeDark() : makeLight(); }

bool isDark() { return current().dark; }

QString style(const QString& tpl) {
    const Palette& p = current();
    static const QHash<QString, QColor Palette::*> tokens = {
        {QStringLiteral("bg"), &Palette::bg},
        {QStringLiteral("panel"), &Palette::panel},
        {QStringLiteral("alt"), &Palette::alt},
        {QStringLiteral("border"), &Palette::border},
        {QStringLiteral("text"), &Palette::text},
        {QStringLiteral("muted"), &Palette::muted},
        {QStringLiteral("faint"), &Palette::faint},
        {QStringLiteral("accent"), &Palette::accent},
        {QStringLiteral("accent_bg"), &Palette::accentBg},
        {QStringLiteral("success"), &Palette::success},
        {QStringLiteral("danger"), &Palette::danger},
        {QStringLiteral("warn_text"), &Palette::warnText},
        {QStringLiteral("warn_bg"), &Palette::warnBg},
        {QStringLiteral("warn_border"), &Palette::warnBorder},
    };
    QString out = tpl;
    for (auto it = tokens.constBegin(); it != tokens.constEnd(); ++it) {
        const QString color = (p.*(it.value())).name();
        out.replace(QLatin1Char('{') + it.key() + QLatin1Char('}'), color);
    }
    return out;
}

QString cardStyle() {
    return style(QStringLiteral("QFrame#Card { background: {panel}; border: 1px solid {border};"
                                " border-radius: %1px; }").arg(CARD_RADIUS));
}

QString navStyle() {
    return style(QStringLiteral("QListWidget { background: {panel}; border: 1px solid {border};"
                                " border-radius: 6px; padding: 4px; outline: none; }"
                                "QListWidget::item { padding: 8px 10px; border-radius: 4px; outline: none; }"
                                "QListWidget::item:selected { background: {accent_bg}; color: {accent}; }"));
}

QString titleStyle() { return QStringLiteral("font-size: %1px; font-weight: 600;").arg(FONT_TITLE); }

QString subtitleStyle() { return style(QStringLiteral("color: {muted}; font-size: 12px;")); }

QString sectionStyle() { return QStringLiteral("font-size: %1px; font-weight: 600;").arg(FONT_SECTION); }

QString footerStyle() { return style(QStringLiteral("color: {faint}; font-size: 11px;")); }

QString tipStyle() { return style(QStringLiteral("color: {faint}; font-size: 11px;")); }

QString separatorStyle() { return style(QStringLiteral("background: {border}; border: none;")); }

QString readonlyCheckStyle() { return style(QStringLiteral("color: {text};")); }

}
