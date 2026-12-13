// 备忘：ReadFile 在管道上会等满，客户端读响应必须用 PeekNamedPipe 轮询。
// 提醒（Qt）：这个文件可以被 GUI 线程调用，但 UAC 等待会阻塞；设置窗口一定要丢到 QtConcurrent。
#include "services/deep_client.h"

#include "core/deep_boost.h"
#include "core/meminfo.h"
#include "core/paths.h"
#include "core/service_host.h"
#include "core/version.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QLibraryInfo>
#include <QSaveFile>
#include <QStringList>
#include <QThread>

#include <windows.h>
#include <shellapi.h>
#include <tlhelp32.h>
#include <winsvc.h>

#include <vector>

namespace {

// 提醒（服务）：旧版加速球的服务和协议都能用；新服务没装时直接复用，用户不用再装一遍。
const wchar_t* const kLegacyServiceName = L"AccelBallBoost";
const wchar_t* const kLegacyPipeName = L"\\\\.\\pipe\\AccelBallBoost";

QString winError(DWORD code) {
    wchar_t* buffer = nullptr;
    const DWORD chars = FormatMessageW(
        FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
        nullptr, code, 0, reinterpret_cast<LPWSTR>(&buffer), 0, nullptr);
    QString text;
    if (chars > 0 && buffer != nullptr) {
        text = QString::fromWCharArray(buffer, static_cast<int>(chars)).trimmed();
    }
    if (buffer != nullptr) {
        LocalFree(buffer);
    }
    if (text.isEmpty()) {
        text = QStringLiteral("未知错误");
    }
    return QStringLiteral("%1（%2）").arg(text).arg(code);
}

QString currentExecutable() {
    std::vector<wchar_t> buffer(32768);
    const DWORD length = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
    if (length == 0) {
        return QCoreApplication::applicationFilePath();
    }
    return QString::fromWCharArray(buffer.data(), static_cast<int>(length));
}

QString normalizePath(QString path) {
    path.remove(QLatin1Char('"'));
    path = path.simplified().toLower();
    path.replace(QLatin1Char('\\'), QLatin1Char('/'));
    while (path.endsWith(QLatin1Char('/'))) {
        path.chop(1);
    }
    return path;
}

QString mapState(DWORD state) {
    switch (state) {
    case SERVICE_RUNNING:
        return QStringLiteral("running");
    case SERVICE_STOPPED:
        return QStringLiteral("stopped");
    case SERVICE_START_PENDING:
        return QStringLiteral("starting");
    case SERVICE_STOP_PENDING:
        return QStringLiteral("stopping");
    case SERVICE_PAUSED:
        return QStringLiteral("paused");
    default:
        return QStringLiteral("unknown");
    }
}

bool isElevated() {
    return deep_boost::isElevated();
}

bool queryServiceRunning(const wchar_t* name, quint32* pid = nullptr) {
    SC_HANDLE scm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
    if (scm == nullptr) {
        return false;
    }
    SC_HANDLE service = OpenServiceW(scm, name, SERVICE_QUERY_STATUS);
    if (service == nullptr) {
        CloseServiceHandle(scm);
        return false;
    }
    SERVICE_STATUS_PROCESS status{};
    DWORD needed = 0;
    const bool running = QueryServiceStatusEx(service, SC_STATUS_PROCESS_INFO,
                                              reinterpret_cast<LPBYTE>(&status),
                                              sizeof(status), &needed)
                         && status.dwCurrentState == SERVICE_RUNNING;
    if (running && pid != nullptr) {
        *pid = static_cast<quint32>(status.dwProcessId);
    }
    CloseServiceHandle(service);
    CloseServiceHandle(scm);
    return running;
}

QString queryServiceImage(const wchar_t* name) {
    SC_HANDLE scm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
    if (scm == nullptr) {
        return QString();
    }
    SC_HANDLE service = OpenServiceW(scm, name, SERVICE_QUERY_CONFIG);
    if (service == nullptr) {
        CloseServiceHandle(scm);
        return QString();
    }
    DWORD needed = 0;
    QueryServiceConfigW(service, nullptr, 0, &needed);
    if (needed == 0) {
        CloseServiceHandle(service);
        CloseServiceHandle(scm);
        return QString();
    }
    std::vector<BYTE> buffer(needed);
    auto* config = reinterpret_cast<LPQUERY_SERVICE_CONFIGW>(buffer.data());
    QString path;
    if (QueryServiceConfigW(service, config, needed, &needed) && config->lpBinaryPathName != nullptr) {
        path = QString::fromWCharArray(config->lpBinaryPathName);
    }
    CloseServiceHandle(service);
    CloseServiceHandle(scm);
    return path;
}

QString resultFile() {
    return paths::cacheDir() + QStringLiteral("/service_install.json");
}

bool writeBytes(HANDLE pipe, const QByteArray& bytes) {
    qint64 offset = 0;
    while (offset < bytes.size()) {
        DWORD written = 0;
        const DWORD chunk = static_cast<DWORD>(qMin<qint64>(bytes.size() - offset, 32768));
        if (!WriteFile(pipe, bytes.constData() + offset, chunk, &written, nullptr) || written == 0) {
            return false;
        }
        offset += written;
    }
    return true;
}

QJsonObject parseObject(const QByteArray& bytes) {
    QJsonParseError error{};
    const QJsonDocument document = QJsonDocument::fromJson(bytes, &error);
    if (error.error != QJsonParseError::NoError || !document.isObject()) {
        return QJsonObject();
    }
    return document.object();
}

bool waitForDeletion(SC_HANDLE scm, const QString& name) {
    for (int attempt = 0; attempt < 20; ++attempt) {
        SC_HANDLE service = OpenServiceW(
            scm, reinterpret_cast<LPCWSTR>(name.utf16()), SERVICE_ALL_ACCESS);
        if (service == nullptr) {
            if (GetLastError() == ERROR_SERVICE_DOES_NOT_EXIST) {
                return true;
            }
        } else {
            SERVICE_STATUS status{};
            ControlService(service, SERVICE_CONTROL_STOP, &status);
            CloseServiceHandle(service);
        }
        Sleep(300);
    }
    return false;
}

void killServiceProcess() {
    quint32 servicePid = 0;
    queryServiceRunning(reinterpret_cast<const wchar_t*>(service_host::serviceName().utf16()), &servicePid);
    if (servicePid != 0) {
        HANDLE process = OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE, FALSE, servicePid);
        if (process != nullptr) {
            TerminateProcess(process, 0);
            WaitForSingleObject(process, 2000);
            CloseHandle(process);
        }
    }
    // 提醒（服务）：失败重装会留下已经脱离 SCM 的旧进程，它锁着 Qt6*.dll，
    // 光删服务记录没法让它退出；按进程名再扫一遍。
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) {
        return;
    }
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    if (Process32FirstW(snapshot, &entry)) {
        do {
            if (lstrcmpiW(entry.szExeFile, L"NaiwaWorkbenchBoost.exe") != 0) {
                continue;
            }
            HANDLE process = OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE, FALSE, entry.th32ProcessID);
            if (process == nullptr) {
                continue;
            }
            TerminateProcess(process, 0);
            WaitForSingleObject(process, 2000);
            CloseHandle(process);
        } while (Process32NextW(snapshot, &entry));
    }
    CloseHandle(snapshot);
    Sleep(300);
}

