#include "core/memory_monitor.h"

#include <QDateTime>
#include <QTimer>

#include <windows.h>
#include <shellapi.h>

MemoryMonitor::MemoryMonitor(QObject* parent) : QObject(parent) {
    m_timer = new QTimer(this);
    m_timer->setInterval(5000);
    connect(m_timer, &QTimer::timeout, this, &MemoryMonitor::sampleNow);
}

void MemoryMonitor::start(int intervalMs) {
    m_timer->setInterval(qBound(1000, intervalMs, 60000));
    if (!m_timer->isActive()) {
        sampleNow();
        m_timer->start();
    }
}

void MemoryMonitor::stop() {
    m_timer->stop();
}

bool MemoryMonitor::active() const {
    return m_timer->isActive();
}

void MemoryMonitor::sampleNow() {
    MEMORYSTATUSEX status = {};
    status.dwLength = sizeof(status);
    if (!GlobalMemoryStatusEx(&status)) return;
    const quint64 totalMB = status.ullTotalPhys / (1024 * 1024);
    const quint64 availMB = status.ullAvailPhys / (1024 * 1024);
    m_totalMB = totalMB;
    m_usedMB = totalMB > availMB ? totalMB - availMB : 0;
    m_percent = static_cast<int>(status.dwMemoryLoad);
    m_history.append(m_percent);
    if (m_history.size() > 120) m_history.remove(0, m_history.size() - 120);
    emit sampled(m_percent, m_usedMB, m_totalMB);
}

namespace memory_policy {

bool shouldAutoBoost(int percent, qint64 lastBoostMs, qint64 nowMs, bool busy, int threshold,
                     int cooldownSec, bool fullscreen) {
    if (busy || fullscreen) return false;
    if (percent < qBound(1, threshold, 100)) return false;
    if (lastBoostMs <= 0) return true;
    return nowMs - lastBoostMs >= static_cast<qint64>(qMax(1, cooldownSec)) * 1000;
}

bool userBusyFullscreen() {
    QUERY_USER_NOTIFICATION_STATE state = QUNS_ACCEPTS_NOTIFICATIONS;
    if (FAILED(SHQueryUserNotificationState(&state))) return false;
    return state == QUNS_RUNNING_D3D_FULL_SCREEN || state == QUNS_PRESENTATION_MODE || state == QUNS_BUSY;
}

}  // namespace memory_policy
