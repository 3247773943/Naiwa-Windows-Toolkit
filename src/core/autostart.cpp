// 提醒（数据）：自启只写 HKCU Run，不需要管理员；值里带 --minimized，开机只进托盘。
#include "core/autostart.h"

#include <QCoreApplication>
#include <QDir>
#include <QSettings>

namespace autostart {

namespace {
const char* kRunKey = "HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Run";
const char* kValueName = "NaiwaWorkbench";
}

bool isEnabled() {
    QSettings run(QString::fromLatin1(kRunKey), QSettings::NativeFormat);
    return run.contains(QString::fromLatin1(kValueName));
}

bool setEnabled(bool enabled, QString* error) {
    QSettings run(QString::fromLatin1(kRunKey), QSettings::NativeFormat);
    if (enabled) {
        const QString exe = QDir::toNativeSeparators(QCoreApplication::applicationFilePath());
        run.setValue(QString::fromLatin1(kValueName), QStringLiteral("\"%1\" --minimized").arg(exe));
    } else {
        run.remove(QString::fromLatin1(kValueName));
    }
    run.sync();
    if (run.status() != QSettings::NoError) {
        if (error != nullptr) {
            *error = QStringLiteral("写入开机自启失败");
        }
        return false;
    }
    return true;
}

} // namespace autostart
