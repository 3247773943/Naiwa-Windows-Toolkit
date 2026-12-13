// 备忘：投屏器运行时的 adb/scrcpy 全部随包分发，路径统一从这里取，避免散落各页面。
#pragma once

#include <QString>

namespace projector_paths {

QString toolsDir();
QString adbPath();
QString scrcpyPath();
QString scrcpyDir();
bool toolsReady(QString* detail = nullptr);
QString logPath();
void appendLog(const QString& message);

}  // namespace projector_paths
