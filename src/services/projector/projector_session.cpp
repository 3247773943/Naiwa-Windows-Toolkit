#include "services/projector/projector_session.h"

#include "core/projector_paths.h"
#include "services/projector/adb_client.h"
#include "services/projector/scrcpy_engine.h"
#include "services/projector/window_host.h"

#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QProcessEnvironment>
#include <QRegularExpression>
#include <QTimer>
#include <QtConcurrent>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

namespace projector {

ProjectorSession::ProjectorSession(QObject* parent)
    : QObject(parent)
    , m_process(new QProcess(this))
    , m_connectTimer(new QTimer(this))
    , m_windowTimer(new QTimer(this))
    , m_statsTimer(new QTimer(this))
    , m_watchTimer(new QTimer(this)) {
    m_connectTimer->setSingleShot(true);
    m_connectTimer->setInterval(1500);
    connect(m_connectTimer, &QTimer::timeout, this, [this] {
        if (m_state == SessionState::Connecting && running()) {
            setState(SessionState::Connected, QStringLiteral("已连接，画面正在传过来。"));
            startStats();
        }
    });

    m_windowTimer->setSingleShot(true);
    m_windowTimer->setInterval(300);
    connect(m_windowTimer, &QTimer::timeout, this, &ProjectorSession::searchWindow);

    m_statsTimer->setInterval(1000);
    connect(m_statsTimer, &QTimer::timeout, this, &ProjectorSession::sampleTraffic);

    // 用户直接叉掉独立投屏窗口时，scrcpy 可能以崩溃码退出；窗口消失了就当正常收尾。
    m_watchTimer->setInterval(500);
    connect(m_watchTimer, &QTimer::timeout, this, &ProjectorSession::watchWindow);

    m_process->setProcessChannelMode(QProcess::SeparateChannels);
    connect(m_process, &QProcess::readyReadStandardOutput, this, &ProjectorSession::onStdout);
    connect(m_process, &QProcess::readyReadStandardError, this, &ProjectorSession::onStderr);
    connect(m_process, &QProcess::finished, this, &ProjectorSession::onFinished);
    connect(m_process, &QProcess::errorOccurred, this, &ProjectorSession::onProcessError);
}

ProjectorSession::~ProjectorSession() {
    m_stopping = true;
    m_statsTimer->stop();
    m_windowTimer->stop();
    m_connectTimer->stop();
    m_watchTimer->stop();
    if (m_process != nullptr && m_process->state() != QProcess::NotRunning) {
        m_process->terminate();
        m_process->waitForFinished(1200);
        if (m_process->state() != QProcess::NotRunning) {
            m_process->kill();
            m_process->waitForFinished(800);
        }
    }
    closeJob();
}

bool ProjectorSession::running() const {
    return m_process != nullptr && m_process->state() != QProcess::NotRunning;
}

void ProjectorSession::setState(SessionState state, const QString& message) {
    if (m_state == state && message.isEmpty()) return;
    m_state = state;
    emit stateChanged(state, message);
}

bool ProjectorSession::start(const Device& device, const Params& params, QString* error) {
    if (m_state == SessionState::Connecting) {
        if (error) *error = QStringLiteral("正在连接，请稍等。");
        return false;
    }
    QString toolError;
    if (!projector_paths::toolsReady(&toolError)) {
        if (error) *error = toolError;
        return false;
    }
    if (device.serial.isEmpty()) {
        if (error) *error = QStringLiteral("请先选择一台设备。");
        return false;
    }
    if (running()) stop();

    m_device = device;
    m_params = params;
    m_serial = device.serial;
    m_stderrBuffer.clear();
    m_stdoutBuffer.clear();
    m_lastFps = 0.0;
    m_lastVideoSize = QSize();
    m_baseBytes = -1;
    m_lastBytes = -1;
    m_lastSampleMs = 0;
    m_statsBusy = false;
    m_windowAttempts = 0;
    m_stopping = false;
    m_recordPath = params.recordPath;
    m_recordingReported = m_recordPath.isEmpty();
    if (!m_recordPath.isEmpty()) {
        const QFileInfo recordInfo(m_recordPath);
        QDir recordDir = recordInfo.absoluteDir();
        if (!recordDir.exists() && !recordDir.mkpath(QStringLiteral("."))) {
            projector_paths::appendLog(QStringLiteral("录像目录创建失败 %1").arg(recordDir.absolutePath()));
        }
    }
    m_windowHandle = 0;
    m_windowGone = false;
    m_watchTimer->stop();
    m_windowTitle = ScrcpyEngine::titleForDevice(device);

    const QString scrcpy = projector_paths::scrcpyPath();
    const QStringList args = ScrcpyEngine::buildArgs(device.serial, params, m_windowTitle, scrcpy);
    const QString scrcpyDir = projector_paths::scrcpyDir();
    const QString adb = projector_paths::adbPath();

    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert(QStringLiteral("ADB"), adb);
    env.insert(QStringLiteral("PATH"), scrcpyDir + QLatin1Char(';') +
                                          QFileInfo(adb).absolutePath() + QLatin1Char(';') +
                                          env.value(QStringLiteral("PATH")));
    m_process->setProcessEnvironment(env);
    m_process->setWorkingDirectory(scrcpyDir);
    m_process->setProgram(scrcpy);
    m_process->setArguments(args.mid(1));
#ifdef Q_OS_WIN
    m_process->setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments* data) {
        data->flags |= CREATE_NO_WINDOW;
    });
