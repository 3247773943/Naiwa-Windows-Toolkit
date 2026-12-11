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
#include <QSaveFile>
#include <QThread>

#include <windows.h>
#include <shellapi.h>
#include <winsvc.h>

#include <vector>

namespace {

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
    const deep_client::ServiceState state = deep_client::serviceState();
    if (!state.installed || state.pid == 0) {
        return;
    }
    HANDLE process = OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE, FALSE, state.pid);
    if (process == nullptr) {
        return;
    }
    TerminateProcess(process, 0);
    WaitForSingleObject(process, 2000);
    CloseHandle(process);
    Sleep(300);
}

bool waitRunning(int timeoutMs) {
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < timeoutMs) {
        const deep_client::ServiceState state = deep_client::serviceState();
        if (state.state == QStringLiteral("running")) {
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
    return result;
}

QString serviceImagePath() {
    SC_HANDLE scm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
    if (scm == nullptr) {
        return QString();
    }
    SC_HANDLE service = OpenServiceW(
        scm, reinterpret_cast<LPCWSTR>(service_host::serviceName().utf16()),
        SERVICE_QUERY_CONFIG);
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

QString expectedServicePath() {
    return QStringLiteral("\"%1\" --service").arg(QDir::toNativeSeparators(currentExecutable()));
}

bool sameBinaryPath(const QString& left, const QString& right) {
    return !left.trimmed().isEmpty() && normalizePath(left) == normalizePath(right);
}

QJsonObject pipeRequest(const QJsonObject& payload, int timeoutMs, QString* transportError) {
    if (transportError != nullptr) {
        transportError->clear();
    }
    const QString name = service_host::pipeName();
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
    result.running = state.state == QStringLiteral("running");
    result.state = state.state;
    result.stateText = state.stateText;
    result.imagePath = serviceImagePath();
    result.expectedPath = expectedServicePath();
    result.pathOk = sameBinaryPath(result.imagePath, result.expectedPath);

    const QJsonObject pong = result.running ? ping(1500) : QJsonObject();
    const bool responded = pong.value(QStringLiteral("ok")).toBool();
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
        DeleteService(existing);
        CloseServiceHandle(existing);
        waitForDeletion(scm, service_host::serviceName());
        killServiceProcess();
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
    if (!paths::ensureDirs()) {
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
