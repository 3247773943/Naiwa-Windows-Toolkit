// 备忘：剪贴板监听只做「收」这一件事，入库全交给 ClipStore，别在这里写 SQL。
// 提醒（Qt）：QClipboard::dataChanged 一次复制会来多次，必须去抖 + 自写标记，否则自己复制回历史会被再收一遍。
#pragma once

#include <QElapsedTimer>
#include <QObject>
#include <QString>

class ClipStore;
class Config;
class QTimer;

class ClipListener : public QObject {
    Q_OBJECT

public:
    ClipListener(ClipStore* store, Config* config, QObject* parent = nullptr);

    bool running() const { return m_running; }
    void start();
    void stop();
    void markSelfWrite(const QString& text);

    // 前景窗口进程名 → 用户看得懂的名字（拿不到就返回「未知」）
    static QString sourceApp();
    static QString friendlyApp(const QString& raw);

signals:
    void captured(const QString& summary);
    // 新图片入库后通知 OCR：id 用来回写结果，path 是原图文件。
    void imageStored(qint64 id, const QString& path);

private:
    void capture();
    void applyConfig();
    QString selfWriteGuardHit(const QString& text);

    ClipStore* m_store = nullptr;
    Config* m_config = nullptr;
    QTimer* m_debounce = nullptr;
    QString m_selfWrite;
    QElapsedTimer m_selfWriteClock;
    bool m_running = false;
};
