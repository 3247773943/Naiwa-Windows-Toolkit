// 备忘：管道里一行一个 JSON，客户端写请求后必须读走响应再断开，否则偶发 BROKEN_PIPE。
// 提醒（Qt）：QJsonDocument 足够用；不要为了这点协议去引第三方 JSON 库。
#include "core/service_host.h"

#include "core/deep_boost.h"
#include "core/meminfo.h"
#include "core/version.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMutex>
#include <QMutexLocker>

#include <windows.h>
#include <sddl.h>

#include <thread>

#ifndef PIPE_REJECT_REMOTE_CLIENTS
#define PIPE_REJECT_REMOTE_CLIENTS 0x00000008
#endif

namespace {

SERVICE_STATUS_HANDLE g_statusHandle = nullptr;
SERVICE_STATUS g_status{};
HANDLE g_stopEvent = nullptr;
std::atomic_bool g_stop{false};
std::atomic<void*> g_currentPipe{nullptr};

void reportStatus(DWORD state, DWORD waitHint = 0) {
    if (g_statusHandle == nullptr) {
        return;
    }
    g_status.dwServiceType = SERVICE_WIN32_OWN_PROCESS;
    g_status.dwCurrentState = state;
    g_status.dwWin32ExitCode = NO_ERROR;
    g_status.dwServiceSpecificExitCode = 0;
    g_status.dwCheckPoint = 0;
    g_status.dwWaitHint = waitHint;
    g_status.dwControlsAccepted =
        (state == SERVICE_RUNNING) ? (SERVICE_ACCEPT_STOP | SERVICE_ACCEPT_SHUTDOWN) : 0;
    SetServiceStatus(g_statusHandle, &g_status);
}

QJsonObject makeError(const QString& message) {
    QJsonObject object;
    object.insert(QStringLiteral("ok"), false);
    object.insert(QStringLiteral("error"), message);
    return object;
}

QJsonObject dispatch(const QJsonObject& request) {
    const QString cmd = request.value(QStringLiteral("cmd")).toString();
    if (cmd == QStringLiteral("ping")) {
        QJsonObject object;
        object.insert(QStringLiteral("ok"), true);
        object.insert(QStringLiteral("service"), service_host::serviceName());
        object.insert(QStringLiteral("version"), QString::fromLatin1(app::VERSION));
        object.insert(QStringLiteral("elevated"), deep_boost::isElevated());
        object.insert(QStringLiteral("pid"), static_cast<int>(GetCurrentProcessId()));
        return object;
    }
    if (cmd == QStringLiteral("stats")) {
        const MemInfo mem = sampleMem();
        if (!mem.valid) {
            return makeError(QStringLiteral("内存采样失败"));
        }
        QJsonObject object;
        object.insert(QStringLiteral("ok"), true);
        object.insert(QStringLiteral("avail_mb"), static_cast<qint64>(mem.availMB));
        object.insert(QStringLiteral("percent"), mem.percent);
        const int cache = deep_boost::systemCacheMB();
        object.insert(QStringLiteral("cache_mb"),
                      cache < 0 ? QJsonValue(QJsonValue::Null) : QJsonValue(cache));
        object.insert(QStringLiteral("elevated"), deep_boost::isElevated());
        return object;
    }
    if (cmd == QStringLiteral("deep_boost")) {
        const QString strength = request.value(QStringLiteral("strength")).toString();
        const DeepBoostResult result = deep_boost::deepBoost(strength);
        QJsonObject object;
        object.insert(QStringLiteral("ok"), result.ok());
        object.insert(QStringLiteral("result"), result.toJson());
        return object;
    }
    return makeError(QStringLiteral("未知命令：%1").arg(cmd.isEmpty() ? QStringLiteral("(空)") : cmd));
}

QString readRequest(HANDLE pipe, bool* ok) {
    *ok = false;
    QByteArray data;
    char buffer[4096];
    while (data.size() < 65536) {
        DWORD read = 0;
        if (!ReadFile(pipe, buffer, sizeof(buffer), &read, nullptr)) {
            return QString();
        }
        if (read == 0) {
            break;
        }
        data.append(buffer, static_cast<int>(read));
        const int newline = data.indexOf('\n');
        if (newline >= 0) {
            data.truncate(newline);
            break;
        }
    }
    *ok = !data.isEmpty();
    return QString::fromUtf8(data);
}

bool writeAll(HANDLE pipe, const QByteArray& bytes) {
    qint64 offset = 0;
    while (offset < bytes.size()) {
        DWORD written = 0;
        const DWORD chunk = static_cast<DWORD>(qMin<qint64>(bytes.size() - offset, 32768));
        if (!WriteFile(pipe, bytes.constData() + offset, chunk, &written, nullptr) || written == 0) {
            return false;
        }
        offset += written;
    }
    FlushFileBuffers(pipe);
    return true;
}

void serveOne(HANDLE pipe) {
    bool ok = false;
    const QString text = readRequest(pipe, &ok);
    QJsonObject response;
    if (!ok) {
        response = makeError(QStringLiteral("请求为空"));
    } else {
        QJsonParseError error{};
        const QJsonDocument document = QJsonDocument::fromJson(text.toUtf8(), &error);
        if (error.error != QJsonParseError::NoError || !document.isObject()) {
            response = makeError(QStringLiteral("请求不是合法 JSON：%1").arg(error.errorString()));
        } else {
            response = dispatch(document.object());
        }
    }
    const QByteArray payload = QJsonDocument(response).toJson(QJsonDocument::Compact) + '\n';
    writeAll(pipe, payload);
    DisconnectNamedPipe(pipe);
}

DWORD WINAPI handlerEx(DWORD control, DWORD, void*, void*) {
    if (control == SERVICE_CONTROL_STOP || control == SERVICE_CONTROL_SHUTDOWN) {
        service_host::logLine(QStringLiteral("收到停止请求（control=%1）").arg(control));
        reportStatus(SERVICE_STOP_PENDING, 3000);
        g_stop.store(true);
        service_host::wakePipe();
        if (g_stopEvent != nullptr) {
            SetEvent(g_stopEvent);
        }
        return NO_ERROR;
    }
    if (control == SERVICE_CONTROL_INTERROGATE) {
        reportStatus(g_status.dwCurrentState);
    }
    return NO_ERROR;
}

void WINAPI serviceMain(DWORD, LPWSTR*) {
    g_statusHandle = RegisterServiceCtrlHandlerExW(
        reinterpret_cast<LPCWSTR>(service_host::serviceName().utf16()), handlerEx, nullptr);
    if (g_statusHandle == nullptr) {
        service_host::logLine(QStringLiteral("RegisterServiceCtrlHandlerExW 失败：%1").arg(GetLastError()));
        return;
    }
    reportStatus(SERVICE_START_PENDING, 3000);
    g_stopEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    g_stop.store(false);
    service_host::logLine(QStringLiteral("服务进程启动"));
    reportStatus(SERVICE_RUNNING);

    std::thread pipeThread([]() { service_host::runPipeLoop(&g_stop); });
    WaitForSingleObject(g_stopEvent, INFINITE);
    g_stop.store(true);
    service_host::wakePipe();
    if (pipeThread.joinable()) {
        pipeThread.join();
    }
    service_host::logLine(QStringLiteral("服务进程退出"));
    reportStatus(SERVICE_STOPPED);
}

}  // namespace

