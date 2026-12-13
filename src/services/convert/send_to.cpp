#include "services/convert/send_to.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStandardPaths>

#include <windows.h>
#include <objbase.h>
#include <shlobj.h>

namespace {

QString executablePath() {
    return QDir::toNativeSeparators(QCoreApplication::applicationFilePath());
}

QString sendToDirectory() {
    QString appData = qEnvironmentVariable("APPDATA");
    if (appData.isEmpty()) {
        appData = QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation);
        if (!appData.isEmpty()) {
            appData = QFileInfo(appData).absolutePath();
        }
    }
    if (appData.isEmpty()) return QString();
    return QDir(appData).filePath(QStringLiteral("Microsoft/Windows/SendTo"));
}

} // namespace

namespace send_to {

QString shortcutPath() {
    const QString dir = sendToDirectory();
    return dir.isEmpty() ? QString() : QDir(dir).filePath(QStringLiteral("奶娃转换.lnk"));
}

bool installed() {
    const QString path = shortcutPath();
    return !path.isEmpty() && QFileInfo::exists(path);
}

bool create(QString* error) {
    if (error != nullptr) error->clear();
    const QString linkPath = shortcutPath();
    if (linkPath.isEmpty()) {
        if (error != nullptr) *error = QStringLiteral("找不到 Windows 的「发送到」目录。");
        return false;
    }
    if (!QDir().mkpath(QFileInfo(linkPath).absolutePath())) {
        if (error != nullptr) *error = QStringLiteral("创建「发送到」目录失败。");
        return false;
    }

    const HRESULT init = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    const bool uninit = SUCCEEDED(init);
    if (FAILED(init) && init != RPC_E_CHANGED_MODE) {
        if (error != nullptr) *error = QStringLiteral("初始化系统快捷方式接口失败。");
        return false;
    }

    IShellLinkW* link = nullptr;
    HRESULT hr = CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER,
                                  IID_IShellLinkW, reinterpret_cast<void**>(&link));
    if (FAILED(hr) || link == nullptr) {
        if (uninit) CoUninitialize();
        if (error != nullptr) *error = QStringLiteral("创建快捷方式对象失败。");
        return false;
    }

    const QString exe = executablePath();
    link->SetPath(reinterpret_cast<LPCWSTR>(exe.utf16()));
    link->SetArguments(L"--convert");
    link->SetDescription(L"用奶娃工作台转换文件");
    link->SetIconLocation(reinterpret_cast<LPCWSTR>(exe.utf16()), 0);

    IPersistFile* file = nullptr;
    hr = link->QueryInterface(IID_IPersistFile, reinterpret_cast<void**>(&file));
    if (SUCCEEDED(hr) && file != nullptr) {
        hr = file->Save(reinterpret_cast<LPCOLESTR>(linkPath.utf16()), TRUE);
        file->Release();
    }
    link->Release();
    if (uninit) CoUninitialize();

    if (FAILED(hr)) {
        if (error != nullptr) *error = QStringLiteral("写入快捷方式失败，可能被安全软件拦截。");
        return false;
    }
    return true;
}

bool remove(QString* error) {
    if (error != nullptr) error->clear();
    const QString path = shortcutPath();
    if (path.isEmpty() || !QFileInfo::exists(path)) return true;
    if (!QFile::remove(path)) {
        if (error != nullptr) *error = QStringLiteral("删除快捷方式失败，可能被占用。");
        return false;
    }
    return true;
}

} // namespace send_to
