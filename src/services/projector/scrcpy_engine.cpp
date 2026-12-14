#include "services/projector/scrcpy_engine.h"

namespace projector {

QStringList ScrcpyEngine::buildArgs(const QString& serial, const Params& params,
                                    const QString& windowTitle, const QString& scrcpyPath) {
    QStringList args;
    args << scrcpyPath << QStringLiteral("-s") << serial;
    if (params.fps > 0) args << QStringLiteral("--max-fps") << QString::number(params.fps);
    if (params.bitrate > 0) args << QStringLiteral("--video-bit-rate") << QString::number(params.bitrate);
    if (params.maxSize > 0) args << QStringLiteral("--max-size") << QString::number(params.maxSize);
    switch (params.audio) {
    case AudioMode::PcOnly:
        args << QStringLiteral("--audio-source=output");
        break;
    case AudioMode::PhoneOnly:
        args << QStringLiteral("--no-audio");
        break;
    case AudioMode::Both:
        args << QStringLiteral("--audio-source=playback") << QStringLiteral("--audio-dup");
        break;
    }
    // 备忘：禁掉 scrcpy 键盘注入，电脑键盘只用来控制本软件的四个方向键。
    args << QStringLiteral("--keyboard=disabled");
    args << QStringLiteral("--no-clipboard-autosync");
    if (!windowTitle.isEmpty()) args << QStringLiteral("--window-title") << windowTitle;
    if (params.turnScreenOff) args << QStringLiteral("-S");
    if (!params.recordPath.isEmpty()) {
        args << QStringLiteral("--record") << params.recordPath;
        args << QStringLiteral("--record-format") << QStringLiteral("mp4");
    }
    if (params.osdFps || params.osdTraffic) args << QStringLiteral("--print-fps");
    return args;
}

QString ScrcpyEngine::titleForDevice(const Device& device) {
    const QString name = device.model.isEmpty() ? device.serial : device.model;
    return QStringLiteral("奶娃投屏 - %1").arg(name);
}

}  // namespace projector