#endif

    setState(SessionState::Connecting, QStringLiteral("正在启动 scrcpy…"));
    m_ignoreStartError = true;
    m_process->start();
    if (!m_process->waitForStarted(5000)) {
        m_ignoreStartError = false;
        const QString detail = m_process->errorString();
        setState(SessionState::Error, QStringLiteral("投屏启动失败：%1").arg(detail));
        emit errorOccurred(QStringLiteral("投屏启动失败：%1").arg(detail));
        return false;
    }
    m_ignoreStartError = false;
    projector_paths::appendLog(QStringLiteral("启动投屏 %1 fps=%2 bitrate=%3 max=%4 audio=%5 mode=%6")
                                   .arg(device.serial)
                                   .arg(params.fps)
                                   .arg(params.bitrate)
                                   .arg(params.maxSize)
                                   .arg(audioModeKey(params.audio), params.windowMode));

#ifdef Q_OS_WIN
    closeJob();
    m_job = CreateJobObjectW(nullptr, nullptr);
    if (m_job != nullptr) {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION info = {};
        info.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SetInformationJobObject(static_cast<HANDLE>(m_job), JobObjectExtendedLimitInformation, &info, sizeof(info));
        AssignProcessToJobObject(static_cast<HANDLE>(m_job),
                                 reinterpret_cast<HANDLE>(static_cast<quintptr>(m_process->processId())));
    }
#endif

    m_connectTimer->start();
    m_windowTimer->start();
    return true;
}

void ProjectorSession::onStarted() {
    if (m_state == SessionState::Connecting) m_connectTimer->start();
}

void ProjectorSession::onFinished(int exitCode, QProcess::ExitStatus status) {
    if (m_stopping) return;
    m_statsTimer->stop();
    m_windowTimer->stop();
    m_connectTimer->stop();
    m_watchTimer->stop();
    closeJob();
    const bool windowGone = m_windowGone ||
        (m_windowHandle != 0 && !WindowHost::valid(m_windowHandle));
    const QString raw = QString::fromUtf8(m_stderrBuffer).trimmed();
    if (windowGone) {
        finishRecording();
        m_windowHandle = 0;
        m_windowGone = false;
        m_serial.clear();
        setState(SessionState::Disconnected, QStringLiteral("投屏窗口已关闭。"));
        return;
    }
    if (status == QProcess::CrashExit) {
        const QString message = friendlyError(exitCode, raw);
        setState(SessionState::Error, message);
        emit errorOccurred(message);
    } else if (exitCode == 0) {
        setState(SessionState::Disconnected, QStringLiteral("投屏已结束。"));
    } else {
        const QString message = friendlyError(exitCode, raw);
        setState(SessionState::Error, message);
        emit errorOccurred(message);
    }
    finishRecording();
    m_windowHandle = 0;
    m_windowGone = false;
    m_serial.clear();
}

