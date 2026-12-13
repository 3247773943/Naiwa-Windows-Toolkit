#pragma once

#include <QColor>
#include <QString>

namespace theme {

// 备忘：主题只有深色、浅色两种实际外观；“跟随时间”在 setMode 时折算成其中一种。
enum class Mode {
    Dark,
    Light,
};

struct Palette {
    QColor bg;
    QColor sidebar;
    QColor surface;
    QColor surfaceAlt;
    QColor border;
    QColor text;
    QColor muted;
    QColor faint;
    QColor accent;
    QColor accentSoft;
    QColor success;
    QColor danger;
    QColor warn;
};

// mode 接受 dark / light / auto；auto 在 7:00–18:59 用浅色，其余时间用深色。
void setMode(const QString& mode);
QString mode();
bool isDark();
// 仅 auto 模式会用：时间跨过昼夜边界时返回 true，调用方重刷样式。
bool refreshAuto();

const Palette& palette();
QString styleSheet();

QColor low();
QColor mid();
QColor high();
QString style(const QString& tpl);
QString cardStyle();
QString titleStyle();
QString subtitleStyle();
QString sectionStyle();
QString footerStyle();
QString separatorStyle();

// 备忘：尺寸只从这里取，页面里不要散落魔法数字。
inline constexpr int SPACE_XS = 4;
inline constexpr int SPACE_S = 8;
inline constexpr int SPACE_M = 12;
inline constexpr int SPACE_L = 16;
inline constexpr int SPACE_XL = 20;
inline constexpr int BTN_HEIGHT_SM = 30;
inline constexpr int BTN_HEIGHT_MD = 34;
inline constexpr int BTN_HEIGHT_LG = 40;
inline constexpr int RADIUS_CARD = 12;
inline constexpr int RADIUS_BTN = 8;
inline constexpr int PAGE_MARGIN = SPACE_XL;
inline constexpr int PAGE_MARGIN_TOP = SPACE_L;
inline constexpr int PAGE_MARGIN_BOTTOM = SPACE_XL;
inline constexpr int SECTION_GAP = SPACE_L;
inline constexpr int BTN_MIN_HEIGHT = BTN_HEIGHT_MD;

} // namespace theme
