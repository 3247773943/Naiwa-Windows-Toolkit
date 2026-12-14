// 备忘：投屏器的值类型与中文错误映射；界面、adb、scrcpy、会话共用，避免各写一套。
#pragma once

#include <QString>

namespace projector {

enum class AudioMode {
    PcOnly,
    PhoneOnly,
    Both,
};

QString audioModeKey(AudioMode mode);
AudioMode audioModeFromKey(const QString& key, AudioMode fallback = AudioMode::PcOnly);
QString audioModeLabel(AudioMode mode);
QString audioModeHint(AudioMode mode);

enum class SessionState {
    Idle,
    Connecting,
    Connected,
    Disconnected,
    Error,
};

QString sessionStateLabel(SessionState state);

struct Device {
    QString serial;
    QString model;
    QString state = QStringLiteral("device");
    QString transport = QStringLiteral("usb");
    QString ip;
    int battery = -1;
    bool dual = false;

    bool online() const { return state == QStringLiteral("device"); }
    bool wireless() const { return transport == QStringLiteral("wifi") || serial.contains(QLatin1Char(':')); }
    QString address() const {
        if (ip.isEmpty()) return serial;
        return serial.contains(QLatin1Char(':')) ? serial.section(QLatin1Char(':'), 0, 0)
                                                 : ip;
    }
};

struct Params {
    int fps = 60;
    int bitrate = 8000000;
    int maxSize = 1920;
    AudioMode audio = AudioMode::PcOnly;
    bool turnScreenOff = false;
    bool osdFps = true;
    bool osdTraffic = true;
    bool mediaKeys = true;
    int wirelessPort = 5555;
    QString windowMode = QStringLiteral("embedded");
    // 备忘：空表示这次不录；由界面在开始投屏前生成带时间戳的绝对路径。
    QString recordPath;
};

QString friendlyError(int exitCode, const QString& raw);
QString stateHint(const QString& adbState);

}  // namespace projector
