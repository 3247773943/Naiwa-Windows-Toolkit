#pragma once

#include <QByteArray>
#include <QMutex>
#include <QString>

class WavPlayer {
public:
    WavPlayer();
    ~WavPlayer();

    void playAsync(const QString& path, int volume = 70);
    void stop();
    bool available() const;
    static QByteArray scalePcm(const QByteArray& data, int volume);

private:
    void playNow(const QString& path, int volume, quint64 gen);
    void releaseLocked();

    QMutex m_mutex;
    quint64 m_gen = 0;
    void* m_handle = nullptr;
    void* m_header = nullptr;
    QByteArray m_buffer;
};
