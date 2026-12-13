#pragma once

#include <QString>

namespace paths {

QString dataDir();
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