bool waitRunning(int timeoutMs) {
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < timeoutMs) {
        if (queryServiceRunning(reinterpret_cast<const wchar_t*>(service_host::serviceName().utf16()))) {
            return true;
        }
        QThread::msleep(250);
    }
    return false;
}

}  // namespace

namespace deep_client {

QString stateText(const QString& state) {
    if (state == QStringLiteral("running")) {
        return QStringLiteral("运行中");
    }
    if (state == QStringLiteral("stopped")) {
        return QStringLiteral("已停止");
    }
    if (state == QStringLiteral("starting")) {
        return QStringLiteral("启动中");
    }
    if (state == QStringLiteral("stopping")) {
        return QStringLiteral("停止中");
    }
    if (state == QStringLiteral("paused")) {
        return QStringLiteral("已暂停");
    }
    if (state == QStringLiteral("not_installed")) {
        return QStringLiteral("未安装");
    }
    return QStringLiteral("查询失败");
}

ServiceState serviceState() {
    ServiceState result;
    SC_HANDLE scm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
    if (scm == nullptr) {
        result.state = QStringLiteral("unknown");
        result.stateText = stateText(result.state);
        return result;
    }
    SC_HANDLE service = OpenServiceW(
        scm, reinterpret_cast<LPCWSTR>(service_host::serviceName().utf16()),
        SERVICE_QUERY_STATUS);
    if (service == nullptr) {
        const DWORD error = GetLastError();
        CloseServiceHandle(scm);
        if (error == ERROR_SERVICE_DOES_NOT_EXIST) {
            // 提醒（服务）：新服务没装时不打扰用户，旧版加速球在跑就直接复用它。
            quint32 legacyPid = 0;
            if (queryServiceRunning(kLegacyServiceName, &legacyPid)) {
                result.installed = true;
                result.legacy = true;
                result.state = QStringLiteral("running");
                result.stateText = QStringLiteral("运行中（复用旧版）");
                result.pid = legacyPid;
            }
            return result;
        }
        result.installed = true;
        result.state = QStringLiteral("unknown");
        result.stateText = stateText(result.state);
        return result;
    }
    result.installed = true;
    SERVICE_STATUS_PROCESS status{};
    DWORD needed = 0;
    if (QueryServiceStatusEx(service, SC_STATUS_PROCESS_INFO,
                             reinterpret_cast<LPBYTE>(&status), sizeof(status), &needed)) {
        result.state = mapState(status.dwCurrentState);
        result.pid = static_cast<quint32>(status.dwProcessId);
    } else {
        result.state = QStringLiteral("unknown");
    }
    result.stateText = stateText(result.state);
    CloseServiceHandle(service);
    CloseServiceHandle(scm);

    // 提醒（服务）：新服务已安装但停着时，旧版还在跑就先用旧的，别让用户以为深度加速没了。
    if (result.state != QStringLiteral("running")) {
        quint32 legacyPid = 0;
        if (queryServiceRunning(kLegacyServiceName, &legacyPid)) {
            result.legacy = true;
            result.state = QStringLiteral("running");
            result.stateText = QStringLiteral("运行中（复用旧版）");
            result.pid = legacyPid;
        }
    }
    return result;
}

QString serviceImagePath() {
    QString path = queryServiceImage(
        reinterpret_cast<const wchar_t*>(service_host::serviceName().utf16()));
    if (path.isEmpty()) {
        path = queryServiceImage(kLegacyServiceName);
    }
    return path;
}

QString serviceProgramDir() {
    return QStringLiteral("C:/ProgramData/NaiwaWorkbenchBoost/service");
}

QString deployedServiceExe() {
    return serviceProgramDir() + QStringLiteral("/NaiwaWorkbenchBoost.exe");
}

QString expectedServicePath() {
    return QStringLiteral("\"%1\" --service").arg(QDir::toNativeSeparators(deployedServiceExe()));
}

// 备忘：服务只认自己目录，不能指望开发机 PATH。把运行所需 Qt DLL、平台插件
// 和 VC 运行库一起搬过去；windeployqt 以后再打包也不会与这套目录冲突。
bool copyPluginDir(const QString& name, const QStringList& roots, const QString& targetDir,
                   QStringList* copied, QString* message) {
    for (const QString& root : roots) {
        const QDir source(QDir(root).filePath(name));
        if (!source.exists()) {
            continue;
        }
        const QString target = QDir(targetDir).filePath(name);
        if (!QDir().mkpath(target)) {
            if (message != nullptr) {
                *message = QStringLiteral("无法创建插件目录：%1").arg(target);
            }
            return false;
        }
        const QFileInfoList files = source.entryInfoList(QDir::Files);
        for (const QFileInfo& info : files) {
            const QString destination = QDir(target).filePath(info.fileName());
            QFile::remove(destination);
            if (!QFile::copy(info.absoluteFilePath(), destination)) {
                if (message != nullptr) {
                    *message = QStringLiteral("复制插件失败：%1").arg(info.fileName());
                }
                return false;
            }
            if (copied != nullptr) {
                copied->append(name + QLatin1Char('/') + info.fileName());
            }
        }
        return true;
    }
    return true;
}

bool deployServiceFilesTo(const QString& targetDir, QString* message) {
    if (!QDir().mkpath(targetDir)) {
        if (message != nullptr) {
            *message = QStringLiteral("无法创建服务目录：%1").arg(targetDir);
        }
        return false;
    }

    const QString targetExe = QDir(targetDir).filePath(QStringLiteral("NaiwaWorkbenchBoost.exe"));
    const QString sourceExe = currentExecutable();
    if (normalizePath(sourceExe) != normalizePath(targetExe)) {
        QFile::remove(targetExe);
        if (!QFile::copy(sourceExe, targetExe)) {
            if (message != nullptr) {
                *message = QStringLiteral("复制服务程序失败：%1").arg(targetExe);
            }
            return false;
        }
    }

    QStringList searchDirs;
    const QString sourceDir = QFileInfo(sourceExe).absolutePath();
    const QString qtBin = QLibraryInfo::path(QLibraryInfo::BinariesPath);
    for (const QString& dir : {sourceDir, qtBin}) {
        if (!dir.isEmpty() && !searchDirs.contains(dir, Qt::CaseInsensitive)) {
            searchDirs << dir;
        }
    }

    const QStringList required = {
        QStringLiteral("Qt6Core.dll"), QStringLiteral("Qt6Gui.dll"),
        QStringLiteral("Qt6Widgets.dll"), QStringLiteral("Qt6Network.dll"),
        QStringLiteral("Qt6Sql.dll"),
    };

    // 提醒（服务）：只带服务真正会加载的模块；Qt bin 下常有 100+ 个 Qt6*.dll，
    // 全量复制会把服务目录撑到几百 MB。Qt6Concurrent 只是可选依赖，找到才带。
    QStringList qtDlls = required;
    for (const QString& optional : {QStringLiteral("Qt6Concurrent.dll")}) {
        for (const QString& dir : searchDirs) {
            if (QFileInfo::exists(QDir(dir).filePath(optional))) {
                qtDlls << optional;
                break;
            }
        }
    }
    qtDlls.sort(Qt::CaseInsensitive);

    // 清掉上一次部署留下的旧 Qt DLL，避免版本混杂。
    const QFileInfoList stale = QDir(targetDir).entryInfoList({QStringLiteral("Qt6*.dll")}, QDir::Files);
    for (const QFileInfo& info : stale) {
        if (!qtDlls.contains(info.fileName(), Qt::CaseInsensitive)) {
            QFile::remove(info.absoluteFilePath());
        }
    }

    QStringList copiedDlls;
    for (const QString& dll : qtDlls) {
        QString source;
        for (const QString& dir : searchDirs) {
            const QString candidate = QDir(dir).filePath(dll);
            if (QFileInfo::exists(candidate)) {
                source = candidate;
                break;
            }
        }
        if (source.isEmpty()) {
            continue;
        }
        const QString target = QDir(targetDir).filePath(dll);
        if (normalizePath(source) != normalizePath(target)) {
            QFile::remove(target);
            if (!QFile::copy(source, target)) {
                if (message != nullptr) {
                    *message = QStringLiteral("复制 Qt 依赖失败：%1（服务可能仍在运行，先停掉再重试）").arg(dll);
                }
                return false;
            }
        }
        copiedDlls << dll;
    }
    QStringList missing;
    for (const QString& dll : required) {
        if (!QFileInfo::exists(QDir(targetDir).filePath(dll))) {
            missing << dll;
        }
    }
    if (!missing.isEmpty()) {
        if (message != nullptr) {
            *message = QStringLiteral("服务依赖不完整，缺少：%1").arg(missing.join(QStringLiteral("、")));
        }
        return false;
    }

    const QDir qtPlugins(QLibraryInfo::path(QLibraryInfo::PluginsPath));
    const QStringList pluginRoots = {qtPlugins.absolutePath(), sourceDir};
    QStringList copiedPlugins;
    for (const QString& name : {QStringLiteral("platforms"), QStringLiteral("styles"),
                                QStringLiteral("sqldrivers")}) {
        if (!copyPluginDir(name, pluginRoots, targetDir, &copiedPlugins, message)) {
            return false;
        }
    }
    if (!QFileInfo::exists(QDir(targetDir).filePath(QStringLiteral("platforms/qwindows.dll")))) {
        if (message != nullptr) {
            *message = QStringLiteral("服务依赖不完整，缺少 platforms/qwindows.dll");
        }
        return false;
    }

    const QStringList runtimeDlls = {QStringLiteral("vcruntime140.dll"),
                                     QStringLiteral("vcruntime140_1.dll"),
                                     QStringLiteral("msvcp140.dll")};
    for (const QString& dll : runtimeDlls) {
        QString source;
        for (const QString& dir : {sourceDir, qtBin, QStringLiteral("C:/Windows/System32")}) {
            const QString candidate = QDir(dir).filePath(dll);
            if (QFileInfo::exists(candidate)) {
                source = candidate;
                break;
            }
        }
        if (source.isEmpty()) {
            continue;
        }
        const QString target = QDir(targetDir).filePath(dll);
        QFile::remove(target);
        if (!QFile::copy(source, target)) {
            if (message != nullptr) {
                *message = QStringLiteral("复制运行库失败：%1").arg(dll);
            }
            return false;
        }
    }

    if (message != nullptr) {
        *message = QStringLiteral("服务依赖已部署：Qt DLL %1 个，插件 %2 个")
                       .arg(copiedDlls.size())
                       .arg(copiedPlugins.size());
    }
    return true;
}

bool deployServiceFiles(QString* message) {
    return deployServiceFilesTo(serviceProgramDir(), message);
}

bool sameBinaryPath(const QString& left, const QString& right) {
    return !left.trimmed().isEmpty() && normalizePath(left) == normalizePath(right);
}

QJsonObject pipeRequest(const QJsonObject& payload, int timeoutMs, QString* transportError) {
    if (transportError != nullptr) {
        transportError->clear();
    }
    QString name = service_host::pipeName();
    // 提醒（服务）：显式指定管道（自检/诊断）优先级最高，不能再被旧服务抢走；
    // 只有没指定时，才在新服务没跑、旧版在跑的情况下复用旧管道。
    const bool explicitPipe = !qEnvironmentVariable("NAIWA_DEEP_PIPE").trimmed().isEmpty();
    if (!explicitPipe
        && !queryServiceRunning(reinterpret_cast<const wchar_t*>(service_host::serviceName().utf16()))
        && queryServiceRunning(kLegacyServiceName)) {
        name = QString::fromWCharArray(kLegacyPipeName);
    }
    const QByteArray request = QJsonDocument(payload).toJson(QJsonDocument::Compact) + '\n';
    QElapsedTimer timer;
    timer.start();

    HANDLE pipe = INVALID_HANDLE_VALUE;
    while (timer.elapsed() < timeoutMs) {
        const int remaining = qMax(1, timeoutMs - static_cast<int>(timer.elapsed()));
        if (WaitNamedPipeW(reinterpret_cast<LPCWSTR>(name.utf16()), static_cast<DWORD>(remaining))) {
            pipe = CreateFileW(reinterpret_cast<LPCWSTR>(name.utf16()),
                               GENERIC_READ | GENERIC_WRITE, 0, nullptr,
                               OPEN_EXISTING, 0, nullptr);
            if (pipe != INVALID_HANDLE_VALUE) {
                break;
            }
        }
        if (timer.elapsed() >= timeoutMs) {
            break;
        }
        QThread::msleep(120);
    }
    if (pipe == INVALID_HANDLE_VALUE) {
        if (transportError != nullptr) {
            *transportError = QStringLiteral("连不上深度加速服务（管道 %1）").arg(name);
        }
        return QJsonObject();
    }

    if (!writeBytes(pipe, request)) {
        if (transportError != nullptr) {
            *transportError = QStringLiteral("写入服务请求失败：%1").arg(winError(GetLastError()));
        }
        CloseHandle(pipe);
        return QJsonObject();
    }

    QByteArray response;
    while (timer.elapsed() < timeoutMs) {
        DWORD available = 0;
        if (!PeekNamedPipe(pipe, nullptr, 0, nullptr, &available, nullptr)) {
            if (transportError != nullptr) {
                *transportError = QStringLiteral("读取服务响应失败：%1").arg(winError(GetLastError()));
            }
            break;
        }
        if (available > 0) {
            char buffer[4096];
            DWORD read = 0;
            if (!ReadFile(pipe, buffer, sizeof(buffer), &read, nullptr)) {
                if (transportError != nullptr) {
                    *transportError = QStringLiteral("读取服务响应失败：%1").arg(winError(GetLastError()));
                }
                break;
            }
            response.append(buffer, static_cast<int>(read));
            if (response.indexOf('\n') >= 0) {
                break;
            }
        } else {
            QThread::msleep(20);
        }
    }
    CloseHandle(pipe);

    const int newline = response.indexOf('\n');
    if (newline >= 0) {
        response.truncate(newline);
    }
    if (response.trimmed().isEmpty()) {
        if (transportError != nullptr && transportError->isEmpty()) {
            *transportError = QStringLiteral("等待服务响应超时（%1 ms）").arg(timeoutMs);
        }
        return QJsonObject();
    }
    const QJsonObject object = parseObject(response);
    if (object.isEmpty() && transportError != nullptr && transportError->isEmpty()) {
        *transportError = QStringLiteral("服务响应不是合法 JSON");
    }
    return object;
}

QJsonObject ping(int timeoutMs) {
    QJsonObject request;
    request.insert(QStringLiteral("cmd"), QStringLiteral("ping"));
    return pipeRequest(request, timeoutMs);
}

bool serviceAvailable(QString* note) {
    const ServiceState state = serviceState();
    if (state.state != QStringLiteral("running")) {
        if (note != nullptr) {
            *note = state.installed
                ? QStringLiteral("深度加速服务未运行（%1），这次走普通加速").arg(state.stateText)
                : QStringLiteral("深度加速服务未安装，这次走普通加速");
        }
        return false;
    }
    const QJsonObject pong = ping(1500);
    if (!pong.value(QStringLiteral("ok")).toBool()) {
        if (note != nullptr) {
            *note = QStringLiteral("深度加速服务在运行，但没有响应，这次走普通加速");
        }
        return false;
    }
    if (note != nullptr) {
        note->clear();
    }
    return true;
}

QJsonObject stats(int timeoutMs) {
    QJsonObject request;
    request.insert(QStringLiteral("cmd"), QStringLiteral("stats"));
    return pipeRequest(request, timeoutMs);
}

QJsonObject deepBoost(const QString& strength, int timeoutMs, QString* transportError) {
    QJsonObject request;
    request.insert(QStringLiteral("cmd"), QStringLiteral("deep_boost"));
    request.insert(QStringLiteral("strength"), strength);
    return pipeRequest(request, timeoutMs, transportError);
}

ServiceDiagnosis diagnose() {
    ServiceDiagnosis result;
    const ServiceState state = serviceState();
    result.installed = state.installed;
    result.legacy = state.legacy;
    result.running = state.state == QStringLiteral("running");
    result.state = state.state;
    result.stateText = state.stateText;
    result.imagePath = serviceImagePath();
    result.expectedPath = expectedServicePath();
    result.pathOk = sameBinaryPath(result.imagePath, result.expectedPath);

    const QJsonObject pong = result.running ? ping(1500) : QJsonObject();
    const bool responded = pong.value(QStringLiteral("ok")).toBool();

    if (result.legacy) {
        // 提醒（服务）：旧服务路径本来就不会等于新安装路径；能跑、能应答就算可用。
        result.pathOk = true;
        result.healthy = result.running && responded;
        result.needsRepair = false;
        result.reason = result.healthy
            ? QStringLiteral("正在复用旧版加速球服务（无需安装，深度加速可用）")
            : QStringLiteral("旧版加速球服务在运行，但没有响应");
        return result;
    }

    result.healthy = result.installed && result.running && result.pathOk && responded;
    result.needsRepair = result.installed && !result.healthy;

    if (!result.installed) {
        result.reason = QStringLiteral("深度加速服务未安装（双击是普通加速）");
    } else if (!result.running) {
        result.reason = QStringLiteral("服务已安装，但%1").arg(result.stateText);
    } else if (!result.pathOk) {
        result.reason = QStringLiteral("服务还指向旧位置（换过安装目录或旧版本残留）");
    } else if (!responded) {
        result.reason = QStringLiteral("服务在运行，但没有响应（可能卡住了）");
    } else {
        result.reason = QStringLiteral("深度加速服务运行正常");
    }
    return result;
}

bool tryStartService(QString* message) {
    const ServiceState state = serviceState();
    if (!state.installed) {
        if (message != nullptr) {
            *message = QStringLiteral("深度加速服务未安装");
        }
        return false;
    }
    SC_HANDLE scm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
    if (scm == nullptr) {
        if (message != nullptr) {
            *message = QStringLiteral("打开服务管理器失败：%1").arg(winError(GetLastError()));
        }
        return false;
    }
    SC_HANDLE service = OpenServiceW(
        scm, reinterpret_cast<LPCWSTR>(service_host::serviceName().utf16()),
        SERVICE_START | SERVICE_QUERY_STATUS);
    if (service == nullptr) {
        if (message != nullptr) {
            *message = QStringLiteral("打开服务失败：%1").arg(winError(GetLastError()));
        }
        CloseServiceHandle(scm);
        return false;
    }
    const BOOL started = StartServiceW(service, 0, nullptr);
    const DWORD error = GetLastError();
    CloseServiceHandle(service);
    CloseServiceHandle(scm);
    if (!started && error != ERROR_SERVICE_ALREADY_RUNNING) {
        if (message != nullptr) {
            *message = error == ERROR_ACCESS_DENIED
                ? QStringLiteral("启动服务需要管理员权限")
                : QStringLiteral("启动服务失败：%1").arg(winError(error));
        }
        return false;
    }
    if (waitRunning(6000)) {
        if (message != nullptr) {
            message->clear();
        }
        return true;
    }
    if (message != nullptr) {
        *message = QStringLiteral("服务没有在 6 秒内进入运行状态，建议移除后重装");
    }
    return false;
}

bool installService(QString* message) {
    if (!isElevated()) {
        if (message != nullptr) {
            *message = QStringLiteral("需要管理员权限才能安装系统服务");
        }
        return false;
    }
    SC_HANDLE scm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CREATE_SERVICE | SC_MANAGER_CONNECT);
    if (scm == nullptr) {
        if (message != nullptr) {
            *message = QStringLiteral("打开服务管理器失败：%1").arg(winError(GetLastError()));
        }
        return false;
    }
    SC_HANDLE existing = OpenServiceW(
        scm, reinterpret_cast<LPCWSTR>(service_host::serviceName().utf16()), SERVICE_ALL_ACCESS);
    if (existing != nullptr) {
        SERVICE_STATUS status{};
        ControlService(existing, SERVICE_CONTROL_STOP, &status);
        // 提醒（服务）：先按 pid 结束旧进程，再删服务；反过来的话服务记录没了，
        // killServiceProcess() 查不到 pid，旧进程继续锁着 Qt DLL，部署必失败。
        killServiceProcess();
        DeleteService(existing);
        CloseServiceHandle(existing);
        waitForDeletion(scm, service_host::serviceName());
    }

