#pragma once

#include <QObject>
#include <QString>

class QNetworkAccessManager;

struct UpdateInfo {
    bool ok = false;
    bool newer = false;
    QString tag;      // 发布页上的原文，例如 v1.0.0.2
    QString version;  // 去掉 v 的版本号
    QString url;      // 发布页地址
    QString notes;    // 发布正文
    QString error;
};

// 备忘（网络）：只查 GitHub Releases 的最新 tag，不上传任何本机信息。
class UpdateChecker : public QObject {
    Q_OBJECT

public:
    explicit UpdateChecker(QObject* parent = nullptr);

    void check();

signals:
    void finished(const UpdateInfo& info);

private:
    void request(bool direct);
    void finish(UpdateInfo info);

    QNetworkAccessManager* m_network = nullptr;
    bool m_busy = false;
};
