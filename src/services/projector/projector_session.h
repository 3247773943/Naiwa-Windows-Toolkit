// 备忘：单设备单会话。进程退出不自动重连，用户点「开始投屏」才重新拉起。
#pragma once

#include "services/projector/projector_types.h"

#include <QObject>
#include <QProcess>
#include <QSize>

class QTimer;

namespace projector {

class ProjectorSession : public QObject {
    Q_OBJECT

public:
    explicit ProjectorSession(QObject* parent = nullptr);
    ~ProjectorSession() override;

    bool start(const Device& device, const Params& params, QString* error = nullptr);
    void stop();
    bool running() const;
    SessionState state() const { return m_state; }
    QString serial() const { return m_serial; }
    QString windowTitle() const { return m_windowTitle; }

signals:
    void stateChanged(projector::SessionState state, const QString& message);
    void windowFound(quintptr hwnd);
    void statsUpdated(double fps, double rateMBps, double totalMB);
    void videoSizeChanged(const QSize& size);
    void errorOccurred(const QString& message);
    // 停止后 scrcpy 才写完文件；只有确实存在且大于 0 字节才发。
    void recordingSaved(const QString& path, qint64 bytes);

private:
    void setState(SessionState state, const QString& message);
    void onStarted();
    void onFinished(int exitCode, QProcess::ExitStatus status);
    void onProcessError(QProcess::ProcessError error);
    void onStdout();
    void onStderr();
    void searchWindow();
    void startStats();
    void watchWindow();
    void sampleTraffic();
    void closeJob();
    void finishRecording();

    QProcess* m_process = nullptr;
    QTimer* m_connectTimer = nullptr;
    QTimer* m_windowTimer = nullptr;
    QTimer* m_statsTimer = nullptr;
    QTimer* m_watchTimer = nullptr;
    SessionState m_state = SessionState::Idle;
    Device m_device;
    Params m_params;
    QString m_serial;
    QString m_windowTitle;
    QString m_recordPath;
    bool m_recordingReported = true;
    quintptr m_windowHandle = 0;
    bool m_windowGone = false;
    QByteArray m_stderrBuffer;
    QByteArray m_stdoutBuffer;
    double m_lastFps = 0.0;
    QSize m_lastVideoSize;
    qint64 m_baseBytes = -1;
    qint64 m_lastBytes = -1;
    qint64 m_lastSampleMs = 0;
    bool m_statsBusy = false;
    bool m_stopping = false;
    bool m_ignoreStartError = false;
    int m_windowAttempts = 0;
#ifdef Q_OS_WIN
    void* m_job = nullptr;
#endif
};

}  // namespace projector