    if (!deployServiceFiles(message)) {
        CloseServiceHandle(scm);
        return false;
    }

    const QString image = expectedServicePath();
    SC_HANDLE service = nullptr;
    DWORD lastError = 0;
    for (int attempt = 0; attempt < 6; ++attempt) {
        service = CreateServiceW(
            scm,
            reinterpret_cast<LPCWSTR>(service_host::serviceName().utf16()),
            reinterpret_cast<LPCWSTR>(service_host::serviceDisplayName().utf16()),
            SERVICE_ALL_ACCESS, SERVICE_WIN32_OWN_PROCESS, SERVICE_AUTO_START,
            SERVICE_ERROR_NORMAL, reinterpret_cast<LPCWSTR>(image.utf16()),
            nullptr, nullptr, nullptr, nullptr, nullptr);
        if (service != nullptr) {
            break;
        }
        lastError = GetLastError();
        if (lastError != ERROR_SERVICE_MARKED_FOR_DELETE) {
            break;
        }
        Sleep(1000);
    }
    if (service == nullptr) {
        if (message != nullptr) {
            *message = QStringLiteral("创建服务失败：%1").arg(winError(lastError));
        }
        CloseServiceHandle(scm);
        return false;
    }

    ChangeServiceConfigW(service, SERVICE_NO_CHANGE, SERVICE_AUTO_START, SERVICE_NO_CHANGE,
                         nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr);
    SERVICE_DESCRIPTIONW description{};
    description.lpDescription = const_cast<LPWSTR>(
        reinterpret_cast<LPCWSTR>(service_host::serviceDescription().utf16()));
    ChangeServiceConfig2W(service, SERVICE_CONFIG_DESCRIPTION, &description);