void ProjectorSession::onProcessError(QProcess::ProcessError error) {
    if (m_ignoreStartError) return;
    if (error == QProcess::FailedToStart) {
        const QString message = QStringLiteral("投屏启动失败：找不到 scrcpy 或它缺少运行库。");
        setState(SessionState::Error, message);
        emit errorOccurred(message);
    }
}

void ProjectorSession::onStdout() {
    m_stdoutBuffer += m_process->readAllStandardOutput();
    if (m_stdoutBuffer.size() > 64 * 1024) m_stdoutBuffer = m_stdoutBuffer.right(32 * 1024);
    const QString text = QString::fromUtf8(m_stdoutBuffer);
    static const QRegularExpression fpsRe(QStringLiteral("(\\d+(?:\\.\\d+)?)\\s*fps"),
                                          QRegularExpression::CaseInsensitiveOption);
    QRegularExpressionMatchIterator it = fpsRe.globalMatch(text);
    while (it.hasNext()) {
        const QRegularExpressionMatch match = it.next();
        m_lastFps = match.captured(1).toDouble();
    }

    // scrcpy 会打印实际视频纹理尺寸，横竖屏切换后以它为准，不能用 wm size 的物理尺寸。
    static const QRegularExpression textureRe(QStringLiteral("Texture:\\s*(\\d+)\\s*x\\s*(\\d+)"),
                                              QRegularExpression::CaseInsensitiveOption);
    QRegularExpressionMatchIterator textures = textureRe.globalMatch(text);
    QSize videoSize;
    while (textures.hasNext()) {
        const QRegularExpressionMatch match = textures.next();
        videoSize = QSize(match.captured(1).toInt(), match.captured(2).toInt());
    }
    if (videoSize.isValid() && videoSize.width() >= 100 && videoSize.height() >= 100 &&
        videoSize != m_lastVideoSize) {
        m_lastVideoSize = videoSize;
        emit videoSizeChanged(videoSize);
    }
}

void ProjectorSession::onStderr() {
    m_stderrBuffer += m_process->readAllStandardError();
    if (m_stderrBuffer.size() > 16 * 1024) m_stderrBuffer = m_stderrBuffer.right(8 * 1024);
}

void ProjectorSession::searchWindow() {
    if (m_state != SessionState::Connecting && m_state != SessionState::Connected) return;
    if (!running()) return;
    ++m_windowAttempts;
    QString error;
    const quintptr hwnd = WindowHost::findWindow(static_cast<qint64>(m_process->processId()), 0, &error);
    if (hwnd != 0) {
        projector_paths::appendLog(QStringLiteral("找到投屏窗口 attempts=%1").arg(m_windowAttempts));
        m_windowHandle = hwnd;
        m_windowGone = false;
        emit windowFound(hwnd);
        m_windowTimer->stop();
        m_watchTimer->start();
        return;
    }
    if (m_windowAttempts < 34) {
        m_windowTimer->start();
        return;
    }
    const QString message = error.isEmpty()
        ? QStringLiteral("投屏进程已启动，但没找到投屏窗口。可以点「独立窗口」再看一次。")
        : error;
    emit errorOccurred(message);
}

void ProjectorSession::watchWindow() {
    if (m_windowHandle == 0) {
        m_watchTimer->stop();
        return;
    }
    if (!WindowHost::valid(m_windowHandle)) {
        m_windowGone = true;
        m_watchTimer->stop();
    }
}

