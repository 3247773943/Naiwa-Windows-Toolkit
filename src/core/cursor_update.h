#pragma once

#include <QNetworkAccessManager>
#include <QObject>

class CursorUpdater : public QObject {
    Q_OBJECT

public:
    explicit CursorUpdater(QObject* parent = nullptr);
    void check();

signals:
    void finished(bool ok, const QString& latest, const QString& url, const QString& message);

private:
    void finishWithTag(const QString& tag, const QString& url, const QString& fallbackMessage);
    void requestApi(bool direct);
    void requestPage(bool direct, const QString& apiMessage);

    QNetworkAccessManager m_network;
    QNetworkAccessManager m_direct;
    bool m_busy = false;
};
