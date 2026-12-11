// 备忘：「晴」图标按占用率变色，画一次缓存起来，别每帧重画。
// 提醒（Qt）：QIcon 按 5% 一档缓存，托盘刷新太勤会闪。
#pragma once

#include <QIcon>
#include <QPixmap>

namespace brand {

QPixmap qingPixmap(int size = 64);
QPixmap ballPixmap(int size = 256);
QIcon qingIcon();
QIcon ballIcon();
QIcon trayIcon(int percent = -1, bool boosting = false);

}
