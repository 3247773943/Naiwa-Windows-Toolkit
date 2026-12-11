#include "core/autostart.h"

#include "core/log.h"

#include <QCoreApplication>
#include <QDir>

#include <windows.h>

namespace {

const wchar_t* kRunKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
const wchar_t* kValueName = L"AccelBallQt";

}  // namespace

namespace autostart {

QString command() {
    const QString exe = QDir::toNativeSeparators(QCoreApplication::applicationFilePath());
    return QStringLiteral("\"%1\"").arg(exe);
}

bool isEnabled() {
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunKey, 0, KEY_READ, &key) != ERROR_SUCCESS) {
        return false;
    }
    wchar_t buf[1024]{};
    DWORD size = sizeof(buf);
    const LONG rc = RegQueryValueExW(key, kValueName, nullptr, nullptr, reinterpret_cast<LPBYTE>(buf), &size);
    RegCloseKey(key);
    return rc == ERROR_SUCCESS;
}

bool setEnabled(bool enabled) {
    HKEY key = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, kRunKey, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &key, nullptr) !=
        ERROR_SUCCESS) {
        return false;
    }
    LONG rc = ERROR_SUCCESS;
    if (enabled) {
        const QString cmd = command();
        const std::wstring wide = cmd.toStdWString();
        rc = RegSetValueExW(key, kValueName, 0, REG_SZ, reinterpret_cast<const BYTE*>(wide.c_str()),
                            static_cast<DWORD>((wide.size() + 1) * sizeof(wchar_t)));
    } else {
        rc = RegDeleteValueW(key, kValueName);
        if (rc == ERROR_FILE_NOT_FOUND) {
            rc = ERROR_SUCCESS;
        }
    }
    RegCloseKey(key);
    logger::info("autostart", QStringLiteral("开机自启设置为 %1（结果 %2）").arg(enabled).arg(rc));
    return rc == ERROR_SUCCESS;
}

}
