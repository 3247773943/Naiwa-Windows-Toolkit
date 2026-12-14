// 备忘：图片 OCR 只认本机 Windows.Media.Ocr，不联网；一次只跑一张，SQLite 只回主线程写。
#pragma once

#include <QFutureWatcher>
#include <QObject>
#include <QQueue>
#include <QSet>
#include <QString>

class ClipStore;
class Config;

struct OcrOutcome {
    QString text;
    QString lang;
    QString error;
};

class ClipOcr : public QObject {
    Q_OBJECT

public:
    ClipOcr(ClipStore* store, Config* config, QObject* parent = nullptr);

    void start();
    void stop();
    void reloadConfig();
    void enqueue(qint64 id);

signals:
    // 识别结束（成功或失败）后发一次，界面可以据此刷新。
    void finished(qint64 id);

private:
    void pump();
    void handleFinished();
    static OcrOutcome recognizeFile(qint64 id, const QString& path);

    ClipStore* m_store = nullptr;
    Config* m_config = nullptr;
    QQueue<qint64> m_queue;
    QSet<qint64> m_queued;
    QFutureWatcher<OcrOutcome>* m_watcher = nullptr;
    qint64 m_currentId = 0;
    bool m_running = false;
};
