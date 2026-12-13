#pragma once

#include "services/campus.h"

#include <QDateTime>
#include <QJsonObject>
#include <QObject>

class Config;
class QTimer;
template <typename T> class QFutureWatcher;

// 备忘：只在工作台进程活着时盯着校园网；掉线才尝试登录，不会主动切到别的 WiFi。
class CampusWatch : public QObject {
    Q_OBJECT

public:
    explicit CampusWatch(Config* config, QObject* parent = nullptr);
    ~CampusWatch() override;

    void start();
    void stop();
    void pauseFor(int seconds);
    void reloadFromConfig();

    static int backoffSeconds(int failures);
    static bool shouldReconnect(const QString& currentSsid, const QString& portalSsid, QString* reason = nullptr);
    static bool isDeterministicFailure(const QString& message);

signals:
    void stateChanged(const QString& state);
    void reconnected(const campus::LoginResult& result);
    void gaveUp(const QString& reason);

private:
    void tick();
    void onProbeDone(const QJsonObject& data);
    void onLoginDone(const campus::LoginResult& result);
    void startLogin();
    void scheduleNext(int seconds);
    bool enabled() const;
    bool paused() const;

    Config* m_config = nullptr;
    QTimer* m_timer = nullptr;
    QFutureWatcher<QJsonObject>* m_probeWatcher = nullptr;
    QFutureWatcher<campus::LoginResult>* m_loginWatcher = nullptr;
    bool m_running = false;
    bool m_busy = false;
    int m_failures = 0;
    int m_intervalS = 30;
    int m_maxFailures = 5;
    int m_cooldownMin = 10;
    QDateTime m_nextAttempt;
    QDateTime m_pausedUntil;
    QDateTime m_lastAttempt;
};
