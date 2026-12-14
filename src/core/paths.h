#pragma once

#include <QString>

namespace paths {

QString dataDir();
QString portableFlagFile();
// 便携版：exe 同目录有 portable.flag 时，数据放 exe/data；环境变量 NAIWA_DATA_DIR 优先。
bool portable();
QString configDir();
QString configFile();
QString programDir();
QString resourceFile(const QString& name);
QString quarantineDir();
QString logDir();
QString clipboardDir();
QString cursorDir();
QString cacheDir();
QString backgroundDir();
QString ensureDirs();
QString exePath();

} // namespace paths