namespace service_host {

QString serviceName() {
    return QStringLiteral("NaiwaWorkbenchBoost");
}

QString serviceDisplayName() {
    return QStringLiteral("奶娃工作台深度加速服务");
}

QString serviceDescription() {
    return QStringLiteral("奶娃工作台的深度内存清理服务（清待机列表/已修改页/系统工作集），只在本机命名管道上响应。");
}

QString pipeName() {
    const QString fromEnv = qEnvironmentVariable("NAIWA_DEEP_PIPE");
    if (!fromEnv.trimmed().isEmpty()) {
        return fromEnv;
    }
    return QStringLiteral("\\\\.\\pipe\\NaiwaWorkbenchBoost");
}

QString logFilePath() {
    return QStringLiteral("C:/ProgramData/NaiwaWorkbenchBoost/service.log");
}

void logLine(const QString& message) {
    static QMutex mutex;
    QMutexLocker locker(&mutex);
    const QFileInfo info(logFilePath());
    if (!QDir().mkpath(info.absolutePath())) {
        return;
    }
    if (info.exists() && info.size() > 1024 * 1024) {
        const QString backup = info.absoluteFilePath() + QStringLiteral(".1");
        QFile::remove(backup);
        QFile::rename(info.absoluteFilePath(), backup);
    }
    QFile file(info.absoluteFilePath());
    if (!file.open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::Text)) {
        return;
    }
    const QString line = QStringLiteral("%1 [pid=%2] %3\n")
        .arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss")))
        .arg(GetCurrentProcessId())
        .arg(message);
    file.write(line.toUtf8());
    file.flush();
}