    const BOOL started = StartServiceW(service, 0, nullptr);
    lastError = GetLastError();
    CloseServiceHandle(service);
    CloseServiceHandle(scm);
    if (!started && lastError != ERROR_SERVICE_ALREADY_RUNNING) {
        if (message != nullptr) {
            *message = QStringLiteral("服务已安装但启动失败：%1").arg(winError(lastError));
        }
        return false;
    }
    if (!waitRunning(8000)) {
        if (message != nullptr) {
            *message = QStringLiteral("服务已安装，但没有在 8 秒内运行");
        }
        return false;
    }
    if (message != nullptr) {
        *message = QStringLiteral("深度加速服务已安装并启动");
    }
    return true;
}

bool uninstallService(QString* message) {
    SC_HANDLE scm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
    if (scm == nullptr) {
        if (message != nullptr) {
            *message = QStringLiteral("打开服务管理器失败：%1").arg(winError(GetLastError()));
        }
        return false;
    }
    SC_HANDLE service = OpenServiceW(
        scm, reinterpret_cast<LPCWSTR>(service_host::serviceName().utf16()),
        SERVICE_ALL_ACCESS);
    if (service == nullptr) {
        const DWORD error = GetLastError();
        CloseServiceHandle(scm);
        if (error == ERROR_SERVICE_DOES_NOT_EXIST) {
            if (message != nullptr) {
                *message = QStringLiteral("服务本来就没安装");
            }
            return true;
        }
        if (message != nullptr) {
            *message = QStringLiteral("打开服务失败：%1").arg(winError(error));
        }
        return false;
    }
    SERVICE_STATUS status{};
    ControlService(service, SERVICE_CONTROL_STOP, &status);
    killServiceProcess();
    Sleep(300);
    const BOOL deleted = DeleteService(service);
    const DWORD error = GetLastError();
    CloseServiceHandle(service);
    CloseServiceHandle(scm);
    if (!deleted && error != ERROR_SERVICE_MARKED_FOR_DELETE) {
        if (message != nullptr) {
            *message = QStringLiteral("删除服务失败：%1").arg(winError(error));
        }
        return false;
    }
    if (message != nullptr) {
        *message = QStringLiteral("深度加速服务已移除");
    }
    return true;
}

