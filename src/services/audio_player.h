#pragma once

#include <QByteArray>
#include <QMutex>
#include <QString>

// 极简 WAV 播放器：Windows waveOut，一次性写整段 PCM，支持中途 stop。
// QtMultimedia 不在当前 Qt 安装里，所以直接调 winmm（与 Python 版同一套思路）。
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
    // 提醒（数据结构）：m_gen 是代际号，每次播放/停止都 +1，工作线程醒来发现号对不上就直接放弃。
    // 上次在 playAsync 里多调了一次 stop()，号永远对不上，动画就一直没声音。
    quint64 m_gen = 0;
    void* m_handle = nullptr;      // HWAVEOUT
    void* m_header = nullptr;      // WAVEHDR*
    QByteArray m_buffer;
};
