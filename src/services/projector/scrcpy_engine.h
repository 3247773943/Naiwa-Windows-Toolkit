// 备忘：这里只负责把投屏参数翻译成 scrcpy 5.0.1 的命令行，不启动进程。
#pragma once

#include "services/projector/projector_types.h"

#include <QString>
#include <QStringList>

namespace projector {

class ScrcpyEngine {
public:
    static QStringList buildArgs(const QString& serial, const Params& params,
                                 const QString& windowTitle, const QString& scrcpyPath);
    static QString titleForDevice(const Device& device);
};

}  // namespace projector