bool installWithUac(QString* message) {
    if (isElevated()) {
        return installService(message);
    }
    const QString result = resultFile();
    QFile::remove(result);
    const QString exe = currentExecutable();
    const QString directory = QFileInfo(exe).absolutePath();
    const HINSTANCE instance = ShellExecuteW(
        nullptr, L"runas", reinterpret_cast<LPCWSTR>(exe.utf16()), L"--install-service",
        reinterpret_cast<LPCWSTR>(directory.utf16()), SW_SHOWNORMAL);
    if (reinterpret_cast<qintptr>(instance) <= 32) {
        const qintptr code = reinterpret_cast<qintptr>(instance);
        if (message != nullptr) {
            *message = code == 1223
                ? QStringLiteral("已取消管理员授权")
                : QStringLiteral("无法启动管理员授权：%1").arg(code);
        }
        return false;
    }
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < 60000) {
        const QJsonObject object = readResult();
        if (!object.isEmpty() && object.contains(QStringLiteral("ok"))) {
            if (message != nullptr) {
                *message = object.value(QStringLiteral("message")).toString();
            }
            return object.value(QStringLiteral("ok")).toBool();
        }
        if (serviceState().state == QStringLiteral("running")) {
            if (message != nullptr) {
                *message = QStringLiteral("深度加速服务已安装并启动");
            }
            return true;
        }
        QThread::msleep(500);
    }
    if (message != nullptr) {
        *message = QStringLiteral("等待管理员授权超时（60 秒）");
    }
    return false;
}

