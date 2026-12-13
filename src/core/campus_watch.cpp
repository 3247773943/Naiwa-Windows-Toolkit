#include "core/campus_watch.h"

#include "core/config.h"
#include "core/log.h"

#include <QFutureWatcher>
#include <QTimer>
#include <QtConcurrent>

#include <algorithm>

namespace {

QString stateOnline() { return QStringLiteral("在线"); }
QString stateOtherWifi() { return QStringLiteral("在其他 WiFi"); }

} // namespace

CampusWatch::CampusWatch(Config* config, QObject* parent)
    : QObject(parent)
    , m_config(config) {
    m_timer = new QTimer(this);
    m_timer->setInterval(1000);
    connect(m_timer, &QTimer::timeout, this, &CampusWatch::tick);

    m_probeWatcher = new QFutureWatcher<QJsonObject>(this);
    connect(m_probeWatcher, &QFutureWatcher<QJsonObject>::finished, this, [this] {
        onProbeDone(m_probeWatcher->result());
    });
    m_loginWatcher = new QFutureWatcher<campus::LoginResult>(this);
    connect(m_loginWatcher, &QFutureWatcher<campus::LoginResult>::finished, this, [this] {
        onLoginDone(m_loginWatcher->result());
    });
}

CampusWatch::~CampusWatch() {
    stop();
}

int CampusWatch::backoffSeconds(int failures) {
    if (failures <= 1) return 5;
    if (failures == 2) return 15;
    return 60;
}

bool CampusWatch::shouldReconnect(const QString& currentSsid, const QString& portalSsid, QString* reason) {
    const QString current = currentSsid.trimmed();
    const QString target = portalSsid.trimmed();
    if (current.isEmpty() || target.isEmpty() || current.compare(target, Qt::CaseInsensitive) == 0) {
        return true;
    }
    if (reason != nullptr) {
        *reason = QStringLiteral("当前在其他 WiFi，未自动切换");
    }
    return false;
}

bool CampusWatch::isDeterministicFailure(const QString& message) {
    static const QStringList keys = {
        QStringLiteral("密码"), QStringLiteral("账号"), QStringLiteral("解密失败"),
        QStringLiteral("请先填写"), QStringLiteral("门户地址为空"), QStringLiteral("格式异常"),
        QStringLiteral("改版"), QStringLiteral("拒绝了这次登录"),
    };
    for (const QString& key : keys) {
        if (message.contains(key)) return true;
    }
    return false;
}

bool CampusWatch::enabled() const {
    return m_config != nullptr && m_config->getBool(QStringLiteral("campus.reconnect_enabled"), true);
}

bool CampusWatch::paused() const {
    return !m_pausedUntil.isNull() && QDateTime::currentDateTime() < m_pausedUntil;
}

void CampusWatch::reloadFromConfig() {
    if (m_config == nullptr) return;
    m_intervalS = qBound(10, m_config->getInt(QStringLiteral("campus.reconnect_interval_s"), 30), 120);
    m_maxFailures = qBound(1, m_config->getInt(QStringLiteral("campus.reconnect_max_failures"), 5), 20);
    m_cooldownMin = qBound(1, m_config->getInt(QStringLiteral("campus.reconnect_cooldown_min"), 10), 60);
}

void CampusWatch::start() {
    if (m_config == nullptr || !enabled()) return;
    reloadFromConfig();
    if (!campus::autoLoginReady(*m_config)) {
        applog::info(QStringLiteral("校园网自动重连：账号密码还不完整，先不启动"));
        return;
    }
    m_running = true;
    m_failures = 0;
    m_pausedUntil = QDateTime();
    scheduleNext(3);
    m_timer->start();
    applog::info(QStringLiteral("校园网自动重连已启动：每 %1 秒探测一次").arg(m_intervalS));
    emit stateChanged(QStringLiteral("已启动"));
}

void CampusWatch::stop() {
    m_running = false;
    if (m_timer != nullptr) m_timer->stop();
    // 备忘：Qt6 的 waitForFinished 没有超时参数，这里最多等 3 秒，别在退出时无限挂着。
    if (m_loginWatcher != nullptr && m_loginWatcher->isRunning()) {
        QElapsedTimer clock;
        clock.start();
        while (m_loginWatcher->isRunning() && clock.elapsed() < 3000) {
            QThread::msleep(50);
        }
    }
}