void runAsService() {
    SERVICE_TABLE_ENTRYW table[] = {
        {const_cast<LPWSTR>(reinterpret_cast<LPCWSTR>(serviceName().utf16())), serviceMain},
        {nullptr, nullptr},
    };
    if (!StartServiceCtrlDispatcherW(table)) {
        const DWORD error = GetLastError();
        logLine(QStringLiteral("StartServiceCtrlDispatcherW 失败：%1（不是由 SCM 启动）").arg(error));
    }
}

int runPipeLoop(std::atomic_bool* stop, const QString& name) {
    std::atomic_bool localStop{false};
    std::atomic_bool* stopFlag = stop != nullptr ? stop : &localStop;
    const QString actualName = name.trimmed().isEmpty() ? pipeName() : name;

    PSECURITY_DESCRIPTOR descriptor = nullptr;
    const wchar_t* sddl = L"D:(A;;GA;;;SY)(A;;GA;;;BA)(A;;GA;;;AU)";
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(
            sddl, SDDL_REVISION_1, &descriptor, nullptr)) {
        logLine(QStringLiteral("安全描述符创建失败：%1").arg(GetLastError()));
        return 1;
    }
    SECURITY_ATTRIBUTES attributes{};
    attributes.nLength = sizeof(attributes);
    attributes.lpSecurityDescriptor = descriptor;
    attributes.bInheritHandle = FALSE;

    logLine(QStringLiteral("管道开始监听：%1").arg(actualName));
    while (!stopFlag->load()) {
        HANDLE pipe = CreateNamedPipeW(
            reinterpret_cast<LPCWSTR>(actualName.utf16()),
            PIPE_ACCESS_DUPLEX,
            PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS,
            PIPE_UNLIMITED_INSTANCES, 65536, 65536, 0, &attributes);
        if (pipe == INVALID_HANDLE_VALUE) {
            logLine(QStringLiteral("CreateNamedPipeW 失败：%1").arg(GetLastError()));
            Sleep(200);
            continue;
        }
        g_currentPipe.store(pipe);
        const BOOL connected = ConnectNamedPipe(pipe, nullptr);
        if (!connected && GetLastError() != ERROR_PIPE_CONNECTED) {
            const DWORD error = GetLastError();
            g_currentPipe.store(nullptr);
            CloseHandle(pipe);
            if (!stopFlag->load() && error != ERROR_OPERATION_ABORTED) {
                logLine(QStringLiteral("ConnectNamedPipe 失败：%1").arg(error));
            }
            Sleep(100);
            continue;
        }
        serveOne(pipe);
        g_currentPipe.store(nullptr);
        CloseHandle(pipe);
    }
    LocalFree(descriptor);
    logLine(QStringLiteral("管道停止监听"));
    return 0;
}

void wakePipe(const QString& name) {
    const QString actualName = name.trimmed().isEmpty() ? pipeName() : name;
    HANDLE pipe = CreateFileW(
        reinterpret_cast<LPCWSTR>(actualName.utf16()),
        GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    if (pipe != INVALID_HANDLE_VALUE) {
        CloseHandle(pipe);
    }
}

}  // namespace service_host