bool uninstallWithUac(QString* message) {
    if (isElevated()) {
        return uninstallService(message);
    }
    const QString result = resultFile();
    QFile::remove(result);
    const QString exe = currentExecutable();
    const QString directory = QFileInfo(exe).absolutePath();
    const HINSTANCE instance = ShellExecuteW(
        nullptr, L"runas", reinterpret_cast<LPCWSTR>(exe.utf16()), L"--uninstall-service",
        reinterpret_cast<LPCWSTR>(directory.utf16()), SW_SHOWNORMAL);
    if (reinterpret_cast<qintptr>(instance) <= 32) {
        const qintptr code = reinterpret_cast<qintptr>(instance);
        if (message != nullptr) {
            *message = code == 1223
                ? QStringLiteral("已取消管理员授权")
                : QStringLiteral("无法启动管理员授权：%1").arg(code);
        }
        return false;
    }
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < 60000) {
        const QJsonObject object = readResult();
        if (!object.isEmpty() && object.contains(QStringLiteral("ok"))) {
            if (message != nullptr) {
                *message = object.value(QStringLiteral("message")).toString();
            }
            return object.value(QStringLiteral("ok")).toBool();
        }
        if (!serviceState().installed) {
            if (message != nullptr) {
                *message = QStringLiteral("深度加速服务已移除");
            }
            return true;
        }
        QThread::msleep(500);
    }
    if (message != nullptr) {
        *message = QStringLiteral("等待管理员授权超时（60 秒）");
    }
    return false;
}

