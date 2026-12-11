// 备忘：颜色、间距、字号只在这改，paint 里再写死十六进制就该挨骂了。
// 提醒（Qt）：窗口里的内联样式统一用 theme::style("{muted}") 这种占位，深浅色换调色板就够，不用满屏 if。
#pragma once

#include <QColor>
#include <QString>

class QWidget;

namespace theme {

QColor low();
QColor mid();
QColor high();
QColor text();
QColor ringHover();
QColor toastBg();
QColor toastText();
QColor diskWarn();

QColor percentColor(int percent);
QColor darken(const QColor& color);

// 界面调色板（与 Python 版 theme.py 的 LIGHT / DARK 一一对应）
struct Palette {
    bool dark = false;
    QColor bg;          // 窗口底色
    QColor panel;       // 卡片/输入框底色
    QColor alt;         // 次级面板
    QColor border;      // 边框
    QColor text;        // 正文
    QColor muted;       // 次要文字
    QColor faint;       // 更淡的提示
    QColor accent;      // 强调色
    QColor accentBg;    // 强调底色
    QColor success;
    QColor danger;
    QColor warnText;
    QColor warnBg;
    QColor warnBorder;
};

const Palette& palette();
void setDark(bool dark);
bool isDark();

// 把 "{muted}" 这类占位换成当前调色板的颜色；CSS 花括号原样保留
QString style(const QString& tpl);

QString cardStyle();
QString navStyle();
QString titleStyle();
QString subtitleStyle();
QString sectionStyle();
QString footerStyle();
QString tipStyle();
QString separatorStyle();
QString readonlyCheckStyle();

// 尺寸/字号（与 Python 版 theme.py 对齐）
inline constexpr int PAGE_MARGIN = 20;
inline constexpr int PAGE_MARGIN_TOP = 16;
inline constexpr int PAGE_MARGIN_BOTTOM = 14;
inline constexpr int SECTION_GAP = 12;
inline constexpr int CARD_SPACING = 8;
inline constexpr int CARD_RADIUS = 8;
inline constexpr int BTN_MIN_HEIGHT = 30;
inline constexpr int FONT_TITLE = 17;
inline constexpr int FONT_SECTION = 13;
inline constexpr int FONT_BODY = 12;
inline constexpr int FONT_FOOTER = 11;
inline constexpr int DURATION_MS = 180;

}
