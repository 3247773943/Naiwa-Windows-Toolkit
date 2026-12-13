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

inline constexpr int PAGE_MARGIN = 20;
inline constexpr int PAGE_MARGIN_TOP = 16;
inline constexpr int PAGE_MARGIN_BOTTOM = 20;
inline constexpr int SECTION_GAP = 16;
inline constexpr int BTN_MIN_HEIGHT = 34;

} // namespace theme