QString resultFilePath() {
    return resultFile();
}

QJsonObject readResult() {
    QFile file(resultFile());
    if (!file.exists() || !file.open(QIODevice::ReadOnly)) {
        return QJsonObject();
    }
    return parseObject(file.readAll());
}

bool writeResult(bool ok, const QString& message) {
    if (paths::ensureDirs().isEmpty()) {
        return false;
    }
    QJsonObject object;
    object.insert(QStringLiteral("ok"), ok);
    object.insert(QStringLiteral("message"), message);
    object.insert(QStringLiteral("ts"), QDateTime::currentDateTime().toString(Qt::ISODate));
    QSaveFile file(resultFile());
    if (!file.open(QIODevice::WriteOnly)) {
        return false;
    }
    file.write(QJsonDocument(object).toJson(QJsonDocument::Indented));
    return file.commit();
}

QJsonObject runAndReport(const QString& action) {
    QString message;
    bool ok = false;
    if (action == QStringLiteral("install")) {
        ok = installWithUac(&message);
    } else if (action == QStringLiteral("uninstall")) {
        ok = uninstallWithUac(&message);
    } else {
        message = QStringLiteral("未知操作：%1").arg(action);
    }
    writeResult(ok, message);
    QJsonObject object;
    object.insert(QStringLiteral("ok"), ok);
    object.insert(QStringLiteral("message"), message);
    return object;
}

}  // namespace deep_client
