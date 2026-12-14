// 备忘：配置备份只打包配置和剪贴板，不碰日志/缓存/光标备份。
#pragma once

#include <QString>

namespace backup {

struct Result {
    bool ok = false;
    QString message;
    QString path;
};

QString defaultFileName();
Result exportData(const QString& zipPath, bool includeClipboard);
bool validate(const QString& zipPath, QString* error);
Result restoreData(const QString& zipPath);

} // namespace backup
