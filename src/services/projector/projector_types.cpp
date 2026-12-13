#include "services/projector/projector_types.h"

#include <QHash>

namespace projector {

QString audioModeKey(AudioMode mode) {
    switch (mode) {
    case AudioMode::PcOnly: return QStringLiteral("pc_only");
    case AudioMode::PhoneOnly: return QStringLiteral("phone_only");
    case AudioMode::Both: return QStringLiteral("both");
    }
    return QStringLiteral("pc_only");
}

AudioMode audioModeFromKey(const QString& key, AudioMode fallback) {
    if (key == QStringLiteral("pc_only")) return AudioMode::PcOnly;
    if (key == QStringLiteral("phone_only")) return AudioMode::PhoneOnly;
    if (key == QStringLiteral("both")) return AudioMode::Both;
    return fallback;
}

QString audioModeLabel(AudioMode mode) {
    switch (mode) {
    case AudioMode::PcOnly: return QStringLiteral("仅电脑播放");
    case AudioMode::PhoneOnly: return QStringLiteral("仅手机播放");
    case AudioMode::Both: return QStringLiteral("电脑 + 手机");
    }
    return QStringLiteral("仅电脑播放");
}

QString audioModeHint(AudioMode mode) {
    switch (mode) {
    case AudioMode::PcOnly:
        return QStringLiteral("声音传到电脑，手机会静音。适合戴耳机看视频。");
    case AudioMode::PhoneOnly:
        return QStringLiteral("不传声音，手机照常外放。适合只想看画面。");
    case AudioMode::Both:
        return QStringLiteral("电脑和手机同时出声，需要 Android 12 及以上。");
    }
    return QString();
}

QString sessionStateLabel(SessionState state) {
    switch (state) {
    case SessionState::Idle: return QStringLiteral("空闲");
    case SessionState::Connecting: return QStringLiteral("连接中");
    case SessionState::Connected: return QStringLiteral("已连接");
    case SessionState::Disconnected: return QStringLiteral("已断开");
    case SessionState::Error: return QStringLiteral("异常");
    }
    return QStringLiteral("空闲");
}

QString stateHint(const QString& adbState) {
    if (adbState == QStringLiteral("unauthorized")) {
        return QStringLiteral("未授权：解锁手机，在「允许 USB 调试」弹窗里点允许（建议勾选始终允许），再刷新。");
    }
    if (adbState == QStringLiteral("offline")) {
        return QStringLiteral("设备离线：重新插拔数据线，或重新打开手机的 USB 调试。");
    }
    if (adbState == QStringLiteral("no permissions") || adbState.contains(QStringLiteral("permission"))) {
        return QStringLiteral("没有权限：换一个 USB 口，或重新安装手机驱动后再试。");
    }
    if (adbState.isEmpty()) return QStringLiteral("没有发现设备。");
    return QStringLiteral("设备状态异常：%1").arg(adbState);
}

QString friendlyError(int exitCode, const QString& raw) {
    static const QHash<QString, QString> hints = {
        {QStringLiteral("Device offline"), QStringLiteral("设备离线：USB 线可能被拔出或接触不良，请重新插线后再连接。")},
        {QStringLiteral("offline"), QStringLiteral("设备离线：USB 线可能被拔出或接触不良，请重新插线后再连接。")},
        {QStringLiteral("Could not find any ADB device"), QStringLiteral("未找到 ADB 设备：请确认手机已开启 USB 调试、用原装线连接并解锁亮屏。")},
        {QStringLiteral("unauthorized"), QStringLiteral("设备未授权：请在手机上确认弹窗「允许 USB 调试」，勾选始终允许。")},
        {QStringLiteral("Connection refused"), QStringLiteral("连接被拒绝：请确认手机 IP/端口正确，且手机与电脑在同一网络。")},
        {QStringLiteral("Could not connect to"), QStringLiteral("无线连接失败：请确认手机 IP 正确、同一网络，且手机无线调试已开启。")},
        {QStringLiteral("address already in use"), QStringLiteral("端口被占用：请换一个无线端口或重启软件后再试。")},
        {QStringLiteral("encoder error"), QStringLiteral("视频编码器不支持当前帧率/码率，请降低帧率、码率或分辨率后再试。")},
        {QStringLiteral("Could not open video stream"), QStringLiteral("视频流打开失败：请检查手机是否锁屏/灭屏，解锁后再试。")},
        {QStringLiteral("Permission denied"), QStringLiteral("权限被拒绝：请确认已在手机上授权 USB 调试（含安全设置/模拟点击）。")},
        {QStringLiteral("out of memory"), QStringLiteral("内存不足：请关闭部分后台应用后重试。")},
    };
    const QString lower = raw.toLower();
    for (auto it = hints.constBegin(); it != hints.constEnd(); ++it) {
        if (lower.contains(it.key().toLower())) {
            return QStringLiteral("投屏异常退出（码 %1）\n\n%2\n\n详细日志：%3")
                .arg(exitCode)
                .arg(it.value(), raw.left(300));
        }
    }
    QString base;
    switch (exitCode) {
    case 1:
        base = QStringLiteral("投屏进程启动失败：常见原因是 USB 线被拔出/接触不良、手机锁屏灭屏、设备未授权、ADB 无法访问设备。");
        break;
    case 2:
        base = QStringLiteral("投屏连接已断开：USB 线可能被拔出/接触不良，或无线网络（热点/WiFi）断开。");
        break;
    case 127:
        base = QStringLiteral("缺少依赖（scrcpy/adb 组件不完整），请重新安装奶娃工作台。");
        break;
    default:
        base = QStringLiteral("请检查手机连接与网络后重新连接。");
        break;
    }
    QString result = QStringLiteral("投屏异常退出（码 %1）\n\n%2").arg(exitCode).arg(base);
    if (!raw.trimmed().isEmpty()) result += QStringLiteral("\n\n详细日志：%1").arg(raw.left(300));
    return result;
}

}  // namespace projector
