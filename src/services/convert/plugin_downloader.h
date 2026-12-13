#pragma once

#include <QFile>
#include <QObject>
#include <QString>
#include <QUrl>

class QNetworkAccessManager;
class QNetworkReply;

namespace convert {

// 应用内下载插件包：先写 .part，完成后改名；取消时保留已下载部分，由界面决定是否删除。
class PluginDownloader final : public QObject {
    Q_OBJECT
public:
    explicit PluginDownloader(QObject* parent = nullptr);
    ~PluginDownloader() override;

    bool start(const QUrl& url, const QString& targetPath, qint64 expectedBytes = -1);
    void cancel();

    bool active() const { return m_active; }
    QString targetPath() const { return m_targetPath; }
    QString partialPath() const { return m_partialPath; }
    qint64 received() const { return m_received; }
    qint64 total() const { return m_total; }

signals:
    void progress(qint64 received, qint64 total);
    void finished(bool ok, const QString& error);

private:
    void finishWithError(const QString& error);

    QNetworkAccessManager* m_manager = nullptr;
    QNetworkReply* m_reply = nullptr;
    QFile m_file;
    QString m_targetPath;
    QString m_partialPath;
    qint64 m_received = 0;
    qint64 m_total = -1;
    bool m_active = false;
    bool m_cancelled = false;
    bool m_writeFailed = false;
    bool m_finishedEmitted = false;
    qint64 m_expectedBytes = -1;
    qint64 m_resumeOffset = 0;
};

} // namespace convert