void ProjectorSession::startStats() {
    if (!m_statsTimer->isActive()) m_statsTimer->start();
}

void ProjectorSession::sampleTraffic() {
    if (m_statsBusy || m_serial.isEmpty() || !running()) return;
    if (m_baseBytes < 0) {
        // 第一秒只建立基线，避免把开始投屏前的系统流量算进来。
        m_statsBusy = true;
        const QString serial = m_serial;
        auto* watcher = new QFutureWatcher<qint64>(this);
        connect(watcher, &QFutureWatcher<qint64>::finished, this, [this, watcher] {
            const qint64 bytes = watcher->result();
            watcher->deleteLater();
            m_statsBusy = false;
            if (bytes > 0) {
                m_baseBytes = bytes;
                m_lastBytes = bytes;
                m_lastSampleMs = QDateTime::currentMSecsSinceEpoch();
                emit statsUpdated(m_lastFps, 0.0, 0.0);
            }
        });
        watcher->setFuture(QtConcurrent::run([serial] { return AdbClient::trafficBytes(serial); }));
        return;
    }
    m_statsBusy = true;
    const QString serial = m_serial;
    auto* watcher = new QFutureWatcher<qint64>(this);
    connect(watcher, &QFutureWatcher<qint64>::finished, this, [this, watcher] {
        const qint64 bytes = watcher->result();
        watcher->deleteLater();
        m_statsBusy = false;
        if (bytes <= 0 || m_baseBytes < 0) return;
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        const double dt = qMax<qint64>(1, now - m_lastSampleMs) / 1000.0;
        const double rate = qMax<qint64>(0, bytes - m_lastBytes) / dt / 1048576.0;
        const double total = qMax<qint64>(0, bytes - m_baseBytes) / 1048576.0;
        m_lastBytes = bytes;
        m_lastSampleMs = now;
        emit statsUpdated(m_lastFps, rate, total);
    });
    watcher->setFuture(QtConcurrent::run([serial] { return AdbClient::trafficBytes(serial); }));
}

void ProjectorSession::stop() {
    if (m_state == SessionState::Idle && !running()) return;
    m_stopping = true;
    m_connectTimer->stop();
    m_windowTimer->stop();
    m_statsTimer->stop();
    m_watchTimer->stop();
    if (m_process->state() != QProcess::NotRunning) {
        m_process->terminate();
        if (!m_process->waitForFinished(1800)) {
            m_process->kill();
            m_process->waitForFinished(1200);
        }
    }
    closeJob();
    finishRecording();
    const bool wasActive = m_state == SessionState::Connecting || m_state == SessionState::Connected;
    m_serial.clear();
    m_device = Device();
    m_stopping = false;
    if (wasActive) {
        setState(SessionState::Disconnected, QStringLiteral("已断开投屏。"));
    } else {
        setState(SessionState::Idle, QStringLiteral("空闲。"));
    }
    projector_paths::appendLog(QStringLiteral("投屏已停止"));
}

void ProjectorSession::finishRecording() {
    if (m_recordingReported || m_recordPath.isEmpty()) return;
    m_recordingReported = true;
    const QFileInfo info(m_recordPath);
    if (!info.exists()) {
        projector_paths::appendLog(QStringLiteral("录像未生成 %1").arg(m_recordPath));
        return;
    }
    if (info.size() <= 0) {
        projector_paths::appendLog(QStringLiteral("录像文件为空 %1").arg(m_recordPath));
        return;
    }
    projector_paths::appendLog(QStringLiteral("录像已保存 %1 %2 字节").arg(info.absoluteFilePath()).arg(info.size()));
    emit recordingSaved(info.absoluteFilePath(), info.size());
}

void ProjectorSession::closeJob() {
#ifdef Q_OS_WIN
    if (m_job != nullptr) {
        CloseHandle(static_cast<HANDLE>(m_job));
        m_job = nullptr;
    }
#endif
}

}  // namespace projector
