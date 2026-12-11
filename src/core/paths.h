// 备忘：目录优先级别改（JSQ_DATA_DIR > userdata > data > %APPDATA%\加速球），JSQ_DATA_DIR 是我测试用的沙箱开关。
#pragma once

#include <QString>

namespace paths {

QString programDir();
QString dataRoot();
QString configDir();
QString logsDir();
QString clipboardDir();
QString quarantineDir();
QString cacheDir();
QString configFile();
QString resourcesDir();
QString resourceFile(const QString& rel);
bool ensureDirs();

}
