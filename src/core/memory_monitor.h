// 备忘：只做本机内存采样，不碰进程；5 秒一个点，保留 10 分钟给趋势图用。
#pragma once

#include <QObject>
#include <QVector>

class QTimer;

class MemoryMonitor : public QObject {
    Q_OBJECT

public:
    explicit MemoryMonitor(QObject* parent = nullptr);

    void start(int intervalMs = 5000);
    void stop();
    bool active() const;
    QVector<int> percentHistory() const { return m_history; }
    int currentPercent() const { return m_percent; }
    quint64 usedMB() const { return m_usedMB; }
    quint64 totalMB() const { return m_totalMB; }

signals:
    void sampled(int percent, quint64 usedMB, quint64 totalMB);

private:
    void sampleNow();

    QTimer* m_timer = nullptr;
    QVector<int> m_history;
    int m_percent = 0;
    quint64 m_usedMB = 0;
    quint64 m_totalMB = 0;
};

namespace memory_policy {

bool shouldAutoBoost(int percent, qint64 lastBoostMs, qint64 nowMs, bool busy, int threshold,
                     int cooldownSec, bool fullscreen);
bool userBusyFullscreen();

}  // namespace memory_policy