void CampusWatch::pauseFor(int seconds) {
    if (seconds <= 0) return;
    m_pausedUntil = QDateTime::currentDateTime().addSecs(seconds);
    applog::info(QStringLiteral("校园网自动重连暂停 %1 秒").arg(seconds));
    emit stateChanged(QStringLiteral("暂停 %1 秒").arg(seconds));
}

void CampusWatch::scheduleNext(int seconds) {
    m_nextAttempt = QDateTime::currentDateTime().addSecs(qMax(1, seconds));
}

void CampusWatch::tick() {
    if (!m_running || m_busy || !enabled()) return;
    reloadFromConfig();
    if (paused()) return;
    if (!campus::autoLoginReady(*m_config)) return;
    if (m_nextAttempt.isValid() && QDateTime::currentDateTime() < m_nextAttempt) return;
    m_busy = true;
    m_lastAttempt = QDateTime::currentDateTime();
    Config* config = m_config;
    // 探活只读，不碰配置；SSID 与在线状态一起带回来，避免两次系统调用间隔里网络变了。
    m_probeWatcher->setFuture(QtConcurrent::run([config] {
        QJsonObject data;
        const campus::WifiStatus wifi = campus::wifiStatus();
        const campus::ProbeResult probe = campus::probeOnline(3000);
        data.insert(QStringLiteral("ssid"), wifi.ssid);
        data.insert(QStringLiteral("connected"), wifi.connected);
        data.insert(QStringLiteral("online"), probe.online);
        data.insert(QStringLiteral("portal_url"), probe.portalUrl);
        data.insert(QStringLiteral("error"), probe.error);
        Q_UNUSED(config);
        return data;
    }));
}

void CampusWatch::onProbeDone(const QJsonObject& data) {
    m_busy = false;
    if (!m_running) return;
    if (data.value(QStringLiteral("online")).toBool()) {
        m_failures = 0;
        scheduleNext(m_intervalS);
        emit stateChanged(stateOnline());
        return;
    }
    const QString currentSsid = data.value(QStringLiteral("ssid")).toString();
    const QString portalSsid = m_config != nullptr ? campus::currentPortal(*m_config).ssid : QString();
    QString reason;
    if (!shouldReconnect(currentSsid, portalSsid, &reason)) {
        applog::info(QStringLiteral("校园网自动重连：%1（当前 %2，门户 %3）")
                         .arg(reason, currentSsid, portalSsid));
        scheduleNext(m_intervalS);
        emit stateChanged(stateOtherWifi());
        return;
    }
    applog::info(QStringLiteral("校园网自动重连：检测到外网不通，准备登录（当前 WiFi：%1）")
                     .arg(currentSsid.isEmpty() ? QStringLiteral("未连接") : currentSsid));
    startLogin();
}

void CampusWatch::startLogin() {
    if (m_busy || m_config == nullptr) return;
    m_busy = true;
    Config* config = m_config;
    m_loginWatcher->setFuture(QtConcurrent::run([config] {
        return campus::runOnce(config, false);
    }));
}

void CampusWatch::onLoginDone(const campus::LoginResult& result) {
    m_busy = false;
    if (!m_running) return;
    if (result.ok) {
        m_failures = 0;
        scheduleNext(m_intervalS);
        applog::info(QStringLiteral("校园网自动重连：成功（%1）").arg(result.message));
        emit reconnected(result);
        emit stateChanged(QStringLiteral("已恢复"));
        return;
    }
    applog::warn(QStringLiteral("校园网自动重连失败：%1").arg(result.message));
    if (isDeterministicFailure(result.message)) {
        const int pauseMin = m_cooldownMin;
        m_pausedUntil = QDateTime::currentDateTime().addSecs(pauseMin * 60);
        emit gaveUp(QStringLiteral("自动重连已暂停：%1").arg(result.message));
        emit stateChanged(QStringLiteral("已暂停"));
        return;
    }
    ++m_failures;
    if (m_failures >= m_maxFailures) {
        m_pausedUntil = QDateTime::currentDateTime().addSecs(m_cooldownMin * 60);
        const QString reason = QStringLiteral("自动重连已暂停 %1 分钟，可在校园网页手动重试").arg(m_cooldownMin);
        applog::warn(reason);
        emit gaveUp(reason);
        emit stateChanged(QStringLiteral("已暂停"));
        return;
    }
    const int next = backoffSeconds(m_failures);
    scheduleNext(next);
    emit stateChanged(QStringLiteral("第 %1 次失败，%2 秒后重试").arg(m_failures).arg(next));
}
