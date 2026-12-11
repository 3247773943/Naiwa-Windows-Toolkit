// 备忘：只回收工作集，绝不结束进程 —— 这条是红线。
// 提醒（数据结构）：BoostResult 得 Q_DECLARE_METATYPE 才能跨线程发信号，字段和 Python 版一一对应，别随手加。
#pragma once

#include <QMetaType>
#include <QObject>
#include <QRunnable>
#include <QString>

struct BoostResult {
    bool ok = false;
    quint64 beforeMB = 0;
    quint64 afterMB = 0;
    quint64 freedMB = 0;
    int percentBefore = 0;
    int percentAfter = 0;
    int elapsedMs = 0;
    int processes = 0;
    int skipped = 0;
    int failed = 0;
    int cacheFreedMB = 0;
    QString source = QStringLiteral("normal");
    QString note;
    QString error;
};
Q_DECLARE_METATYPE(BoostResult)

// 备忘：普通加速的同步入口，线程池里的 BoostTask 和降级网关都调它；不要在 GUI 线程直接调。
BoostResult runBoostNow();

class BoostTask : public QObject, public QRunnable {
    Q_OBJECT

public:
    explicit BoostTask(const QString& strength = QStringLiteral("standard"), QObject* parent = nullptr);

    void run() override;

signals:
    void finished(const BoostResult& result);

private:
    QString m_strength;
};
