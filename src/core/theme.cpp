// 提醒（Qt）：颜色统一在这里改，页面里不要再散落硬编码色；唯一例外是卡片图标的自定义强调色。
#include "core/theme.h"

#include <QPair>
#include <QTime>
#include <QVector>

namespace theme {
namespace {

QString g_mode = QStringLiteral("dark");
bool g_dark = true;

const Palette& darkPalette() {
    static const Palette p{
        QColor(QStringLiteral("#0A0B0E")),
        QColor(QStringLiteral("#0F1116")),
        QColor(QStringLiteral("#14161C")),
        QColor(QStringLiteral("#1B1E26")),
        QColor(QStringLiteral("#2A2E38")),
        QColor(QStringLiteral("#F4F5F7")),
        QColor(QStringLiteral("#9BA1AE")),
        QColor(QStringLiteral("#6F7582")),
        QColor(QStringLiteral("#F5C451")),
        QColor(245, 196, 81, 36),
        QColor(QStringLiteral("#63C98B")),
        QColor(QStringLiteral("#E06C75")),
        QColor(QStringLiteral("#E0B15C")),
    };
    return p;
}

const Palette& lightPalette() {
    static const Palette p{
        QColor(QStringLiteral("#F3EEE4")),
        QColor(QStringLiteral("#EAE2D3")),
        QColor(QStringLiteral("#FFFCF5")),
        QColor(QStringLiteral("#F7F0E3")),
        QColor(QStringLiteral("#D8CCB8")),
        QColor(QStringLiteral("#262016")),
        QColor(QStringLiteral("#6A6255")),
        QColor(QStringLiteral("#8D8372")),
        QColor(QStringLiteral("#A96300")),
        QColor(169, 99, 0, 30),
        QColor(QStringLiteral("#2E7D4F")),
        QColor(QStringLiteral("#B4463F")),
        QColor(QStringLiteral("#9A6500")),
    };
    return p;
}

bool darkAt(const QString& mode) {
    if (mode == QLatin1String("light")) {
        return false;
    }
    if (mode == QLatin1String("auto")) {
        const int hour = QTime::currentTime().hour();
        return hour < 7 || hour >= 19;
    }
    return true;
}

QString normalized(const QString& mode) {
    if (mode == QLatin1String("light") || mode == QLatin1String("auto")) {
        return mode;
    }
    return QStringLiteral("dark");
}

QString lightOverrides() {
    return QStringLiteral(R"STYLE(
QPushButton#Primary { background: #F5C451; color: #1A1300; }
QPushButton#Primary:hover { background: #FFD36A; }
QPushButton#Primary:disabled { background: #E7D9B7; color: #7A6B52; }
QPushButton#Link { color: #9A5B00; }
QPushButton#Link:hover { color: #7A4500; }
QPushButton#UserName { color: #9A5B00; border-bottom-color: #D9A23D; }
QPushButton#UserName:hover { color: #7A4500; border-bottom-color: #B98218; }
QFrame#Hero {
    background: qlineargradient(x1:0, y1:0, x2:1, y2:1, stop:0 #FFF8E8, stop:0.55 #FAF0DC, stop:1 #F1E6D1);
    border: 1px solid #E3D2AF;
}
QFrame#Card:hover { background: #FFF8EC; border: 1px solid #C9B896; }
QPushButton#NavButton:hover { background: #F0E4D1; border-color: #C9B896; }
QScrollBar::handle:vertical, QScrollBar::handle:horizontal { background: #D6C9B2; }
QScrollBar::handle:vertical:hover, QScrollBar::handle:horizontal:hover { background: #BFAF93; }
QScrollBar::handle:vertical:pressed, QScrollBar::handle:horizontal:pressed { background: #C99A2E; }
QComboBox::down-arrow { image: url(:/brand/chevron-down-light.png); }
QSpinBox::up-arrow, QDoubleSpinBox::up-arrow { image: url(:/brand/spin-up-light.png); }
QSpinBox::down-arrow, QDoubleSpinBox::down-arrow { image: url(:/brand/spin-down-light.png); }
QPushButton:disabled { color: #7A6B52; border-color: #D8CCB8; }
QPushButton#Ghost:disabled { color: #7A6B52; border-color: #D8CCB8; }
)STYLE");
}

} // namespace

void setMode(const QString& mode) {
    g_mode = normalized(mode);
    g_dark = darkAt(g_mode);
}

QString mode() {
    return g_mode;
}

bool isDark() {
    return g_dark;
}

bool refreshAuto() {
    if (g_mode != QLatin1String("auto")) {
        return false;
    }
    const bool dark = darkAt(g_mode);
    if (dark == g_dark) {
        return false;
    }
    g_dark = dark;
    return true;
}

const Palette& palette() {
    return g_dark ? darkPalette() : lightPalette();
}

QString styleSheet() {
    QString qss = QString::fromUtf8(R"STYLE(
QWidget {
    color: #F4F5F7;
    font-family: "Microsoft YaHei UI";
    font-size: 13px;
}
QWidget#Root { background: transparent; }
QPushButton {
    background: #14161C;
    color: #F4F5F7;
    border: 1px solid #2A2E38;
    border-radius: 10px;
    padding: 7px 14px;
}
QPushButton:hover { border-color: #F5C451; color: #F5C451; }
QPushButton:pressed { background: #1B1E26; }
QPushButton:disabled { color: #5C6270; border-color: #23262F; }
QToolButton {
    background: transparent;
    color: #9BA1AE;
    border: 1px solid #2A2E38;
    border-radius: 8px;
    padding: 3px 8px;
}
QToolButton:hover { border-color: #F5C451; color: #F5C451; }
QFrame#Sidebar { background: #0F1116; border-right: 1px solid #222631; }
QLabel#BrandTitle { font-size: 18px; font-weight: 700; color: #F4F5F7; }
QLabel#BrandSub { font-size: 9px; letter-spacing: 1px; color: #6F7582; }
QLabel#BrandVersion { font-size: 10px; color: #6F7582; }
QLabel#NavSection { color: #6F7582; font-size: 10px; letter-spacing: 1px; padding: 8px 16px 2px 16px; }
QPushButton#NavButton {
    background: #171A21;
    border: 1px solid #3A3F4C;
    border-left: 3px solid transparent;
    border-radius: 10px;
    text-align: left;
    padding: 8px 11px;
    color: #9BA1AE;
}
QPushButton#NavButton:hover {
    background: #1B1E26;
    border-color: #3A3F4C;
    color: #F4F5F7;
}
QPushButton#NavButton:checked {
    background: rgba(245, 196, 81, 0.16);
    border-color: #3A3320;
    border-left: 3px solid #F5C451;
    color: #F5C451;
}
QLabel#PageTitle { font-size: 26px; font-weight: 700; }
QLabel#PageSub { color: #9BA1AE; font-size: 13px; }
QLabel#SectionTitle { font-size: 15px; font-weight: 600; }
QLabel#SectionHint { color: #6F7582; font-size: 11px; }
QLabel#Muted { color: #9BA1AE; }
QLabel#Faint { color: #6F7582; }
QLabel#Tiny { color: #6F7582; font-size: 10px; }
QLabel#BigNumber { font-size: 34px; font-weight: 700; color: #F4F5F7; }
QFrame#Card, QFrame#StatTile, QFrame#Panel {
    background: #14161C;
    border: 1px solid #2A2E38;
    border-radius: 18px;
}
QFrame#StatTile { border-radius: 16px; }
QFrame#Card:hover { background: #171A21; border: 1px solid #3A3F4C; }
QFrame#Hero {
    background: qlineargradient(x1:0, y1:0, x2:1, y2:1, stop:0 #1C1A12, stop:0.55 #16181D, stop:1 #101116);
    border: 1px solid #3A3320;
    border-radius: 20px;
}
QPushButton#Primary {
    background: #F5C451;
    color: #15171C;
    border: none;
    border-radius: 10px;
    padding: 9px 18px;
    font-weight: 600;
}
QPushButton#Primary:hover { background: #FFD36A; }
QPushButton#Primary:disabled { background: #5C5231; color: #A9A18A; }
QPushButton#Ghost {
    background: transparent;
    color: #F4F5F7;
    border: 1px solid #2A2E38;
    border-radius: 10px;
    padding: 8px 14px;
}
QPushButton#Ghost:hover { border-color: #F5C451; color: #F5C451; }
QPushButton#Ghost:disabled { color: #5C6270; border-color: #23262F; }
QPushButton#SidebarToggle {
    background: #1B1E26;
    color: #F5C451;
    border: 1px solid #2A2E38;
    border-radius: 14px;
    outline: none;
    padding: 0;
    font-size: 15px;
}
QPushButton#SidebarToggle:hover { border-color: #F5C451; background: #22262F; }
QPushButton#BackButton {
    background: transparent;
    color: #9BA1AE;
    border: 1px solid #2A2E38;
    border-radius: 8px;
    padding: 3px 10px;
    font-size: 12px;
}
QPushButton#BackButton:hover { color: #F5C451; border-color: #F5C451; }
QPushButton#Link {
    background: transparent;
    border: none;
    color: #F5C451;
    padding: 2px 0;
    text-align: left;
}
QPushButton#Link:hover { color: #FFD36A; }
QPushButton#UserName {
    background: transparent;
    border: none;
    border-bottom: 2px solid #F5C451;
    color: #F5C451;
    padding: 0 2px 2px 2px;
    font-size: 28px;
    font-weight: 700;
    text-align: left;
}
QPushButton#UserName:hover { color: #FFD36A; border-bottom-color: #FFD36A; }
QLabel#HeroGreeting { font-size: 28px; font-weight: 700; color: #F4F5F7; }
QLabel#StatValue { font-size: 21px; font-weight: 700; color: #F4F5F7; }
QLineEdit {
    background: #14161C;
    border: 1px solid #2A2E38;
    border-radius: 8px;
    padding: 6px 10px;
    min-height: 22px;
}
QLineEdit:focus { border-color: #F5C451; }
QSpinBox, QDoubleSpinBox {
    background: #14161C;
    border: 1px solid #2A2E38;
    border-radius: 8px;
    padding: 4px 8px;
    min-height: 22px;
    color: #F4F5F7;
    selection-background-color: #F5C451;
    selection-color: #0A0B0E;
}
QSpinBox:focus, QDoubleSpinBox:focus { border-color: #F5C451; }
QSpinBox::up-button, QDoubleSpinBox::up-button {
    subcontrol-origin: border;
    subcontrol-position: top right;
    width: 22px;
    border-left: 1px solid #2A2E38;
    border-top-right-radius: 7px;
    background: transparent;
}
QSpinBox::down-button, QDoubleSpinBox::down-button {
    subcontrol-origin: border;
    subcontrol-position: bottom right;
    width: 22px;
    border-left: 1px solid #2A2E38;
    border-bottom-right-radius: 7px;
    background: transparent;
}
QSpinBox::up-button:hover, QDoubleSpinBox::up-button:hover,
QSpinBox::down-button:hover, QDoubleSpinBox::down-button:hover { background: #1B1E26; }
QSpinBox::up-arrow, QDoubleSpinBox::up-arrow { image: url(:/brand/spin-up-dark.png); width: 10px; height: 6px; }
QSpinBox::down-arrow, QDoubleSpinBox::down-arrow { image: url(:/brand/spin-down-dark.png); width: 10px; height: 6px; }
QDialogButtonBox QPushButton {
    background: transparent;
    color: #F4F5F7;
    border: 1px solid #2A2E38;
    border-radius: 10px;
    padding: 8px 14px;
}
QDialogButtonBox QPushButton:hover { border-color: #F5C451; color: #F5C451; }
QDialog { background: #0D0F14; }
QGroupBox {
    border: 1px solid #2A2E38;
    border-radius: 12px;
    margin-top: 12px;
    padding: 12px 10px 10px 10px;
    font-weight: 600;
}
QGroupBox::title {
    subcontrol-origin: margin;
    left: 12px;
    padding: 0 4px;
    color: #9BA1AE;
}
QScrollArea { border: none; background: transparent; }
QScrollArea > QWidget > QWidget { background: transparent; }
QScrollBar:vertical { background: transparent; width: 12px; margin: 3px; }
QScrollBar::handle:vertical { background: #343946; border-radius: 5px; min-height: 34px; }
QScrollBar::handle:vertical:hover { background: #4B5263; }
QScrollBar::handle:vertical:pressed { background: #F5C451; }
QScrollBar:horizontal { background: transparent; height: 12px; margin: 3px; }
QScrollBar::handle:horizontal { background: #343946; border-radius: 5px; min-width: 34px; }
QScrollBar::handle:horizontal:hover { background: #4B5263; }
QScrollBar::handle:horizontal:pressed { background: #F5C451; }
QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0; }
QScrollBar::add-line:horizontal, QScrollBar::sub-line:horizontal { width: 0; }
QComboBox {
    background: #14161C;
    border: 1px solid #2A2E38;
    border-radius: 8px;
    padding: 6px 10px;
    min-height: 22px;
}
QComboBox:hover { border-color: #3A3F4C; }
QComboBox::drop-down {
    subcontrol-origin: padding;
    subcontrol-position: top right;
    width: 28px;
    border: none;
    background: transparent;
}
QComboBox::down-arrow {
    image: url(:/brand/chevron-down-dark.png);
    width: 12px;
    height: 7px;
}
QComboBox QAbstractItemView {
    background: #14161C;
    color: #F4F5F7;
    selection-background-color: #2A2E38;
    selection-color: #F5C451;
    border: 1px solid #2A2E38;
    border-radius: 10px;
    padding: 5px;
    outline: 0;
}
QSlider::groove:horizontal { height: 4px; background: #2A2E38; border-radius: 2px; }
QSlider::sub-page:horizontal { background: #F5C451; border-radius: 2px; }
QSlider::handle:horizontal { width: 14px; margin: -6px 0; border-radius: 7px; background: #F5C451; }
QCheckBox { spacing: 8px; color: #F4F5F7; }
QCheckBox::indicator {
    width: 18px;
    height: 18px;
    border: 1px solid #3A3F4C;
    border-radius: 5px;
    background: #0F1116;
}
QCheckBox::indicator:checked { background: #F5C451; border-color: #F5C451; }
QFrame#ClipPopupPanel {
    background: #14161C;
    border: 1px solid #2A2E38;
    border-radius: 14px;
}
QLabel#PopupTitle { color: #F4F5F7; font-size: 18px; font-weight: 700; }
QLabel#PopupHint { color: #9BA1AE; font-size: 12px; }

QMenu {
    background: #14161C;
    color: #F4F5F7;
    border: 1px solid #2A2E38;
    border-radius: 12px;
    padding: 6px;
}
QMenu::item {
    margin: 1px 4px;
    padding: 7px 22px 7px 10px;
    border-radius: 7px;
}
QMenu::item:selected { background: #2A2E38; color: #F5C451; }
QMenu::separator { height: 1px; background: #2A2E38; margin: 5px 10px; }
QTableWidget, QTreeWidget {
    background-color: #14161C;
    alternate-background-color: #171A21;
    color: #F4F5F7;
    border: 1px solid #2A2E38;
    border-radius: 10px;
    gridline-color: #2A2E38;
    selection-background-color: #3A3320;
    selection-color: #F5C451;
}
QTableWidget::item, QTreeWidget::item { padding: 4px 6px; }
QTableWidget::item:selected, QTreeWidget::item:selected { background: #3A3320; color: #F5C451; }
QHeaderView::section {
    background: #1B1E26;
    color: #9BA1AE;
    border: none;
    border-bottom: 1px solid #2A2E38;
    padding: 5px;
}
QTableCornerButton::section { background: #1B1E26; border: none; }
QTreeWidget::branch { background: transparent; }
QToolTip {
    background: #1B1E26;
    color: #F4F5F7;
    border: 1px solid #2A2E38;
    padding: 5px;
}
)STYLE");

    if (!g_dark) {
        static const QPair<const char*, const char*> map[] = {
            {"#0A0B0E", "#F3EEE4"}, {"#0D0F14", "#FAF4E9"}, {"#0F1116", "#EAE2D3"},
            {"#101116", "#EFE5D4"}, {"#14161C", "#FFFCF5"}, {"#16181D", "#F7EEDC"},
            {"#161922", "#E2D7C5"}, {"#171A21", "#FFF8EC"}, {"#1B1E26", "#F7F0E3"},
            {"#1C1A12", "#FFF7E4"}, {"#222631", "#D2C5AE"}, {"#23262F", "#E3D8C7"},
            {"#2A2E38", "#D8CCB8"}, {"#3A3320", "#EAD6A8"}, {"#3A3F4C", "#B7A98F"},
            {"#5C5231", "#E3D3B0"}, {"#5C6270", "#A79C89"}, {"#63C98B", "#2E7D4F"},
            {"#6F7582", "#8D8372"}, {"#9BA1AE", "#6A6255"}, {"#A9A18A", "#9C8B6E"},
            {"#E06C75", "#B4463F"}, {"#E0B15C", "#9A6500"}, {"#F4F5F7", "#262016"},
            {"#F5C451", "#A96300"}, {"#FFD36A", "#8F5200"},
            {"rgba(245, 196, 81, 0.14)", "rgba(169, 99, 0, 0.12)"},
        };
        for (const auto& pair : map) {
            qss.replace(QString::fromLatin1(pair.first), QString::fromLatin1(pair.second));
        }
        qss += lightOverrides();
    }
    return qss;
}

QColor low() {
    return palette().success;
}

QColor mid() {
    return palette().warn;
}

QColor high() {
    return palette().danger;
}

QString style(const QString& tpl) {
    QString out = tpl;
    const Palette& p = palette();
    const QVector<QPair<QString, QString>> tokens = {
        {QStringLiteral("{bg}"), p.bg.name()},
        {QStringLiteral("{sidebar}"), p.sidebar.name()},
        {QStringLiteral("{surface}"), p.surface.name()},
        {QStringLiteral("{alt}"), p.surfaceAlt.name()},
        {QStringLiteral("{panel}"), p.surface.name()},
        {QStringLiteral("{border}"), p.border.name()},
        {QStringLiteral("{text}"), p.text.name()},
        {QStringLiteral("{muted}"), p.muted.name()},
        {QStringLiteral("{faint}"), p.faint.name()},
        {QStringLiteral("{accent}"), p.accent.name()},
        {QStringLiteral("{accentSoft}"), p.accentSoft.name(QColor::HexArgb)},
        {QStringLiteral("{success}"), p.success.name()},
        {QStringLiteral("{danger}"), p.danger.name()},
        {QStringLiteral("{warn}"), p.warn.name()},
    };
    for (const auto& token : tokens) {
        out.replace(token.first, token.second);
    }
    return out;
}

QString cardStyle() {
    return style(QStringLiteral("QFrame { background: {surface}; border: 1px solid {border}; border-radius: 16px; }"));
}

QString titleStyle() {
    return style(QStringLiteral("font-size:26px;font-weight:700;color:{text};"));
}

QString subtitleStyle() {
    return style(QStringLiteral("color:{muted};font-size:13px;"));
}

QString sectionStyle() {
    return style(QStringLiteral("font-size:15px;font-weight:600;color:{text};"));
}

QString footerStyle() {
    return style(QStringLiteral("color:{faint};font-size:10px;"));
}

QString separatorStyle() {
    return style(QStringLiteral("background:{border};max-height:1px;border:none;"));
}

} // namespace theme
